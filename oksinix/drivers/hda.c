/* SPDX-License-Identifier: CC0-1.0 */
/*
 * Public Domain (CC0 1.0 Universal)
 * Oksinix x86 32-bit kernel - Intel High Definition Audio (HDA) Driver
 *
 * Implements Intel HDA 1.0a CORB/RIRB codec command transport, generic AFG/DAC/Mixer/Pin
 * output routing (including EAPD for laptop internal speakers), and 48 kHz 16-bit stereo
 * BDL cyclic DMA streaming with 6x linear-interpolated 8-bit 8000 Hz PCM upsampling.
 */

#include "hda.h"
#include "pci.h"
#include "pit.h"
#include "io.h"
#include "serial.h"
#include "string.h"

/* Intel HDA Controller MMIO Register Offsets */
#define HDA_REG_GCAP      0x00U
#define HDA_REG_GCTL      0x08U
#define HDA_REG_WAKEEN    0x0CU
#define HDA_REG_STATESTS  0x0EU
#define HDA_REG_INTCTL    0x20U
#define HDA_REG_INTSTS    0x24U
#define HDA_REG_SSYNC     0x38U
#define HDA_REG_CORBLBASE 0x40U
#define HDA_REG_CORBUBASE 0x44U
#define HDA_REG_CORBWP    0x48U
#define HDA_REG_CORBRP    0x4AU
#define HDA_REG_CORBCTL   0x4CU
#define HDA_REG_CORBSTS   0x4DU
#define HDA_REG_CORBSIZE  0x4EU
#define HDA_REG_RIRBLBASE 0x50U
#define HDA_REG_RIRBUBASE 0x54U
#define HDA_REG_RIRBWP    0x58U
#define HDA_REG_RINTCNT   0x5AU
#define HDA_REG_RIRBCTL   0x5CU
#define HDA_REG_RIRBSTS   0x5DU
#define HDA_REG_RIRBSIZE  0x5EU

/* Output Stream Descriptor Register Offsets (relative to sd_base) */
#define HDA_SD_CTL        0x00U
#define HDA_SD_CTL_HI     0x02U
#define HDA_SD_STS        0x03U
#define HDA_SD_LPIB       0x04U
#define HDA_SD_CBL        0x08U
#define HDA_SD_LVI        0x0CU
#define HDA_SD_FMT        0x12U
#define HDA_SD_BDPL       0x18U
#define HDA_SD_BDPU       0x1CU

/* HDA Codec Verbs */
#define HDA_VERB_GET_PARAM        0xF00U
#define HDA_VERB_GET_CONN_SEL     0xF01U
#define HDA_VERB_SET_CONN_SEL     0x701U
#define HDA_VERB_GET_CONN_LIST    0xF02U
#define HDA_VERB_SET_POWER_STATE  0x705U
#define HDA_VERB_SET_STREAM_CHAN  0x706U
#define HDA_VERB_SET_PIN_CTL      0x707U
#define HDA_VERB_SET_EAPD         0x70CU
#define HDA_VERB_GET_PIN_CFG      0xF1CU
#define HDA_VERB_SET_CONV_FMT     0x2U   /* 4-bit verb */
#define HDA_VERB_SET_AMP_GAIN     0x3U   /* 4-bit verb */

/* HDA Get Parameter IDs */
#define HDA_PARAM_VENDOR_ID       0x00U
#define HDA_PARAM_SUB_NODES       0x04U
#define HDA_PARAM_FN_GROUP_TYPE   0x05U
#define HDA_PARAM_AUDIO_WCAPS     0x09U
#define HDA_PARAM_PIN_CAPS        0x0CU
#define HDA_PARAM_AMP_IN_CAPS     0x0DU
#define HDA_PARAM_CONN_LIST_LEN   0x0EU
#define HDA_PARAM_AMP_OUT_CAPS    0x12U

/* Stream format: 48 kHz (BASE=0, MULT=0, DIV=0), 16-bit (BITS=1), 2 ch Stereo (CHAN=1) */
#define HDA_FMT_48K_S16_STEREO    0x0011U
#define HDA_STREAM_TAG            1U

/* DMA Buffer Geometry: 4 BDL entries x 8192 bytes = 32768 bytes (~170 ms @ 48kHz S16 stereo) */
#define HDA_BDL_ENTRIES           4U
#define HDA_BDL_CHUNK_BYTES       8192U
#define HDA_RING_BYTES            (HDA_BDL_ENTRIES * HDA_BDL_CHUNK_BYTES)
#define HDA_DMA_POOL_BYTES        (4096U + HDA_RING_BYTES + 256U)

struct hda_bdl_entry {
    uint32_t addr_lo;
    uint32_t addr_hi;
    uint32_t length;
    uint32_t ioc;
};

struct hda_rirb_entry {
    uint32_t resp;
    uint32_t resp_ex;
};

static uint8_t                  hda_dma_pool[HDA_DMA_POOL_BYTES];
static volatile uint32_t       *corb_buf    = NULL;
static volatile struct hda_rirb_entry *rirb_buf = NULL;
static struct hda_bdl_entry    *bdl_buf     = NULL;
static uint8_t                 *pcm_ring    = NULL;

