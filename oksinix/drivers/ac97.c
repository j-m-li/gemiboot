/* SPDX-License-Identifier: CC0-1.0 */
/*
 * Public Domain (CC0 1.0 Universal)
 * Oksinix x86 32-bit kernel - Intel ICH AC'97 Audio Driver
 *
 * Implements Intel ICH AC'97 NAM/NABM initialization, 32-entry BDL cyclic DMA
 * streaming at 48 kHz 16-bit signed LE stereo, and 6x linear-interpolated
 * 8-bit unsigned 8000 Hz mono/stereo PCM upsampling.
 */

#include "ac97.h"
#include "pci.h"
#include "pit.h"
#include "io.h"
#include "serial.h"
#include "string.h"

/* NAM (Native Audio Mixer) 16-bit I/O register offsets */
#define AC97_NAM_RESET        0x00U
#define AC97_NAM_MASTER_VOL   0x02U
#define AC97_NAM_AUX_OUT_VOL  0x04U
#define AC97_NAM_MONO_VOL     0x06U
#define AC97_NAM_PCM_OUT_VOL  0x18U
#define AC97_NAM_EXT_ID       0x28U
#define AC97_NAM_EXT_CTRL     0x2AU
#define AC97_NAM_FRONT_RATE   0x2CU
#define AC97_NAM_VENDOR_ID1   0x7CU
#define AC97_NAM_VENDOR_ID2   0x7EU

/* NABM (Native Audio Bus Master) I/O register offsets */
#define AC97_PO_BDBAR         0x10U  /* 32-bit: PCM Out BDL base address */
#define AC97_PO_CIV           0x14U  /* 8-bit:  Current Index Value (0..31) */
#define AC97_PO_LVI           0x15U  /* 8-bit:  Last Valid Index (0..31) */
#define AC97_PO_SR            0x16U  /* 16-bit: Status Register */
#define AC97_PO_PICB          0x18U  /* 16-bit: Position In Current Buffer (16-bit samples) */
#define AC97_PO_PIV           0x1AU  /* 8-bit:  Prefetched Index Value */
#define AC97_PO_CR            0x1BU  /* 8-bit:  Control Register */
#define AC97_GLOB_CNT         0x2CU  /* 32-bit: Global Control */
#define AC97_GLOB_STA         0x30U  /* 32-bit: Global Status */

/* PO_SR bits */
#define AC97_SR_DCH           0x0001U /* DMA Controller Halted */
#define AC97_SR_CELV          0x0002U /* Current Equals Last Valid */
#define AC97_SR_LVBCI         0x0004U /* Last Valid Buffer Completion */
#define AC97_SR_BCIS          0x0008U /* Buffer Completion Interrupt Status */
#define AC97_SR_FIFOE         0x0010U /* FIFO Error */
#define AC97_SR_CLEAR_MASK    0x001CU /* RW1C status bits */

/* PO_CR bits */
#define AC97_CR_RPBM          0x01U   /* Run/Pause Bus Master */
#define AC97_CR_RR            0x02U   /* Reset Registers */

/* BDL flags */
#define AC97_BDL_BUP          0x4000U /* Buffer Underrun Policy: output silence/last sample */

/* 32 BDL entries x 1024 bytes = 32768 bytes (~170.6 ms @ 48 kHz 16-bit stereo) */
#define AC97_BDL_ENTRIES      32U
#define AC97_CHUNK_BYTES      1024U
#define AC97_CHUNK_SAMPLES16  (AC97_CHUNK_BYTES / 2U) /* 512 16-bit samples = 256 stereo frames */
#define AC97_DMA_POOL_BYTES   (512U + (AC97_BDL_ENTRIES * AC97_CHUNK_BYTES) + 128U)

struct ac97_bdl_entry {
    uint32_t addr;
    uint16_t samples;
    uint16_t flags;
};

static uint8_t                ac97_dma_pool[AC97_DMA_POOL_BYTES];
static struct ac97_bdl_entry *ac97_bdl     = NULL;
static uint8_t               *ac97_pcm_buf = NULL;

static struct ac97_info       ac97_state;
static uint16_t               nambar       = 0U;
static uint16_t               nabmbar      = 0U;

