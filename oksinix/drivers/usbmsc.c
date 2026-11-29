/* SPDX-License-Identifier: CC0-1.0 */
/*
 * Public Domain (CC0 1.0 Universal)
 * Oksinix x86 32-bit kernel - USB Mass Storage (BOT/SCSI) Driver
 */

#include "xhci_internal.h"
#include "pit.h"
#include "serial.h"
#include "string.h"

static uint8_t                 *msc_cbw_buf  = NULL;
static uint8_t                 *msc_csw_buf  = NULL;
static uint8_t                 *msc_data_buf = NULL;
static uint32_t                 msc_cbw_tag  = 1;

#define MSC_INIT_NONE      0U
#define MSC_INIT_INQUIRY   1U
#define MSC_INIT_TUR       2U
#define MSC_INIT_READ_CAP  3U

struct usbmsc_init_state {
    struct xhci_usb_dev *dev;
    uint8_t              stage;
    uint8_t              retries;
    uint8_t              xport_errs;
    uint32_t             next_tick;
    struct xhci_msc_info info;
};

static struct xhci_usb_dev     *msc_devs[XHCI_MAX_MSC_DEVS];
static struct xhci_msc_info     msc_infos[XHCI_MAX_MSC_DEVS];
static struct usbmsc_init_state msc_pending[XHCI_MAX_MSC_DEVS];
static int                      num_msc_devs = 0;

void usbmsc_reset(void)
{
    int i;

    msc_cbw_buf  = NULL;
    msc_csw_buf  = NULL;
    msc_data_buf = NULL;
    msc_cbw_tag  = 1;
    num_msc_devs = 0;
    for (i = 0; i < XHCI_MAX_MSC_DEVS; i++) {
        msc_devs[i] = NULL;
    }
    memset(msc_infos, 0, sizeof(msc_infos));
    memset(msc_pending, 0, sizeof(msc_pending));
}

static void usbmsc_bot_reset(struct xhci_usb_dev *dev)
{
    /* Bulk-Only Mass Storage Reset (class-specific request 0xFF) */
    if (xhci_control_transfer(dev, 0x21U, 0xFFU, 0, dev->iface_num, 0, NULL) < 0) {
        /* Device unresponsive or unplugged: avoid chaining extra EP0 timeouts */
        return;
    }
    xhci_clear_bulk_stall(dev, TRUE);
    xhci_clear_bulk_stall(dev, FALSE);
    pit_mdelay(10U);
}

static int usbmsc_bot_cmd(struct xhci_usb_dev *dev,
                          const uint8_t *cdb, uint8_t cdb_len,
                          bool_t dir_in, void *data_buf, uint32_t data_len)
{
    uint32_t tag = msc_cbw_tag++;
    int data_rc = 0;
    int csw_rc;

    memset(msc_cbw_buf, 0, 31);
    msc_cbw_buf[0]  = 0x55;
    msc_cbw_buf[1]  = 0x53;
    msc_cbw_buf[2]  = 0x42;
    msc_cbw_buf[3]  = 0x43;
    msc_cbw_buf[4]  = (uint8_t)(tag & 0xFFU);
    msc_cbw_buf[5]  = (uint8_t)((tag >> 8) & 0xFFU);
    msc_cbw_buf[6]  = (uint8_t)((tag >> 16) & 0xFFU);
    msc_cbw_buf[7]  = (uint8_t)((tag >> 24) & 0xFFU);
    msc_cbw_buf[8]  = (uint8_t)(data_len & 0xFFU);
    msc_cbw_buf[9]  = (uint8_t)((data_len >> 8) & 0xFFU);
    msc_cbw_buf[10] = (uint8_t)((data_len >> 16) & 0xFFU);
    msc_cbw_buf[11] = (uint8_t)((data_len >> 24) & 0xFFU);
    msc_cbw_buf[12] = dir_in ? 0x80U : 0x00U;
    msc_cbw_buf[13] = 0;
    msc_cbw_buf[14] = cdb_len;
    memcpy(&msc_cbw_buf[15], cdb, cdb_len);

    if (xhci_bulk_transfer(dev, FALSE, msc_cbw_buf, 31) < 0) {
        usbmsc_bot_reset(dev);
        return -1;
    }

    if (data_len > 0 && data_buf != NULL) {
        if (!dir_in) {
            memcpy(msc_data_buf, data_buf, data_len);
        } else {
            memset(msc_data_buf, 0, data_len);
        }
        data_rc = xhci_bulk_transfer(dev, dir_in, msc_data_buf, data_len);
        if (data_rc == -1) {
            usbmsc_bot_reset(dev);
            return -1;
        }
        if (data_rc == 0 && dir_in) {
            memcpy(data_buf, msc_data_buf, data_len);
        }
    }

    memset(msc_csw_buf, 0, 13);
    csw_rc = xhci_bulk_transfer(dev, TRUE, msc_csw_buf, 13);
    if (csw_rc == -2) {
        /* USB BOT 1.0 Section 5.3.4: on CSW stall, clear Bulk-IN halt and retry CSW once */
        csw_rc = xhci_bulk_transfer(dev, TRUE, msc_csw_buf, 13);
    }
    if (csw_rc < 0) {
        usbmsc_bot_reset(dev);
        return -1;
    }

    if (msc_csw_buf[0] != 0x55 || msc_csw_buf[1] != 0x53 ||
        msc_csw_buf[2] != 0x42 || msc_csw_buf[3] != 0x53) {
        usbmsc_bot_reset(dev);
        return -1;
    }
    {
        uint32_t csw_tag = (uint32_t)msc_csw_buf[4] |
                           ((uint32_t)msc_csw_buf[5] << 8) |
                           ((uint32_t)msc_csw_buf[6] << 16) |
                           ((uint32_t)msc_csw_buf[7] << 24);
        if (csw_tag != tag) {
            usbmsc_bot_reset(dev);
            return -1;
        }
    }
    if (msc_csw_buf[12] == 2U) {
        usbmsc_bot_reset(dev);
        return -1;
    }
    if (data_rc < 0 || msc_csw_buf[12] != 0) {
        /* Valid CSW with Check Condition (status 1) or stalled data: device is responsive */
        return -2;
    }
    return 0;
}