static uint32_t                 corb_entries = 256U;
static uint32_t                 rirb_entries = 256U;
static uint16_t                 corb_wp      = 0U;
static uint16_t                 rirb_rp      = 0U;

static volatile uint8_t        *hda_base    = NULL;
static volatile uint8_t        *sd_base     = NULL;
static struct hda_info          hda_state;

static bool_t                   stream_running = FALSE;
static uint32_t                 ring_write_pos = 0U;
static int32_t                  prev_l         = 0;
static int32_t                  prev_r         = 0;
static bool_t                   have_prev      = FALSE;

static uint8_t hda_read8(volatile const uint8_t *base, uint32_t off)
{
    return *(volatile const uint8_t *)(base + off);
}

static uint16_t hda_read16(volatile const uint8_t *base, uint32_t off)
{
    return *(volatile const uint16_t *)(base + off);
}

static uint32_t hda_read32(volatile const uint8_t *base, uint32_t off)
{
    return *(volatile const uint32_t *)(base + off);
}

static void hda_write8(volatile uint8_t *base, uint32_t off, uint8_t val)
{
    *(volatile uint8_t *)(base + off) = val;
}

static void hda_write16(volatile uint8_t *base, uint32_t off, uint16_t val)
{
    *(volatile uint16_t *)(base + off) = val;
}

static void hda_write32(volatile uint8_t *base, uint32_t off, uint32_t val)
{
    *(volatile uint32_t *)(base + off) = val;
}

static void hda_setup_dma_buffers(void)
{
    uintptr_t p = (uintptr_t)&hda_dma_pool[0];

    /* 128-byte aligned CORB (1024 B) */
    p = (p + 127U) & ~(uintptr_t)127U;
    corb_buf = (volatile uint32_t *)p;
    p += 1024U;

    /* 128-byte aligned RIRB (2048 B) */
    p = (p + 127U) & ~(uintptr_t)127U;
    rirb_buf = (volatile struct hda_rirb_entry *)p;
    p += 2048U;

    /* 128-byte aligned BDL (128 B reserved for 4 entries = 64 B) */
    p = (p + 127U) & ~(uintptr_t)127U;
    bdl_buf = (struct hda_bdl_entry *)p;
    p += 128U;

    /* 128-byte aligned cyclic PCM DMA ring (32768 B) */
    p = (p + 127U) & ~(uintptr_t)127U;
    pcm_ring = (uint8_t *)p;

    memset((void *)(uintptr_t)hda_dma_pool, 0, sizeof(hda_dma_pool));
}

static int hda_corb_rirb_init(void)
{
    uint8_t cap;
    uint8_t sz_code;
    int wait;

    /* Stop CORB and RIRB DMA engines before reprogramming */
    hda_write8(hda_base, HDA_REG_CORBCTL, 0U);
    hda_write8(hda_base, HDA_REG_RIRBCTL, 0U);
    for (wait = 0; wait < 50; wait++) {
        if ((hda_read8(hda_base, HDA_REG_CORBCTL) & 0x02U) == 0U &&
            (hda_read8(hda_base, HDA_REG_RIRBCTL) & 0x02U) == 0U) {
            break;
        }
        pit_mdelay(1U);
    }

    /* Configure CORB size from CORBSZCAP (bits 7:4) */
    cap = hda_read8(hda_base, HDA_REG_CORBSIZE);
    if ((cap & 0x40U) != 0U) {
        sz_code = 2U;
        corb_entries = 256U;
    } else if ((cap & 0x20U) != 0U) {
        sz_code = 1U;
        corb_entries = 16U;
    } else {
        sz_code = 0U;
        corb_entries = 2U;
    }
    hda_write8(hda_base, HDA_REG_CORBSIZE, (uint8_t)((cap & 0xFCU) | sz_code));
    hda_write32(hda_base, HDA_REG_CORBLBASE, (uint32_t)(uintptr_t)corb_buf);
    hda_write32(hda_base, HDA_REG_CORBUBASE, 0U);

    /* Reset CORB read pointer (CORBRPRST handshake) */
    hda_write16(hda_base, HDA_REG_CORBRP, 0x8000U);
    for (wait = 0; wait < 50; wait++) {
        if ((hda_read16(hda_base, HDA_REG_CORBRP) & 0x8000U) != 0U) {
            break;
        }
        pit_udelay(100U);
    }
    hda_write16(hda_base, HDA_REG_CORBRP, 0x0000U);
    for (wait = 0; wait < 50; wait++) {
        if ((hda_read16(hda_base, HDA_REG_CORBRP) & 0x8000U) == 0U) {
            break;
        }
        pit_udelay(100U);
    }
    corb_wp = 0U;
    hda_write16(hda_base, HDA_REG_CORBWP, 0U);

    /* Configure RIRB size from RIRBSZCAP (bits 7:4) */
    cap = hda_read8(hda_base, HDA_REG_RIRBSIZE);
    if ((cap & 0x40U) != 0U) {
        sz_code = 2U;
        rirb_entries = 256U;
    } else if ((cap & 0x20U) != 0U) {
        sz_code = 1U;
        rirb_entries = 16U;
    } else {
        sz_code = 0U;
        rirb_entries = 2U;
    }
    hda_write8(hda_base, HDA_REG_RIRBSIZE, (uint8_t)((cap & 0xFCU) | sz_code));
    hda_write32(hda_base, HDA_REG_RIRBLBASE, (uint32_t)(uintptr_t)rirb_buf);
    hda_write32(hda_base, HDA_REG_RIRBUBASE, 0U);

    /* Reset RIRB write pointer */
    hda_write16(hda_base, HDA_REG_RIRBWP, 0x8000U);
    hda_write16(hda_base, HDA_REG_RINTCNT, 1U);
    rirb_rp = 0U;

    /* Clear status and enable CORB & RIRB DMA (RINTCTL=1 with global INTCTL=0 so RIRBSTS resets cleanly) */
    hda_write8(hda_base, HDA_REG_CORBSTS, 0x01U);
    hda_write8(hda_base, HDA_REG_RIRBSTS, 0x05U);
    hda_write8(hda_base, HDA_REG_CORBCTL, 0x02U);
    hda_write8(hda_base, HDA_REG_RIRBCTL, 0x03U);

    for (wait = 0; wait < 50; wait++) {
        if ((hda_read8(hda_base, HDA_REG_CORBCTL) & 0x02U) != 0U &&
            (hda_read8(hda_base, HDA_REG_RIRBCTL) & 0x02U) != 0U) {
            return 0;
        }
        pit_mdelay(1U);
    }
    return -1;
}