static bool_t                 stream_started = FALSE;
static uint8_t                write_idx      = 0U;
static uint32_t               write_off      = 0U;
static uint32_t               queued_slots   = 0U;
static int32_t                prev_l         = 0;
static int32_t                prev_r         = 0;
static bool_t                 have_prev      = FALSE;

static void ac97_setup_dma_buffers(void)
{
    uintptr_t p = (uintptr_t)&ac97_dma_pool[0];

    p = (p + 63U) & ~(uintptr_t)63U;
    ac97_bdl = (struct ac97_bdl_entry *)p;
    p += 256U;

    p = (p + 63U) & ~(uintptr_t)63U;
    ac97_pcm_buf = (uint8_t *)p;

    memset(ac97_dma_pool, 0, sizeof(ac97_dma_pool));
}

static void ac97_po_hw_reset(void)
{
    int wait;

    /* Pause DMA and assert Register Reset (RR) */
    outb((uint16_t)(nabmbar + AC97_PO_CR), 0x00U);
    outb((uint16_t)(nabmbar + AC97_PO_CR), AC97_CR_RR);
    for (wait = 0; wait < 50; wait++) {
        if ((inb((uint16_t)(nabmbar + AC97_PO_CR)) & AC97_CR_RR) == 0U) {
            break;
        }
        pit_udelay(200U);
    }
    outw((uint16_t)(nabmbar + AC97_PO_SR), AC97_SR_CLEAR_MASK);
}

static void ac97_stream_prepare(void)
{
    uint32_t i;

    ac97_po_hw_reset();
    memset(ac97_pcm_buf, 0, AC97_BDL_ENTRIES * AC97_CHUNK_BYTES);

    for (i = 0U; i < AC97_BDL_ENTRIES; i++) {
        ac97_bdl[i].addr    = (uint32_t)(uintptr_t)&ac97_pcm_buf[i * AC97_CHUNK_BYTES];
        ac97_bdl[i].samples = (uint16_t)AC97_CHUNK_SAMPLES16;
        ac97_bdl[i].flags   = 0U;
    }
    cpu_memory_barrier();

    outl((uint16_t)(nabmbar + AC97_PO_BDBAR), (uint32_t)(uintptr_t)ac97_bdl);
    outw((uint16_t)(nabmbar + AC97_PO_SR), AC97_SR_CLEAR_MASK);

    stream_started = FALSE;
    write_idx      = 0U;
    write_off      = 0U;
    queued_slots   = 0U;
    prev_l         = 0;
    prev_r         = 0;
    have_prev      = FALSE;
}

static void ac97_ensure_running(void)
{
    uint16_t sr = inw((uint16_t)(nabmbar + AC97_PO_SR));
    if (!stream_started || (sr & AC97_SR_DCH) != 0U) {
        outw((uint16_t)(nabmbar + AC97_PO_SR), AC97_SR_CLEAR_MASK);
        outb((uint16_t)(nabmbar + AC97_PO_CR), AC97_CR_RPBM);
        stream_started = TRUE;
    }
}

static void ac97_submit_slot(uint8_t idx, uint16_t samples16, uint16_t flags)
{
    ac97_bdl[idx].addr    = (uint32_t)(uintptr_t)&ac97_pcm_buf[(uint32_t)idx * AC97_CHUNK_BYTES];
    ac97_bdl[idx].samples = samples16;
    ac97_bdl[idx].flags   = flags;
    cpu_memory_barrier();

    outb((uint16_t)(nabmbar + AC97_PO_LVI), idx);
    queued_slots++;

    /* Start DMA once 4 chunks (~21 ms) are prefilled, or resume if halted */
    if (queued_slots >= 4U || (stream_started && (inw((uint16_t)(nabmbar + AC97_PO_SR)) & AC97_SR_DCH) != 0U)) {
        ac97_ensure_running();
    }
}

static void ac97_wait_slot_free(uint8_t next_idx)
{
    int wait;

    if (!stream_started) {
        return;
    }
    for (wait = 0; wait < 200; wait++) {
        uint16_t sr = inw((uint16_t)(nabmbar + AC97_PO_SR));
        uint8_t civ = (uint8_t)(inb((uint16_t)(nabmbar + AC97_PO_CIV)) & 0x1FU);
        uint8_t guard1 = (uint8_t)((next_idx + 1U) & 0x1FU);

        if ((sr & AC97_SR_DCH) != 0U) {
            break; /* DMA halted, all slots free */
        }
        if (next_idx != civ && guard1 != civ) {
            break;
        }
        pit_mdelay(2U);
    }
}

