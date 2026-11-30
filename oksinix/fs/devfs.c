/* SPDX-License-Identifier: CC0-1.0 */
/*
 * Public Domain (CC0 1.0 Universal)
 * Oksinix x86 32-bit kernel - /dev Device Filesystem (devfs)
 */

#include "vfs.h"
#include "fat32.h"
#include "console.h"
#include "serial.h"
#include "ps2.h"
#include "vga.h"
#include "xhci.h"
#include "hda.h"
#include "ac97.h"
#include "string.h"

/* /dev/null (1, 3) */
static int32_t dev_null_read(struct vfs_node *node, uint32_t offset, uint32_t size, uint8_t *buf)
{
    (void)node;
    (void)offset;
    (void)size;
    (void)buf;
    return 0; /* EOF */
}

static int32_t dev_null_write(struct vfs_node *node, uint32_t offset, uint32_t size, const uint8_t *buf)
{
    (void)node;
    (void)offset;
    (void)buf;
    return (int32_t)size;
}

/* /dev/zero (1, 5) */
static int32_t dev_zero_read(struct vfs_node *node, uint32_t offset, uint32_t size, uint8_t *buf)
{
    (void)node;
    (void)offset;
    memset(buf, 0, size);
    return (int32_t)size;
}

static int32_t dev_zero_write(struct vfs_node *node, uint32_t offset, uint32_t size, const uint8_t *buf)
{
    (void)node;
    (void)offset;
    (void)buf;
    return (int32_t)size;
}

/* /dev/console (5, 1) and /dev/tty0 (4, 0) */
static int32_t dev_console_read(struct vfs_node *node, uint32_t offset, uint32_t size, uint8_t *buf)
{
    char ch;
    (void)node;
    (void)offset;
    if (size == 0) {
        return 0;
    }
    if (console_poll_char(&ch)) {
        buf[0] = (uint8_t)ch;
        return 1;
    }
    return 0;
}

static int32_t dev_console_write(struct vfs_node *node, uint32_t offset, uint32_t size, const uint8_t *buf)
{
    (void)node;
    (void)offset;
    console_write((const char *)buf, size);
    return (int32_t)size;
}

/* /dev/ttyS0 (4, 64) - COM1 serial port */
static int32_t dev_ttys0_read(struct vfs_node *node, uint32_t offset, uint32_t size, uint8_t *buf)
{
    (void)node;
    (void)offset;
    if (size == 0 || !serial_received()) {
        return 0;
    }
    buf[0] = (uint8_t)serial_getc();
    return 1;
}

static int32_t dev_ttys0_write(struct vfs_node *node, uint32_t offset, uint32_t size, const uint8_t *buf)
{
    uint32_t i;
    (void)node;
    (void)offset;
    for (i = 0; i < size; i++) {
        serial_putc((char)buf[i]);
    }
    return (int32_t)size;
}

/* /dev/kbd (13, 64) - PS/2 & USB Keyboard raw event / scancode reader */
static int32_t dev_kbd_read(struct vfs_node *node, uint32_t offset, uint32_t size, uint8_t *buf)
{
    struct key_event ev;
    (void)node;
    (void)offset;
    xhci_poll();
    if (size < sizeof(struct key_event)) {
        if (size >= 1 && kbd_pop_event(&ev)) {
            buf[0] = ev.scancode;
            return 1;
        }
        return 0;
    }
    if (kbd_pop_event(&ev)) {
        memcpy(buf, &ev, sizeof(struct key_event));
        return (int32_t)sizeof(struct key_event);
    }
    return 0;
}

/* /dev/mouse (13, 63) - PS/2 & USB Mouse state reader */
static int32_t dev_mouse_read(struct vfs_node *node, uint32_t offset, uint32_t size, uint8_t *buf)
{
    struct mouse_state ms;
    (void)node;
    (void)offset;
    xhci_poll();
    mouse_poll();
    mouse_get_state(&ms);
    if (size >= sizeof(struct mouse_state)) {
        memcpy(buf, &ms, sizeof(struct mouse_state));
        return (int32_t)sizeof(struct mouse_state);
    }
    if (size >= 3) {
        buf[0] = ms.buttons;
        buf[1] = (uint8_t)(ms.x & 0xFF);
        buf[2] = (uint8_t)(ms.y & 0xFF);
        return 3;
    }
    return 0;
}

/* /dev/fb0 (29, 0) - Dynamic resolution 1-byte-index (16-color palette) framebuffer device */
static int32_t dev_fb0_read(struct vfs_node *node, uint32_t offset, uint32_t size, uint8_t *buf)
{
    const uint8_t *fb = vga_get_backbuffer_raw();
    uint32_t fb_size = vga_get_fb_size();
    uint32_t avail;
    (void)node;

    if (fb == NULL || offset >= fb_size) {
        return 0;
    }
    avail = fb_size - offset;
    if (size > avail) {
        size = avail;
    }
    memcpy(buf, &fb[offset], size);
    return (int32_t)size;
}

static int32_t dev_fb0_write(struct vfs_node *node, uint32_t offset, uint32_t size, const uint8_t *buf)
{
    uint8_t *fb = vga_get_backbuffer_raw();
    uint32_t fb_size = vga_get_fb_size();
    uint32_t avail;
    (void)node;

    if (fb == NULL || offset >= fb_size) {
        return 0;
    }
    avail = fb_size - offset;
    if (size > avail) {
        size = avail;
    }
    memcpy(&fb[offset], buf, size);
    vga_mark_dirty_range(offset, size);
    vga_present();
    return (int32_t)size;
}