static int hda_send_verb_raw(uint32_t verb_word, uint32_t *out_resp)
{
    uint16_t next_wp;
    int wait;

    /* Sync RIRB read pointer and clear RIRBSTS before sending so CORB runs cleanly */
    hda_write8(hda_base, HDA_REG_RIRBSTS, 0x05U);
    rirb_rp = (uint16_t)(hda_read16(hda_base, HDA_REG_RIRBWP) & 0x00FFU);

    next_wp = (uint16_t)((corb_wp + 1U) % corb_entries);
    corb_buf[next_wp] = verb_word;
    cpu_memory_barrier();
    corb_wp = next_wp;
    hda_write16(hda_base, HDA_REG_CORBWP, corb_wp);

    for (wait = 0; wait < 2000; wait++) {
        uint16_t wp = (uint16_t)(hda_read16(hda_base, HDA_REG_RIRBWP) & 0x00FFU);
        while (rirb_rp != wp) {
            uint32_t resp;
            uint32_t ex;
            rirb_rp = (uint16_t)((rirb_rp + 1U) % rirb_entries);
            cpu_memory_barrier();
            resp = rirb_buf[rirb_rp].resp;
            ex   = rirb_buf[rirb_rp].resp_ex;
            /* Bit 4 of resp_ex is Unsolicited Response; ignore it and keep waiting */
            if ((ex & 0x10U) == 0U) {
                hda_write8(hda_base, HDA_REG_RIRBSTS, 0x05U);
                if (out_resp != NULL) {
                    *out_resp = resp;
                }
                return 0;
            }
        }
        pit_udelay(20U);
    }
    hda_write8(hda_base, HDA_REG_RIRBSTS, 0x05U);
    return -1;
}

static int hda_cmd12(uint8_t cad, uint8_t nid, uint32_t verb12, uint8_t param, uint32_t *out_resp)
{
    uint32_t word = ((uint32_t)(cad & 0x0FU) << 28) |
                    ((uint32_t)nid << 20) |
                    ((verb12 & 0xFFFU) << 8) |
                    (uint32_t)param;
    return hda_send_verb_raw(word, out_resp);
}

static int hda_cmd4(uint8_t cad, uint8_t nid, uint32_t verb4, uint16_t param16, uint32_t *out_resp)
{
    uint32_t word = ((uint32_t)(cad & 0x0FU) << 28) |
                    ((uint32_t)nid << 20) |
                    ((verb4 & 0x0FU) << 16) |
                    (uint32_t)param16;
    return hda_send_verb_raw(word, out_resp);
}

static uint32_t hda_get_param(uint8_t cad, uint8_t nid, uint8_t param_id)
{
    uint32_t val = 0U;
    if (hda_cmd12(cad, nid, HDA_VERB_GET_PARAM, param_id, &val) < 0) {
        return 0U;
    }
    return val;
}

static uint8_t hda_calc_gain(uint32_t amp_caps)
{
    uint32_t ofs    = amp_caps & 0x7FU;
    uint32_t nsteps = (amp_caps >> 8) & 0x7FU;
    uint32_t target;

    if (nsteps == 0U) {
        return 0U;
    }
    /* Prefer ~75% of 0 dB offset (clear laptop speaker volume without clipping) */
    target = (ofs > 0U && ofs <= nsteps) ? ((ofs * 3U) / 4U) : ((nsteps * 3U) / 4U);
    if (target == 0U) {
        target = nsteps;
    }
    if (target > nsteps) {
        target = nsteps;
    }
    return (uint8_t)(target & 0x7FU);
}