static void ac97_push_stereo_s16(int16_t l, int16_t r)
{
    uint8_t *dst;

    if (write_off == 0U) {
        ac97_wait_slot_free(write_idx);
    }

    dst = &ac97_pcm_buf[(uint32_t)write_idx * AC97_CHUNK_BYTES + write_off];
    dst[0] = (uint8_t)((uint16_t)l & 0xFFU);
    dst[1] = (uint8_t)(((uint16_t)l >> 8) & 0xFFU);
    dst[2] = (uint8_t)((uint16_t)r & 0xFFU);
    dst[3] = (uint8_t)(((uint16_t)r >> 8) & 0xFFU);

    write_off += 4U;
    ac97_state.frames_played++;

    if (write_off >= AC97_CHUNK_BYTES) {
        ac97_submit_slot(write_idx, (uint16_t)AC97_CHUNK_SAMPLES16, 0U);
        write_idx = (uint8_t)((write_idx + 1U) & 0x1FU);
        write_off = 0U;
    }
}

void ac97_reset_stream(void)
{
    if (!ac97_state.present) {
        return;
    }
    ac97_stream_prepare();
}

int32_t ac97_write_pcm_u8_8k(const uint8_t *samples, uint32_t len, uint32_t channels)
{
    uint32_t pos = 0U;
    uint32_t step;

    if (!ac97_state.present || samples == NULL) {
        return -1;
    }
    if (len == 0U) {
        ac97_drain();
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
            ac97_push_stereo_s16((int16_t)sl, (int16_t)sr);
        }

        prev_l = cur_l;
        prev_r = cur_r;
        pos += step;
    }

    return (int32_t)pos;
}

void ac97_drain(void)
{
    int wait;

    if (!ac97_state.present) {
        return;
    }

    /* Flush any partial final slot padded with silence */
    if (write_off > 0U) {
        uint8_t *dst = &ac97_pcm_buf[(uint32_t)write_idx * AC97_CHUNK_BYTES];
        memset(&dst[write_off], 0, AC97_CHUNK_BYTES - write_off);
        ac97_submit_slot(write_idx, (uint16_t)AC97_CHUNK_SAMPLES16, AC97_BDL_BUP);
        write_idx = (uint8_t)((write_idx + 1U) & 0x1FU);
        write_off = 0U;
    }

    if (queued_slots > 0U) {
        /* Append 2 trailing silence chunks (~10.6 ms) with BUP so audio tail finishes cleanly */
        uint8_t s;
        for (s = 0U; s < 2U; s++) {
            uint8_t *dst;
            ac97_wait_slot_free(write_idx);
            dst = &ac97_pcm_buf[(uint32_t)write_idx * AC97_CHUNK_BYTES];
            memset(dst, 0, AC97_CHUNK_BYTES);
            ac97_submit_slot(write_idx, (uint16_t)AC97_CHUNK_SAMPLES16, AC97_BDL_BUP);
            write_idx = (uint8_t)((write_idx + 1U) & 0x1FU);
        }

        ac97_ensure_running();

        /* Wait until DMA Controller Halted (DCH=1), bounded to 500 ms */
        for (wait = 0; wait < 250; wait++) {
            if ((inw((uint16_t)(nabmbar + AC97_PO_SR)) & AC97_SR_DCH) != 0U) {
                break;
            }
            pit_mdelay(2U);
        }
        pit_mdelay(20U);
    }

    ac97_stream_prepare();
}