/* /dev/sd[a-d] (8, 0/16/32/48) - xHCI USB Mass Storage block devices */
static int32_t dev_sd_read(struct vfs_node *node, uint32_t offset, uint32_t size, uint8_t *buf)
{
    int disk_idx = (node != NULL) ? (int)(node->rdev_minor / 16U) : 0;
    return xhci_msc_read_bytes_idx(disk_idx, offset, size, buf);
}

static int32_t dev_sd_write(struct vfs_node *node, uint32_t offset, uint32_t size, const uint8_t *buf)
{
    int disk_idx = (node != NULL) ? (int)(node->rdev_minor / 16U) : 0;
    return xhci_msc_write_bytes_idx(disk_idx, offset, size, buf);
}

static int devfs_register_usb_disks(void)
{
    int i;
    int changed = 0;

    for (i = 0; i < XHCI_MAX_MSC_DEVS; i++) {
        struct xhci_msc_info msc;
        struct vfs_node *existing;
        char dev_path[16];
        uint16_t minor = (uint16_t)(i * 16);

        memcpy(dev_path, "/dev/sda", 9);
        dev_path[7] = (char)('a' + i);
        existing = vfs_lookup(dev_path);

        if (xhci_get_msc_info_idx(i, &msc) == 0 && msc.present) {
            if (existing == NULL) {
                (void)vfs_register_blockdev(dev_path, 8, minor,
                                            msc.block_count * msc.block_size,
                                            dev_sd_read, dev_sd_write);
                kprintf("[DEVFS] Registered block device %s (8,%u) size=%u bytes\n",
                        dev_path, (uint32_t)minor, msc.block_count * msc.block_size);
                changed = 1;
            } else {
                existing->size = msc.block_count * msc.block_size;
            }
        } else if (existing != NULL) {
            (void)vfs_unlink(dev_path);
            kprintf("[DEVFS] Unregistered block device %s\n", dev_path);
            changed = 1;
        }
    }
    return changed;
}

/* /dev/dsp (14, 3) - Intel HDA audio output (8-bit unsigned 8000 Hz mono PCM) */
static int32_t dev_dsp_read(struct vfs_node *node, uint32_t offset, uint32_t size, uint8_t *buf)
{
    (void)node;
    (void)offset;
    (void)size;
    (void)buf;
    return 0;
}

static int32_t dev_dsp_write(struct vfs_node *node, uint32_t offset, uint32_t size, const uint8_t *buf)
{
    (void)node;
    (void)offset;
    if (hda_is_ready()) {
        if (size == 0U) {
            hda_drain();
            return 0;
        }
        return hda_write_pcm_u8_8k(buf, size, 1U);
    }
    if (ac97_is_ready()) {
        if (size == 0U) {
            ac97_drain();
            return 0;
        }
        return ac97_write_pcm_u8_8k(buf, size, 1U);
    }
    return -1;
}

/* /dev/eth0 (10, 200) - xHCI USB Ethernet (RNDIS / CDC-ECM) raw frame interface */
static int32_t dev_eth0_read(struct vfs_node *node, uint32_t offset, uint32_t size, uint8_t *buf)
{
    (void)node;
    (void)offset;
    return xhci_net_recv(buf, size);
}

static int32_t dev_eth0_write(struct vfs_node *node, uint32_t offset, uint32_t size, const uint8_t *buf)
{
    (void)node;
    (void)offset;
    return xhci_net_send(buf, size);
}

static void devfs_sync_usb_net(void)
{
    struct vfs_node *existing = vfs_lookup("/dev/eth0");
    if (xhci_has_usb_net()) {
        if (existing == NULL) {
            (void)vfs_register_chardev("/dev/eth0", 10, 200, dev_eth0_read, dev_eth0_write);
            kprintf("[DEVFS] Registered network device /dev/eth0 (10,200)\n");
        }
    } else if (existing != NULL) {
        (void)vfs_unlink("/dev/eth0");
        kprintf("[DEVFS] Unregistered network device /dev/eth0\n");
    }
}

void devfs_sync_usb_storage(void)
{
    (void)devfs_register_usb_disks();
    devfs_sync_usb_net();
    fat32_sync_mounts();
}

void devfs_init(void)
{
    struct vfs_node *fb_node;
    int msc_count;

    (void)vfs_register_chardev("/dev/null",    1,  3,  dev_null_read,    dev_null_write);
    (void)vfs_register_chardev("/dev/zero",    1,  5,  dev_zero_read,    dev_zero_write);
    (void)vfs_register_chardev("/dev/console", 5,  1,  dev_console_read, dev_console_write);
    (void)vfs_register_chardev("/dev/tty0",    4,  0,  dev_console_read, dev_console_write);
    (void)vfs_register_chardev("/dev/ttyS0",   4,  64, dev_ttys0_read,   dev_ttys0_write);
    (void)vfs_register_chardev("/dev/kbd",     13, 64, dev_kbd_read,     NULL);
    (void)vfs_register_chardev("/dev/mouse",   13, 63, dev_mouse_read,   NULL);
    (void)vfs_register_chardev("/dev/fb0",     29, 0,  dev_fb0_read,     dev_fb0_write);
    if (hda_is_ready() || ac97_is_ready()) {
        (void)vfs_register_chardev("/dev/dsp", 14, 3,  dev_dsp_read,     dev_dsp_write);
    }

    fb_node = vfs_lookup("/dev/fb0");
    if (fb_node != NULL) {
        fb_node->size = vga_get_fb_size();
    }

    (void)devfs_register_usb_disks();
    devfs_sync_usb_net();
    msc_count = xhci_get_msc_count();

    kprintf("[DEVFS] Mounted /dev (null, zero, console, tty0, ttyS0, kbd, mouse, fb0%s)\n",
            (msc_count > 0) ? ", sd*" : "");
}