static void hda_unmute_out_amp(uint8_t cad, uint8_t nid, uint32_t wcaps, uint32_t afg_out_caps)
{
    uint32_t caps;
    uint8_t gain;

    if ((wcaps & (1U << 2)) == 0U) {
        return; /* No output amplifier */
    }
    caps = ((wcaps & (1U << 3)) != 0U)
               ? hda_get_param(cad, nid, HDA_PARAM_AMP_OUT_CAPS)
               : afg_out_caps;
    gain = hda_calc_gain(caps);
    /* Set Output Amp (bit 15), Left (bit 13), Right (bit 12), Unmuted (bit 7 = 0) */
    (void)hda_cmd4(cad, nid, HDA_VERB_SET_AMP_GAIN, (uint16_t)(0xB000U | gain), NULL);
}

static void hda_unmute_in_amps(uint8_t cad, uint8_t nid, uint32_t wcaps, uint32_t afg_in_caps)
{
    uint32_t caps;
    uint32_t clen_reg;
    uint32_t count;
    uint32_t i;
    uint8_t gain;

    if ((wcaps & (1U << 1)) == 0U) {
        return; /* No input amplifier */
    }
    caps = ((wcaps & (1U << 3)) != 0U)
               ? hda_get_param(cad, nid, HDA_PARAM_AMP_IN_CAPS)
               : afg_in_caps;
    gain = hda_calc_gain(caps);
    clen_reg = hda_get_param(cad, nid, HDA_PARAM_CONN_LIST_LEN);
    count = clen_reg & 0x7FU;
    if (count == 0U) {
        count = 1U;
    }
    if (count > 8U) {
        count = 8U;
    }
    for (i = 0U; i < count; i++) {
        (void)hda_cmd4(cad, nid, HDA_VERB_SET_AMP_GAIN,
                       (uint16_t)(0x7000U | ((i & 0x0FU) << 8) | gain), NULL);
    }
}

/* Probe a codec and count usable analog output pins (Speaker/HP/LineOut) */
static int hda_probe_codec(uint8_t cad, uint8_t *out_afg, uint32_t *out_vid, int *out_analog_pins)
{
    uint32_t vid;
    uint32_t sub;
    uint8_t fg_start, fg_cnt, i;
    uint8_t afg = 0U;
    int analog_pins = 0;

    vid = hda_get_param(cad, 0U, HDA_PARAM_VENDOR_ID);
    if (vid == 0U || vid == 0xFFFFFFFFUL) {
        return -1;
    }

    sub = hda_get_param(cad, 0U, HDA_PARAM_SUB_NODES);
    fg_start = (uint8_t)((sub >> 16) & 0xFFU);
    fg_cnt   = (uint8_t)(sub & 0xFFU);

    for (i = 0U; i < fg_cnt; i++) {
        uint8_t nid = (uint8_t)(fg_start + i);
        uint32_t ftype = hda_get_param(cad, nid, HDA_PARAM_FN_GROUP_TYPE);
        if ((ftype & 0xFFU) == 0x01U) {
            afg = nid;
            break;
        }
    }
    if (afg == 0U) {
        return -1;
    }

    /* Power on AFG to D0 before inspecting widget capabilities */
    (void)hda_cmd12(cad, afg, HDA_VERB_SET_POWER_STATE, 0x00U, NULL);
    pit_mdelay(5U);

    sub = hda_get_param(cad, afg, HDA_PARAM_SUB_NODES);
    {
        uint8_t w_start = (uint8_t)((sub >> 16) & 0xFFU);
        uint8_t w_cnt   = (uint8_t)(sub & 0xFFU);
        for (i = 0U; i < w_cnt; i++) {
            uint8_t nid = (uint8_t)(w_start + i);
            uint32_t wcaps = hda_get_param(cad, nid, HDA_PARAM_AUDIO_WCAPS);
            uint8_t wtype = (uint8_t)((wcaps >> 20) & 0x0FU);
            if (wtype == 4U) { /* Pin Complex */
                uint32_t pincap = hda_get_param(cad, nid, HDA_PARAM_PIN_CAPS);
                uint32_t defcfg = 0U;
                uint8_t conn, dev;
                (void)hda_cmd12(cad, nid, HDA_VERB_GET_PIN_CFG, 0U, &defcfg);
                conn = (uint8_t)((defcfg >> 30) & 0x03U);
                dev  = (uint8_t)((defcfg >> 20) & 0x0FU);
                if ((pincap & (1U << 4)) != 0U && conn != 1U &&
                    (dev == 0U || dev == 1U || dev == 2U)) {
                    analog_pins++;
                }
            }
        }
    }

    *out_afg         = afg;
    *out_vid         = vid;
    *out_analog_pins = analog_pins;
    return 0;
}