static void usbmsc_request_sense(struct xhci_usb_dev *dev)
{
    uint8_t cdb[16];
    uint8_t sense[18];

    memset(cdb, 0, sizeof(cdb));
    cdb[0] = 0x03;
    cdb[4] = 18;
    (void)usbmsc_bot_cmd(dev, cdb, 6, TRUE, sense, 18);
}

/*
 * Advance one step of USB MSC initialization for slot disk_idx.
 * Returns:
 *   1 = stage succeeded and advanced to next stage (caller may continue immediately)
 *   2 = initialization complete (device registered)
 *   0 = retry needed later (or aborted after exhausting retries)
 */
static int usbmsc_step_init(int disk_idx)
{
    struct usbmsc_init_state *st = &msc_pending[disk_idx];
    struct xhci_usb_dev *dev = st->dev;
    uint8_t cdb[16];
    int rc;

    if (st->stage == MSC_INIT_NONE || dev == NULL || dev->slot_id == 0U) {
        memset(st, 0, sizeof(*st));
        return 0;
    }

    if (st->stage == MSC_INIT_INQUIRY) {
        uint8_t inq[36];
        memset(cdb, 0, sizeof(cdb));
        cdb[0] = 0x12;
        cdb[4] = 36;
        rc = usbmsc_bot_cmd(dev, cdb, 6, TRUE, inq, 36);
        if (rc == 0) {
            memcpy(st->info.vendor, &inq[8], 8);
            st->info.vendor[8] = '\0';
            memcpy(st->info.product, &inq[16], 16);
            st->info.product[16] = '\0';
            st->xport_errs = 0U;
            st->retries    = 0U;
            st->stage      = MSC_INIT_TUR;
            return 1;
        }
        st->retries++;
        if (rc == -2) {
            st->xport_errs = 0U;
            usbmsc_request_sense(dev);
        } else {
            st->xport_errs++;
        }
        if (st->xport_errs >= 8U) {
            kprintf("[XHCI-MSC] slot=%u unresponsive during INQUIRY, giving up\n",
                    (uint32_t)dev->slot_id);
            memset(st, 0, sizeof(*st));
            return 0;
        }
        if (st->retries >= 5U) {
            st->retries = 0U;
            st->stage   = MSC_INIT_TUR;
        }
        st->next_tick = pit_get_ticks() + ((rc == -1) ? 250U : 50U);
        return 0;
    }

    if (st->stage == MSC_INIT_TUR) {
        memset(cdb, 0, sizeof(cdb));
        cdb[0] = 0x00;
        rc = usbmsc_bot_cmd(dev, cdb, 6, FALSE, NULL, 0);
        if (rc == 0) {
            st->xport_errs = 0U;
            st->retries    = 0U;
            st->stage      = MSC_INIT_READ_CAP;
            return 1;
        }
        st->retries++;
        if (rc == -2) {
            st->xport_errs = 0U;
            usbmsc_request_sense(dev);
        } else {
            st->xport_errs++;
        }
        if (st->xport_errs >= 8U) {
            kprintf("[XHCI-MSC] slot=%u unresponsive during TEST UNIT READY, giving up\n",
                    (uint32_t)dev->slot_id);
            memset(st, 0, sizeof(*st));
            return 0;
        }
        if (st->retries >= 30U) {
            st->retries = 0U;
            st->stage   = MSC_INIT_READ_CAP;
        }
        st->next_tick = pit_get_ticks() + ((rc == -1) ? 250U : 100U);
        return 0;
    }

    if (st->stage == MSC_INIT_READ_CAP) {
        uint8_t cap[8];
        memset(cdb, 0, sizeof(cdb));
        cdb[0] = 0x25;
        rc = usbmsc_bot_cmd(dev, cdb, 10, TRUE, cap, 8);
        if (rc == 0) {
            uint32_t last_lba = ((uint32_t)cap[0] << 24) |
                                ((uint32_t)cap[1] << 16) |
                                ((uint32_t)cap[2] << 8)  |
                                (uint32_t)cap[3];
            uint32_t blk_sz   = ((uint32_t)cap[4] << 24) |
                                ((uint32_t)cap[5] << 16) |
                                ((uint32_t)cap[6] << 8)  |
                                (uint32_t)cap[7];
            st->info.present     = TRUE;
            st->info.slot_id     = dev->slot_id;
            st->info.block_count = last_lba + 1U;
            st->info.block_size  = (blk_sz > 0) ? blk_sz : 512U;

            msc_devs[disk_idx]  = dev;
            msc_infos[disk_idx] = st->info;
            num_msc_devs++;

            kprintf("[XHCI-MSC] USB Mass Storage slot=%u (/dev/sd%c) vendor=\"%s\" product=\"%s\" blocks=%u (%u B/blk)\n",
                    (uint32_t)dev->slot_id, (char)('a' + disk_idx),
                    st->info.vendor, st->info.product,
                    st->info.block_count, st->info.block_size);
            memset(st, 0, sizeof(*st));
            return 2;
        }
        st->retries++;
        if (rc == -2) {
            st->xport_errs = 0U;
            usbmsc_request_sense(dev);
        } else {
            st->xport_errs++;
        }
        if (st->xport_errs >= 8U || st->retries >= 6U) {
            kprintf("[XHCI-MSC] slot=%u READ CAPACITY failed, giving up\n",
                    (uint32_t)dev->slot_id);
            memset(st, 0, sizeof(*st));
            return 0;
        }
        st->next_tick = pit_get_ticks() + ((rc == -1) ? 250U : 100U);
        return 0;
    }

    memset(st, 0, sizeof(*st));
    return 0;
}