int ac97_init(void)
{
    struct pci_device pci_dev;
    uint32_t bar0, bar1;
    uint32_t glob_cnt;
    uint16_t ext_id, id1, id2;
    uint32_t rate = 48000U;
    bool_t vra = FALSE;
    int wait;

    memset(&ac97_state, 0, sizeof(ac97_state));
    nambar  = 0U;
    nabmbar = 0U;

    /* PCI Class 0x04 (Multimedia), Subclass 0x01 (Audio / AC'97) */
    if (pci_find_subclass_nth(0x04U, 0x01U, 0, &pci_dev) < 0) {
        return -1;
    }

    bar0 = pci_read32(pci_dev.bus, pci_dev.slot, pci_dev.func, 0x10);
    bar1 = pci_read32(pci_dev.bus, pci_dev.slot, pci_dev.func, 0x14);
    if ((bar0 & 0x01U) == 0U || (bar1 & 0x01U) == 0U) {
        kprintf("[AC97] Expected I/O BAR0/BAR1 (BAR0=0x%08x BAR1=0x%08x)\n", bar0, bar1);
        return -1;
    }
    nambar  = (uint16_t)(bar0 & 0xFFFCU);
    nabmbar = (uint16_t)(bar1 & 0xFFFCU);
    if (nambar == 0U || nabmbar == 0U) {
        return -1;
    }

    /* Take AC-link out of Cold Reset (GLOB_CNT bit 1 = 1, GIE = 0 polled) */
    glob_cnt = inl((uint16_t)(nabmbar + AC97_GLOB_CNT));
    outl((uint16_t)(nabmbar + AC97_GLOB_CNT), (glob_cnt & ~0x00000001UL) | 0x00000002UL);
    pit_mdelay(10U);

    /* Wait for Primary Codec Ready (GLOB_STA bit 8) */
    for (wait = 0; wait < 100; wait++) {
        if ((inl((uint16_t)(nabmbar + AC97_GLOB_STA)) & 0x00000100UL) != 0UL) {
            break;
        }
        pit_mdelay(2U);
    }

    /* Soft-reset AC'97 mixer codec registers */
    outw((uint16_t)(nambar + AC97_NAM_RESET), 0x0000U);
    pit_mdelay(5U);

    id1 = inw((uint16_t)(nambar + AC97_NAM_VENDOR_ID1));
    id2 = inw((uint16_t)(nambar + AC97_NAM_VENDOR_ID2));

    /* Check Variable Rate Audio (VRA) and configure 48000 Hz stereo PCM output */
    ext_id = inw((uint16_t)(nambar + AC97_NAM_EXT_ID));
    if ((ext_id & 0x0001U) != 0U) {
        uint16_t ext_ctrl = inw((uint16_t)(nambar + AC97_NAM_EXT_CTRL));
        outw((uint16_t)(nambar + AC97_NAM_EXT_CTRL), (uint16_t)(ext_ctrl | 0x0001U));
        outw((uint16_t)(nambar + AC97_NAM_FRONT_RATE), 48000U);
        rate = (uint32_t)inw((uint16_t)(nambar + AC97_NAM_FRONT_RATE));
        if (rate == 0U) {
            rate = 48000U;
        }
        vra = TRUE;
    }

    /* Unmute Master (-6 dB), Aux/HP (0 dB), Mono (0 dB), and PCM Out (0 dB unity = 0x0808) */
    outw((uint16_t)(nambar + AC97_NAM_MASTER_VOL),  0x0404U);
    outw((uint16_t)(nambar + AC97_NAM_AUX_OUT_VOL), 0x0000U);
    outw((uint16_t)(nambar + AC97_NAM_MONO_VOL),    0x0000U);
    outw((uint16_t)(nambar + AC97_NAM_PCM_OUT_VOL), 0x0808U);

    ac97_setup_dma_buffers();
    ac97_stream_prepare();

    ac97_state.present         = TRUE;
    ac97_state.bus             = pci_dev.bus;
    ac97_state.slot            = pci_dev.slot;
    ac97_state.func            = pci_dev.func;
    ac97_state.vendor_id       = pci_dev.vendor_id;
    ac97_state.device_id       = pci_dev.device_id;
    ac97_state.nambar          = nambar;
    ac97_state.nabmbar         = nabmbar;
    ac97_state.codec_vendor_id = ((uint32_t)id1 << 16) | (uint32_t)id2;
    ac97_state.vra_supported   = vra;
    ac97_state.sample_rate     = rate;
    ac97_state.frames_played   = 0U;

    kprintf("[AC97] Intel AC'97 Audio ready (NAM=0x%04x NABM=0x%04x codec=0x%08x rate=%uHz VRA=%u)\n",
            (uint32_t)nambar, (uint32_t)nabmbar,
            ac97_state.codec_vendor_id, rate, vra ? 1U : 0U);
    return 0;
}

bool_t ac97_is_ready(void)
{
    return ac97_state.present;
}

void ac97_get_info(struct ac97_info *out)
{
    if (out != NULL) {
        *out = ac97_state;
    }
}