static int hda_configure_codec(uint8_t cad, uint8_t afg)
{
    uint32_t sub;
    uint32_t afg_out_caps;
    uint32_t afg_in_caps;
    uint8_t w_start, w_cnt, i;
    uint8_t dac_nids[16];
    uint8_t dac_cnt = 0U;
    uint8_t pin_cnt = 0U;

    /* Power on Audio Function Group (D0) */
    (void)hda_cmd12(cad, afg, HDA_VERB_SET_POWER_STATE, 0x00U, NULL);
    pit_mdelay(10U);

    afg_out_caps = hda_get_param(cad, afg, HDA_PARAM_AMP_OUT_CAPS);
    afg_in_caps  = hda_get_param(cad, afg, HDA_PARAM_AMP_IN_CAPS);

    sub = hda_get_param(cad, afg, HDA_PARAM_SUB_NODES);
    w_start = (uint8_t)((sub >> 16) & 0xFFU);
    w_cnt   = (uint8_t)(sub & 0xFFU);

    /* Pass 1: Configure all Audio Output (DAC) and Mixer/Selector widgets */
    for (i = 0U; i < w_cnt; i++) {
        uint8_t nid = (uint8_t)(w_start + i);
        uint32_t wcaps = hda_get_param(cad, nid, HDA_PARAM_AUDIO_WCAPS);
        uint8_t wtype = (uint8_t)((wcaps >> 20) & 0x0FU);

        if (wtype == 0U) {
            /* Audio Output (DAC) */
            if ((wcaps & (1U << 9)) != 0U) {
                continue; /* Skip digital-only SPDIF/HDMI DAC when routing analog */
            }
            (void)hda_cmd12(cad, nid, HDA_VERB_SET_POWER_STATE, 0x00U, NULL);
            (void)hda_cmd12(cad, nid, HDA_VERB_SET_STREAM_CHAN,
                            (uint8_t)(HDA_STREAM_TAG << 4), NULL);
            (void)hda_cmd4(cad, nid, HDA_VERB_SET_CONV_FMT, HDA_FMT_48K_S16_STEREO, NULL);
            hda_unmute_out_amp(cad, nid, wcaps, afg_out_caps);
            if (dac_cnt < 16U) {
                dac_nids[dac_cnt++] = nid;
            }
        } else if (wtype == 2U || wtype == 3U) {
            /* Audio Mixer (2) or Selector (3) */
            (void)hda_cmd12(cad, nid, HDA_VERB_SET_POWER_STATE, 0x00U, NULL);
            hda_unmute_out_amp(cad, nid, wcaps, afg_out_caps);
            hda_unmute_in_amps(cad, nid, wcaps, afg_in_caps);
        }
    }

    /* Pass 2: Configure all Output Pin Complexes (Line-Out=0, Speaker=1, HP-Out=2) */
    for (i = 0U; i < w_cnt; i++) {
        uint8_t nid = (uint8_t)(w_start + i);
        uint32_t wcaps = hda_get_param(cad, nid, HDA_PARAM_AUDIO_WCAPS);
        uint8_t wtype = (uint8_t)((wcaps >> 20) & 0x0FU);

        if (wtype == 4U) {
            uint32_t pincap = hda_get_param(cad, nid, HDA_PARAM_PIN_CAPS);
            uint32_t defcfg = 0U;
            uint8_t conn, dev, pin_ctl;

            if ((pincap & (1U << 4)) == 0U) {
                continue; /* Not output-capable */
            }
            (void)hda_cmd12(cad, nid, HDA_VERB_GET_PIN_CFG, 0U, &defcfg);
            conn = (uint8_t)((defcfg >> 30) & 0x03U);
            dev  = (uint8_t)((defcfg >> 20) & 0x0FU);
            if (conn == 1U || (dev != 0U && dev != 1U && dev != 2U)) {
                continue;
            }

            (void)hda_cmd12(cad, nid, HDA_VERB_SET_POWER_STATE, 0x00U, NULL);

            /* Enable Pin Output (bit 6) and Headphone Amp (bit 7) if supported */
            pin_ctl = 0x40U;
            if ((pincap & (1U << 3)) != 0U) {
                pin_ctl |= 0x80U;
            }
            (void)hda_cmd12(cad, nid, HDA_VERB_SET_PIN_CTL, pin_ctl, NULL);

            /* Enable EAPD (External Amplifier Power Down = bit 1) for laptop speakers/HP */
            if ((pincap & (1U << 16)) != 0U) {
                (void)hda_cmd12(cad, nid, HDA_VERB_SET_EAPD, 0x02U, NULL);
            }

            hda_unmute_out_amp(cad, nid, wcaps, afg_out_caps);

            /* Ensure pin connection selector points to an active DAC if it has multiple inputs */
            if ((wcaps & (1U << 8)) != 0U) {
                uint32_t clen = hda_get_param(cad, nid, HDA_PARAM_CONN_LIST_LEN) & 0x7FU;
                if (clen > 1U) {
                    uint32_t clist = 0U;
                    uint32_t ci;
                    (void)hda_cmd12(cad, nid, HDA_VERB_GET_CONN_LIST, 0U, &clist);
                    for (ci = 0U; ci < clen && ci < 4U; ci++) {
                        uint8_t src_nid = (uint8_t)((clist >> (ci * 8U)) & 0x7FU);
                        uint8_t di;
                        bool_t found = FALSE;
                        for (di = 0U; di < dac_cnt; di++) {
                            if (dac_nids[di] == src_nid) {
                                (void)hda_cmd12(cad, nid, HDA_VERB_SET_CONN_SEL, (uint8_t)ci, NULL);
                                found = TRUE;
                                break;
                            }
                        }
                        if (found) {
                            break;
                        }
                    }
                }
            }
            pin_cnt++;
        }
    }

    hda_state.dac_count = dac_cnt;
    hda_state.pin_count = pin_cnt;
    return (dac_cnt > 0U && pin_cnt > 0U) ? 0 : -1;
}