void usbmsc_poll_init(void)
{
    int i;
    uint32_t now = pit_get_ticks();

    for (i = 0; i < XHCI_MAX_MSC_DEVS; i++) {
        if (msc_pending[i].stage == MSC_INIT_NONE) {
            continue;
        }
        if ((int32_t)(now - msc_pending[i].next_tick) < 0) {
            continue;
        }
        while (usbmsc_step_init(i) == 1) {
            /* Advance immediately while stages succeed cleanly */
        }
        break; /* At most one pending disk per poll so input stays responsive */
    }
}

void usbmsc_init_device(struct xhci_usb_dev *dev)
{
    uint8_t max_lun = 0;
    int disk_idx = -1;
    int i;

    kprintf("[XHCI] USB Mass Storage initialized (slot %u, root_port %u, route 0x%x, IN=%u OUT=%u)\n",
            (uint32_t)dev->slot_id, (uint32_t)dev->root_port, dev->route_string,
            (uint32_t)dev->bulk_in_dci, (uint32_t)dev->bulk_out_dci);

    for (i = 0; i < XHCI_MAX_MSC_DEVS; i++) {
        if (!msc_infos[i].present && msc_pending[i].stage == MSC_INIT_NONE) {
            disk_idx = i;
            break;
        }
    }
    if (disk_idx < 0) {
        return;
    }
    if (msc_cbw_buf == NULL) {
        msc_cbw_buf  = (uint8_t *)xhci_dma_alloc(64, 64);
        msc_csw_buf  = (uint8_t *)xhci_dma_alloc(64, 64);
        msc_data_buf = (uint8_t *)xhci_dma_alloc(4096, 64);
    }
    if (msc_cbw_buf == NULL || msc_csw_buf == NULL || msc_data_buf == NULL) {
        return;
    }

    pit_mdelay(10U);
    /* Query GET_MAX_LUN (optional class request 0xFE; some drives expect it after SET_CONFIGURATION) */
    (void)xhci_control_transfer(dev, 0xA1U, 0xFEU, 0, dev->iface_num, 1U, &max_lun);

    memset(&msc_pending[disk_idx], 0, sizeof(msc_pending[disk_idx]));
    msc_pending[disk_idx].dev   = dev;
    msc_pending[disk_idx].stage = MSC_INIT_INQUIRY;

    if (xhci_in_boot_init()) {
        /* Boot-time init: complete synchronously so /dev/sda and /mnt are ready before init */
        while (msc_pending[disk_idx].stage != MSC_INIT_NONE) {
            int step_rc = usbmsc_step_init(disk_idx);
            if (step_rc == 0 && msc_pending[disk_idx].stage != MSC_INIT_NONE) {
                pit_mdelay(20U);
            }
        }
    } else {
        /* Runtime hotplug: fast-path immediate completion, defer retries to usbmsc_poll_init() */
        while (usbmsc_step_init(disk_idx) == 1) {
        }
    }
}