static void hda_stream_hw_reset(void)
{
    int wait;

    /* Stop stream first */
    hda_write8(sd_base, HDA_SD_CTL, 0x00U);
    for (wait = 0; wait < 50; wait++) {
        if ((hda_read8(sd_base, HDA_SD_CTL) & 0x02U) == 0U) {
            break;
        }
        pit_udelay(200U);
    }

    /* Enter Stream Reset (SRST = 1) */
    hda_write8(sd_base, HDA_SD_CTL, 0x01U);
    for (wait = 0; wait < 50; wait++) {
        if ((hda_read8(sd_base, HDA_SD_CTL) & 0x01U) != 0U) {
            break;
        }
        pit_udelay(200U);
    }

    /* Exit Stream Reset (SRST = 0) */
    hda_write8(sd_base, HDA_SD_CTL, 0x00U);
    for (wait = 0; wait < 50; wait++) {
        if ((hda_read8(sd_base, HDA_SD_CTL) & 0x01U) == 0U) {
            break;
        }
        pit_udelay(200U);
    }

    /* Clear RW1C stream status bits */
    hda_write8(sd_base, HDA_SD_STS, 0x1CU);
}

static void hda_stream_prepare(void)
{
    uint32_t i;

    hda_stream_hw_reset();

    memset(pcm_ring, 0, HDA_RING_BYTES);
    for (i = 0U; i < HDA_BDL_ENTRIES; i++) {
        bdl_buf[i].addr_lo = (uint32_t)(uintptr_t)&pcm_ring[i * HDA_BDL_CHUNK_BYTES];
        bdl_buf[i].addr_hi = 0U;
        bdl_buf[i].length  = HDA_BDL_CHUNK_BYTES;
        bdl_buf[i].ioc     = 0U;
    }
    cpu_memory_barrier();

    /* Program Output Stream 0: tag=1, 48 kHz 16-bit stereo, cyclic 32 KiB BDL */
    hda_write8(sd_base, HDA_SD_CTL_HI, (uint8_t)(HDA_STREAM_TAG << 4));
    hda_write32(sd_base, HDA_SD_CBL, HDA_RING_BYTES);
    hda_write16(sd_base, HDA_SD_LVI, (uint16_t)(HDA_BDL_ENTRIES - 1U));
    hda_write16(sd_base, HDA_SD_FMT, HDA_FMT_48K_S16_STEREO);
    hda_write32(sd_base, HDA_SD_BDPL, (uint32_t)(uintptr_t)bdl_buf);
    hda_write32(sd_base, HDA_SD_BDPU, 0U);
    hda_write8(sd_base, HDA_SD_STS, 0x1CU);

    ring_write_pos = 0U;
    stream_running = FALSE;
    prev_l = 0;
    prev_r = 0;
    have_prev = FALSE;
}

static void hda_stream_start(void)
{
    if (!stream_running && sd_base != NULL) {
        cpu_memory_barrier();
        hda_write8(sd_base, HDA_SD_CTL, 0x02U); /* RUN = 1 */
        stream_running = TRUE;
    }
}

static void hda_push_stereo_s16(int16_t l, int16_t r)
{
    /* Wait for ring space if stream is running so we never overwrite unplayed DMA audio */
    if (stream_running) {
        int wait = 0;
        while (wait < 150) {
            uint32_t lpib = hda_read32(sd_base, HDA_SD_LPIB) % HDA_RING_BYTES;
            uint32_t used = (ring_write_pos >= lpib)
                                ? (ring_write_pos - lpib)
                                : ((HDA_RING_BYTES - lpib) + ring_write_pos);
            if (used < (HDA_RING_BYTES - 1024U)) {
                break;
            }
            pit_mdelay(2U);
            wait++;
        }
    }

    pcm_ring[ring_write_pos]      = (uint8_t)((uint16_t)l & 0xFFU);
    pcm_ring[ring_write_pos + 1U] = (uint8_t)(((uint16_t)l >> 8) & 0xFFU);
    pcm_ring[ring_write_pos + 2U] = (uint8_t)((uint16_t)r & 0xFFU);
    pcm_ring[ring_write_pos + 3U] = (uint8_t)(((uint16_t)r >> 8) & 0xFFU);

    ring_write_pos += 4U;
    if (ring_write_pos >= HDA_RING_BYTES) {
        ring_write_pos = 0U;
    }
    hda_state.frames_played++;

    /* Start DMA once we have ~42 ms (8192 bytes) prefilled */
    if (!stream_running && ring_write_pos >= HDA_BDL_CHUNK_BYTES) {
        hda_stream_start();
    }
}

void hda_reset_stream(void)
{
    if (!hda_state.present || sd_base == NULL) {
        return;
    }
    hda_stream_prepare();
}

int32_t hda_write_pcm_u8_8k(const uint8_t *samples, uint32_t len, uint32_t channels)
{
    uint32_t pos = 0U;
    uint32_t step;

    if (!hda_state.present || sd_base == NULL || samples == NULL) {
        return -1;
    }
    if (len == 0U) {
        hda_drain();
        return 0;
    }
    step = (channels == 2U) ? 2U : 1U;

    while (pos + step <= len) {
        int32_t cur_l = ((int32_t)samples[pos] - 128) << 8;
        int32_t cur_r = (step == 2U) ? (((int32_t)samples[pos + 1U] - 128) << 8) : cur_l;
        int k;

        if (!have_prev) {
            prev_l = cur_l;
            prev_r = cur_r;
            have_prev = TRUE;
        }

        /* Exact 6x linear interpolation upsampling: 8000 Hz -> 48000 Hz */
        for (k = 0; k < 6; k++) {
            int32_t sl = prev_l + (((cur_l - prev_l) * k) / 6);
            int32_t sr = prev_r + (((cur_r - prev_r) * k) / 6);
            hda_push_stereo_s16((int16_t)sl, (int16_t)sr);
        }

        prev_l = cur_l;
        prev_r = cur_r;
        pos += step;
    }

    return (int32_t)pos;
}

void hda_drain(void)
{
    uint32_t i;
    int wait;

    if (!hda_state.present || sd_base == NULL) {
        return;
    }

    /* If clip was shorter than prefill threshold, start DMA now */
    if (!stream_running && ring_write_pos > 0U) {
        hda_stream_start();
    }

    if (stream_running) {
        uint32_t prev_lpib;
        uint32_t bytes_to_drain;
        uint32_t drained = 0U;
        int stall_ticks = 0;

        /* Append 512 frames (~10.6 ms) of trailing silence so DMA tail finishes cleanly */
        for (i = 0U; i < 512U; i++) {
            hda_push_stereo_s16(0, 0);
        }

        prev_lpib = hda_read32(sd_base, HDA_SD_LPIB) % HDA_RING_BYTES;
        bytes_to_drain = (ring_write_pos >= prev_lpib)
                             ? (ring_write_pos - prev_lpib)
                             : ((HDA_RING_BYTES - prev_lpib) + ring_write_pos);

        /* Accumulate LPIB progress until all buffered audio + silence tail has been read by DMA */
        for (wait = 0; wait < 250 && drained < bytes_to_drain; wait++) {
            uint32_t cur_lpib = hda_read32(sd_base, HDA_SD_LPIB) % HDA_RING_BYTES;
            uint32_t delta = (cur_lpib >= prev_lpib)
                                 ? (cur_lpib - prev_lpib)
                                 : ((HDA_RING_BYTES - prev_lpib) + cur_lpib);
            if (delta > 0U) {
                drained += delta;
                prev_lpib = cur_lpib;
                stall_ticks = 0;
            } else {
                stall_ticks++;
                if (stall_ticks >= 40) {
                    break; /* Hardware LPIB not advancing */
                }
            }
            pit_mdelay(2U);
        }
        pit_mdelay(20U);
    }

    hda_stream_prepare();
}