void usbmsc_remove_device(struct xhci_usb_dev *dev)
{
    int i;

    for (i = 0; i < XHCI_MAX_MSC_DEVS; i++) {
        if (msc_pending[i].dev == dev) {
            memset(&msc_pending[i], 0, sizeof(msc_pending[i]));
        }
        if (msc_devs[i] == dev && msc_infos[i].present) {
            kprintf("[XHCI-MSC] USB Mass Storage disconnected slot=%u (/dev/sd%c)\n",
                    (uint32_t)dev->slot_id, (char)('a' + i));
            msc_devs[i] = NULL;
            memset(&msc_infos[i], 0, sizeof(msc_infos[i]));
            if (num_msc_devs > 0) {
                num_msc_devs--;
            }
            break;
        }
    }
}

int32_t xhci_msc_read_sector_idx(int disk_idx, uint32_t lba, uint8_t *buf512)
{
    uint8_t cdb[16];
    struct xhci_usb_dev *dev;
    int retry;

    if (disk_idx < 0 || disk_idx >= XHCI_MAX_MSC_DEVS || !msc_infos[disk_idx].present || buf512 == NULL) {
        return -1;
    }
    if (lba >= msc_infos[disk_idx].block_count) {
        return 0;
    }
    dev = msc_devs[disk_idx];
    if (dev == NULL) {
        return -1;
    }

    for (retry = 0; retry < 3; retry++) {
        int rc;
        memset(cdb, 0, sizeof(cdb));
        cdb[0] = 0x28;
        cdb[2] = (uint8_t)((lba >> 24) & 0xFFU);
        cdb[3] = (uint8_t)((lba >> 16) & 0xFFU);
        cdb[4] = (uint8_t)((lba >> 8) & 0xFFU);
        cdb[5] = (uint8_t)(lba & 0xFFU);
        cdb[7] = 0x00;
        cdb[8] = 0x01;

        rc = usbmsc_bot_cmd(dev, cdb, 10, TRUE, buf512, 512);
        if (rc == 0) {
            return 512;
        }
        if (rc == -2) {
            usbmsc_request_sense(dev);
        }
        pit_mdelay(5U);
    }
    return -1;
}

int32_t xhci_msc_write_sector_idx(int disk_idx, uint32_t lba, const uint8_t *buf512)
{
    uint8_t cdb[16];
    uint8_t tmp[512];
    struct xhci_usb_dev *dev;
    int retry;

    if (disk_idx < 0 || disk_idx >= XHCI_MAX_MSC_DEVS || !msc_infos[disk_idx].present || buf512 == NULL) {
        return -1;
    }
    if (lba >= msc_infos[disk_idx].block_count) {
        return 0;
    }
    dev = msc_devs[disk_idx];
    if (dev == NULL) {
        return -1;
    }
    memcpy(tmp, buf512, 512);

    for (retry = 0; retry < 3; retry++) {
        int rc;
        memset(cdb, 0, sizeof(cdb));
        cdb[0] = 0x2A;
        cdb[2] = (uint8_t)((lba >> 24) & 0xFFU);
        cdb[3] = (uint8_t)((lba >> 16) & 0xFFU);
        cdb[4] = (uint8_t)((lba >> 8) & 0xFFU);
        cdb[5] = (uint8_t)(lba & 0xFFU);
        cdb[7] = 0x00;
        cdb[8] = 0x01;

        rc = usbmsc_bot_cmd(dev, cdb, 10, FALSE, tmp, 512);
        if (rc == 0) {
            return 512;
        }
        if (rc == -2) {
            usbmsc_request_sense(dev);
        }
        pit_mdelay(5U);
    }
    return -1;
}

int32_t xhci_msc_read_bytes_idx(int disk_idx, uint32_t offset, uint32_t size, uint8_t *buf)
{
    uint8_t sector_buf[512];
    uint32_t total_disk_bytes;
    uint32_t bytes_read = 0;

    if (disk_idx < 0 || disk_idx >= XHCI_MAX_MSC_DEVS || !msc_infos[disk_idx].present) {
        return -1;
    }
    total_disk_bytes = (msc_infos[disk_idx].block_count >= 0x00800000U)
                           ? 0xFFFFFFFFU
                           : (msc_infos[disk_idx].block_count * 512U);
    if (offset >= total_disk_bytes) {
        return 0;
    }
    if (offset + size > total_disk_bytes) {
        size = total_disk_bytes - offset;
    }

    while (bytes_read < size) {
        uint32_t cur_off  = offset + bytes_read;
        uint32_t lba      = cur_off / 512U;
        uint32_t sec_off  = cur_off % 512U;
        uint32_t chunk    = 512U - sec_off;

        if (chunk > size - bytes_read) {
            chunk = size - bytes_read;
        }
        if (xhci_msc_read_sector_idx(disk_idx, lba, sector_buf) != 512) {
            break;
        }
        memcpy(&buf[bytes_read], &sector_buf[sec_off], chunk);
        bytes_read += chunk;
    }
    return (int32_t)bytes_read;
}

int32_t xhci_msc_write_bytes_idx(int disk_idx, uint32_t offset, uint32_t size, const uint8_t *buf)
{
    uint8_t sector_buf[512];
    uint32_t total_disk_bytes;
    uint32_t bytes_written = 0;

    if (disk_idx < 0 || disk_idx >= XHCI_MAX_MSC_DEVS || !msc_infos[disk_idx].present) {
        return -1;
    }
    total_disk_bytes = (msc_infos[disk_idx].block_count >= 0x00800000U)
                           ? 0xFFFFFFFFU
                           : (msc_infos[disk_idx].block_count * 512U);
    if (offset >= total_disk_bytes) {
        return 0;
    }
    if (offset + size > total_disk_bytes) {
        size = total_disk_bytes - offset;
    }

    while (bytes_written < size) {
        uint32_t cur_off  = offset + bytes_written;
        uint32_t lba      = cur_off / 512U;
        uint32_t sec_off  = cur_off % 512U;
        uint32_t chunk    = 512U - sec_off;

        if (chunk > size - bytes_written) {
            chunk = size - bytes_written;
        }
        if (sec_off != 0 || chunk < 512U) {
            if (xhci_msc_read_sector_idx(disk_idx, lba, sector_buf) != 512) {
                break;
            }
        }
        memcpy(&sector_buf[sec_off], &buf[bytes_written], chunk);
        if (xhci_msc_write_sector_idx(disk_idx, lba, sector_buf) != 512) {
            break;
        }
        bytes_written += chunk;
    }
    return (int32_t)bytes_written;
}

int32_t xhci_msc_read_sector(uint32_t lba, uint8_t *buf512)
{
    return xhci_msc_read_sector_idx(0, lba, buf512);
}

int32_t xhci_msc_write_sector(uint32_t lba, const uint8_t *buf512)
{
    return xhci_msc_write_sector_idx(0, lba, buf512);
}

int32_t xhci_msc_read_bytes(uint32_t offset, uint32_t size, uint8_t *buf)
{
    return xhci_msc_read_bytes_idx(0, offset, size, buf);
}

int32_t xhci_msc_write_bytes(uint32_t offset, uint32_t size, const uint8_t *buf)
{
    return xhci_msc_write_bytes_idx(0, offset, size, buf);
}

bool_t xhci_has_usb_storage(void)
{
    return (num_msc_devs > 0) ? TRUE : FALSE;
}

int xhci_get_msc_count(void)
{
    return num_msc_devs;
}

int xhci_get_msc_info_idx(int disk_idx, struct xhci_msc_info *out)
{
    if (disk_idx < 0 || disk_idx >= XHCI_MAX_MSC_DEVS || !msc_infos[disk_idx].present) {
        if (out != NULL) {
            memset(out, 0, sizeof(*out));
        }
        return -1;
    }
    if (out != NULL) {
        *out = msc_infos[disk_idx];
    }
    return 0;
}

void xhci_get_msc_info(struct xhci_msc_info *out)
{
    (void)xhci_get_msc_info_idx(0, out);
}