int hda_init(void)
{
    struct pci_device pci_dev;
    uint16_t gcap;
    uint16_t statests;
    uint32_t iss, oss;
    uint32_t best_vid = 0U;
    uint8_t  best_cad = 0xFFU;
    uint8_t  best_afg = 0U;
    int      best_pins = -1;
    uint8_t  cad;
    int      wait;

    memset(&hda_state, 0, sizeof(hda_state));
    hda_base = NULL;
    sd_base  = NULL;

    /* PCI Class 0x04 (Multimedia), Subclass 0x03 (HD Audio), any prog-if (0x00 or 0x80) */
    if (pci_find_subclass_nth(0x04U, 0x03U, 0, &pci_dev) < 0) {
        kprintf("[HDA] No Intel HD Audio controller found\n");
        return -1;
    }

    if (pci_dev.bar0_mmio == 0UL) {
        kprintf("[HDA] Invalid BAR0 MMIO address\n");
        return -1;
    }

    /* On Intel HDA controllers, clear PCI TCSEL (0x44 bits 2:0 -> TC0) for snooped DMA */
    if (pci_dev.vendor_id == 0x8086U) {
        uint32_t tcsel = pci_read32(pci_dev.bus, pci_dev.slot, pci_dev.func, 0x44);
        pci_write32(pci_dev.bus, pci_dev.slot, pci_dev.func, 0x44, tcsel & ~0x07UL);
    }

    hda_base = (volatile uint8_t *)(uintptr_t)pci_dev.bar0_mmio;
    gcap = hda_read16(hda_base, HDA_REG_GCAP);
    if (gcap == 0xFFFFU || gcap == 0U) {
        kprintf("[HDA] MMIO at 0x%08x inaccessible (GCAP=0x%04x)\n",
                pci_dev.bar0_mmio, (uint32_t)gcap);
        hda_base = NULL;
        return -1;
    }

    iss = (uint32_t)((gcap >> 8) & 0x0FU);
    oss = (uint32_t)((gcap >> 12) & 0x0FU);
    if (oss == 0U) {
        kprintf("[HDA] Controller reports 0 output streams\n");
        hda_base = NULL;
        return -1;
    }

    /* Output Stream 0 sits immediately after ISS input streams at 0x80 + ISS * 0x20 */
    sd_base = hda_base + 0x80U + (iss * 0x20U);

    /* Reset HDA controller (GCTL.CRST 0 -> 1) */
    hda_write32(hda_base, HDA_REG_GCTL, 0U);
    for (wait = 0; wait < 100; wait++) {
        if ((hda_read32(hda_base, HDA_REG_GCTL) & 0x01U) == 0U) {
            break;
        }
        pit_mdelay(1U);
    }

    hda_write32(hda_base, HDA_REG_GCTL, 0x01U);
    for (wait = 0; wait < 100; wait++) {
        if ((hda_read32(hda_base, HDA_REG_GCTL) & 0x01U) != 0U) {
            break;
        }
        pit_mdelay(1U);
    }

    /* Disable controller interrupts (polled mode) */
    hda_write32(hda_base, HDA_REG_INTCTL, 0U);
    hda_write16(hda_base, HDA_REG_WAKEEN, 0U);

    /* Wait for codecs to enumerate and assert STATESTS */
    pit_mdelay(10U);
    statests = hda_read16(hda_base, HDA_REG_STATESTS);
    if (statests == 0U) {
        pit_mdelay(25U);
        statests = hda_read16(hda_base, HDA_REG_STATESTS);
    }
    if (statests == 0U) {
        kprintf("[HDA] No HDA codecs detected (STATESTS=0x0000)\n");
        hda_base = NULL;
        sd_base  = NULL;
        return -1;
    }

    hda_setup_dma_buffers();
    if (hda_corb_rirb_init() < 0) {
        kprintf("[HDA] CORB/RIRB initialization failed\n");
        hda_base = NULL;
        sd_base  = NULL;
        return -1;
    }

    /* Discover codecs and prefer the one with analog Speaker/HP/LineOut pins */
    for (cad = 0U; cad < 15U; cad++) {
        uint8_t afg = 0U;
        uint32_t vid = 0U;
        int apins = 0;
        if ((statests & (uint16_t)(1U << cad)) == 0U) {
            continue;
        }
        if (hda_probe_codec(cad, &afg, &vid, &apins) == 0) {
            if (apins > best_pins) {
                best_pins = apins;
                best_cad  = cad;
                best_afg  = afg;
                best_vid  = vid;
            }
        }
    }

    if (best_cad == 0xFFU) {
        kprintf("[HDA] No audio codec AFG found (STATESTS=0x%04x)\n", (uint32_t)statests);
        hda_base = NULL;
        sd_base  = NULL;
        return -1;
    }

    if (hda_configure_codec(best_cad, best_afg) < 0) {
        kprintf("[HDA] Codec %u (0x%08x) has no usable analog output path\n",
                (uint32_t)best_cad, best_vid);
        hda_base = NULL;
        sd_base  = NULL;
        return -1;
    }

    hda_stream_prepare();

    hda_state.present         = TRUE;
    hda_state.bus             = pci_dev.bus;
    hda_state.slot            = pci_dev.slot;
    hda_state.func            = pci_dev.func;
    hda_state.vendor_id       = pci_dev.vendor_id;
    hda_state.device_id       = pci_dev.device_id;
    hda_state.bar0_mmio       = pci_dev.bar0_mmio;
    hda_state.codec_addr      = best_cad;
    hda_state.codec_vendor_id = best_vid;
    hda_state.afg_nid         = best_afg;
    hda_state.frames_played   = 0U;

    kprintf("[HDA] Intel HD Audio ready (BAR0=0x%08x, ISS=%u OSS=%u, codec=%u id=0x%08x AFG=0x%02x DACs=%u Pins=%u, 48kHz S16 stereo)\n",
            hda_state.bar0_mmio, iss, oss,
            (uint32_t)best_cad, best_vid, (uint32_t)best_afg,
            (uint32_t)hda_state.dac_count, (uint32_t)hda_state.pin_count);
    return 0;
}

bool_t hda_is_ready(void)
{
    return hda_state.present;
}

void hda_get_info(struct hda_info *out)
{
    if (out != NULL) {
        *out = hda_state;
    }
}
