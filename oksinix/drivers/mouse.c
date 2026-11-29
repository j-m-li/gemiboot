/* SPDX-License-Identifier: CC0-1.0 */
/*
 * Public Domain (CC0 1.0 Universal)
 * Oksinix x86 32-bit kernel - PS/2 Mouse & Active Multiplexing (AUX0..AUX3) Touchpad Driver
 */

#include "ps2.h"
#include "idt.h"
#include "pic.h"
#include "io.h"
#include "serial.h"

#define MOUSE_MAX_PORTS 4U

static struct mouse_state current_mouse;
static int32_t            screen_w = 0;
static int32_t            screen_h = 0;
static uint8_t            pkt_buf[MOUSE_MAX_PORTS][4];
static uint8_t            pkt_cycle[MOUSE_MAX_PORTS];
static uint8_t            pkt_len[MOUSE_MAX_PORTS] = { 3U, 3U, 3U, 3U };
static bool_t             mux_active = FALSE;
static uint8_t            mux_version = 0U;
static uint8_t            ps2_port_mask = 0U;

static void mouse_flush_buffer(void)
{
    int max_reads = 64;
    while (max_reads-- > 0) {
        uint8_t st = inb(PS2_STATUS_PORT);
        if (st == 0xFFU || (st & 0x01U) == 0U) {
            break;
        }
        (void)inb(PS2_DATA_PORT);
        io_wait();
    }
}

static int mouse_read_aux_byte(uint8_t *out_status, uint8_t *out_data, int timeout_loops)
{
    int t;
    for (t = 0; t < timeout_loops; t++) {
        uint8_t st = inb(PS2_STATUS_PORT);
        if (st == 0xFFU) {
            return -1;
        }
        if ((st & 0x01U) != 0U) {
            uint8_t d = inb(PS2_DATA_PORT);
            if ((st & 0x20U) != 0U) {
                if (out_status != NULL) {
                    *out_status = st;
                }
                if (out_data != NULL) {
                    *out_data = d;
                }
                return 0;
            }
        }
        io_wait();
    }
    return -1;
}

static int mouse_send_cmd_raw(uint8_t ctrl_cmd, uint8_t data,
                              uint8_t *reply_status, uint8_t *reply_data)
{
    if (ps2_wait_write() < 0) {
        return -1;
    }
    outb(PS2_CMD_PORT, ctrl_cmd);
    if (ps2_wait_write() < 0) {
        return -1;
    }
    outb(PS2_DATA_PORT, data);
    return mouse_read_aux_byte(reply_status, reply_data, 50000);
}

static bool_t mouse_probe_mux(uint8_t *out_ver)
{
    uint8_t st = 0U;
    uint8_t d  = 0U;

    mouse_flush_buffer();

    /*
     * Synaptics/Compaq Active Multiplexing v1.1 probe via 8042 AUX loopback (0xD3):
     * Send 0xF0, 0x56, 0xA4, 0xA5. Non-MUX controllers echo 0xA5 unchanged;
     * Active MUX controllers switch to MUX mode and return the version byte (!= 0xA5).
     */
    if (mouse_send_cmd_raw(0xD3U, 0xF0U, &st, &d) < 0 || d != 0xF0U) {
        return FALSE;
    }
    if (mouse_send_cmd_raw(0xD3U, 0x56U, &st, &d) < 0 || d != 0x56U) {
        return FALSE;
    }
    if (mouse_send_cmd_raw(0xD3U, 0xA4U, &st, &d) < 0 || d != 0xA4U) {
        return FALSE;
    }
    if (mouse_send_cmd_raw(0xD3U, 0xA5U, &st, &d) < 0 || d == 0xA5U || d == 0xACU) {
        return FALSE;
    }
    if (out_ver != NULL) {
        *out_ver = d;
    }
    return TRUE;
}

static int mouse_write_port(uint8_t port, uint8_t cmd)
{
    uint8_t ctrl_cmd = mux_active ? (uint8_t)(0x90U + (port & 0x03U)) : 0xD4U;
    int tries;

    for (tries = 0; tries < 2; tries++) {
        uint8_t st = 0U;
        uint8_t d  = 0U;
        if (mouse_send_cmd_raw(ctrl_cmd, cmd, &st, &d) < 0) {
            return -1;
        }
        if (mux_active && (((st >> 6) & 0x03U) != (port & 0x03U))) {
            continue;
        }
        if (d == 0xFAU) {
            return 0;
        }
        if (d == 0xFEU && tries == 0) {
            continue;
        }
        return -1;
    }
    return -1;
}

static int mouse_init_port(uint8_t port)
{
    uint8_t st = 0U;
    uint8_t dev_id = 0U;
    bool_t  alive = FALSE;

    mouse_flush_buffer();

    /* Probe device with Disable Data Reporting (0xF5), fallback to Reset (0xFF) */
    if (mouse_write_port(port, 0xF5U) == 0) {
        alive = TRUE;
    } else if (mouse_write_port(port, 0xFFU) == 0) {
        uint8_t b0 = 0U, b1 = 0U;
        /* PS/2 mouse reset completes with 0xAA (BAT OK) + 0x00 (device ID) */
        if (mouse_read_aux_byte(&st, &b0, 300000) == 0 && b0 == 0xAAU) {
            (void)mouse_read_aux_byte(&st, &b1, 50000);
            alive = TRUE;
        }
    }

    if (!alive) {
        return -1;
    }

    mouse_flush_buffer();

    /* Reset to standard 3-byte PS/2 relative defaults & stream mode */
    if (mouse_write_port(port, 0xF6U) != 0) {
        return -1;
    }
    (void)mouse_write_port(port, 0xEAU);

    /* Query PS/2 device ID to detect 3-byte (0x00) vs 4-byte IntelliMouse (0x03/0x04) */
    if (mouse_write_port(port, 0xF2U) == 0) {
        if (mouse_read_aux_byte(&st, &dev_id, 50000) == 0) {
            pkt_len[port] = (dev_id == 0x03U || dev_id == 0x04U) ? 4U : 3U;
        }
    }

    /* Enable packet streaming */
    if (mouse_write_port(port, 0xF4U) != 0) {
        return -1;
    }

    ps2_port_mask |= (uint8_t)(1U << (port & 0x03U));
    kprintf("[MOUSE] PS/2 %s%u detected (id=0x%02x, pkt=%uB), streaming enabled\n",
            mux_active ? "AUX" : "port", (uint32_t)port,
            (uint32_t)dev_id, (uint32_t)pkt_len[port]);
    return 0;
}

static void mouse_inject_byte_port(uint8_t port, uint8_t data)
{
    uint8_t p = port & 0x03U;
    uint8_t cyc = pkt_cycle[p];

    if (cyc == 0U) {
        /* Bit 3 of byte 0 must always be 1 in standard PS/2 mouse packets */
        if ((data & 0x08U) == 0U) {
            return;
        }
        pkt_buf[p][0] = data;
        pkt_cycle[p] = 1U;
        return;
    }

    pkt_buf[p][cyc] = data;
    cyc++;

    if (cyc < pkt_len[p]) {
        pkt_cycle[p] = cyc;
        return;
    }

    pkt_cycle[p] = 0U;
    {
        uint8_t flags = pkt_buf[p][0];
        int32_t rel_x;
        int32_t rel_y;

        /* Ignore packet if X or Y overflow bits (bits 6, 7) are set */
        if ((flags & 0xC0U) != 0U) {
            return;
        }

        rel_x = (int32_t)pkt_buf[p][1];
        rel_y = (int32_t)pkt_buf[p][2];

        if ((flags & 0x10U) != 0U) {
            rel_x |= -256; /* Sign-extend 9-bit X delta */
        }
        if ((flags & 0x20U) != 0U) {
            rel_y |= -256; /* Sign-extend 9-bit Y delta */
        }

        current_mouse.dx = rel_x;
        current_mouse.dy = -rel_y; /* PS/2 Y is positive upward; screen Y is downward */
        current_mouse.x += current_mouse.dx;
        current_mouse.y += current_mouse.dy;

        if (current_mouse.x < 0) {
            current_mouse.x = 0;
        }
        if (screen_w > 0 && current_mouse.x >= screen_w) {
            current_mouse.x = screen_w - 1;
        }
        if (current_mouse.y < 0) {
            current_mouse.y = 0;
        }
        if (screen_h > 0 && current_mouse.y >= screen_h) {
            current_mouse.y = screen_h - 1;
        }

        current_mouse.buttons = (uint8_t)(flags & 0x07U);
        current_mouse.packets++;

        kprintf("[MOUSE] pkt#%u aux%u pos=(%d,%d) delta=(%d,%d) buttons=0x%x\n",
                current_mouse.packets, (uint32_t)p,
                current_mouse.x, current_mouse.y,
                current_mouse.dx, current_mouse.dy,
                (uint32_t)current_mouse.buttons);
    }
}

void mouse_inject_byte(uint8_t data)
{
    mouse_inject_byte_port(0U, data);
}

void mouse_inject_aux_byte(uint8_t status, uint8_t data)
{
    uint8_t port = mux_active ? (uint8_t)((status >> 6) & 0x03U) : 0U;
    mouse_inject_byte_port(port, data);
}

void mouse_poll(void)
{
    uint32_t flags = cpu_eflags();
    int budget = 16;

    cpu_cli();
    while (budget-- > 0) {
        uint8_t status = inb(PS2_STATUS_PORT);
        uint8_t data;
        if (status == 0xFFU || (status & 0x01U) == 0U) {
            break;
        }
        if ((status & 0x20U) == 0U) {
            /* Leave keyboard byte for IRQ1 / keyboard driver */
            break;
        }
        data = inb(PS2_DATA_PORT);
        mouse_inject_aux_byte(status, data);
    }
    if ((flags & 0x200U) != 0U) {
        cpu_sti();
    }
}

void mouse_inject_usb_report(int32_t dx, int32_t dy, uint8_t buttons)
{
    current_mouse.dx = dx;
    current_mouse.dy = dy;
    current_mouse.x += dx;
    current_mouse.y += dy;

    if (current_mouse.x < 0) {
        current_mouse.x = 0;
    }
    if (screen_w > 0 && current_mouse.x >= screen_w) {
        current_mouse.x = screen_w - 1;
    }
    if (current_mouse.y < 0) {
        current_mouse.y = 0;
    }
    if (screen_h > 0 && current_mouse.y >= screen_h) {
        current_mouse.y = screen_h - 1;
    }

    current_mouse.buttons = (uint8_t)(buttons & 0x07U);
    current_mouse.packets++;

    kprintf("[USB-MOUSE] pkt#%u pos=(%d,%d) delta=(%d,%d) buttons=0x%x\n",
            current_mouse.packets,
            current_mouse.x, current_mouse.y,
            current_mouse.dx, current_mouse.dy,
            (uint32_t)current_mouse.buttons);
}

static void mouse_irq_handler(struct isr_regs *regs)
{
    int budget = 16;
    (void)regs;

    while (budget-- > 0) {
        uint8_t status = inb(PS2_STATUS_PORT);
        uint8_t data;
        if (status == 0xFFU || (status & 0x01U) == 0U) {
            break;
        }
        data = inb(PS2_DATA_PORT);
        if ((status & 0x20U) != 0U) {
            mouse_inject_aux_byte(status, data);
        } else {
            kbd_inject_scancode(data);
        }
    }
}

void mouse_get_state(struct mouse_state *out)
{
    uint32_t flags = cpu_eflags();
    cpu_cli();
    *out = current_mouse;
    if ((flags & 0x200U) != 0) {
        cpu_sti();
    }
}

bool_t mouse_is_ps2_detected(void)
{
    return (ps2_port_mask != 0U) ? TRUE : FALSE;
}

uint8_t mouse_get_ps2_port_mask(void)
{
    return ps2_port_mask;
}

bool_t mouse_is_mux_active(void)
{
    return mux_active;
}

uint8_t mouse_get_mux_version(void)
{
    return mux_version;
}

void mouse_init(int32_t max_width, int32_t max_height)
{
    uint8_t p;

    screen_w = max_width;
    screen_h = max_height;

    current_mouse.x = max_width / 2;
    current_mouse.y = max_height / 2;
    current_mouse.dx = 0;
    current_mouse.dy = 0;
    current_mouse.buttons = 0;
    current_mouse.packets = 0;
    mux_active = FALSE;
    mux_version = 0U;
    ps2_port_mask = 0U;

    for (p = 0U; p < MOUSE_MAX_PORTS; p++) {
        pkt_cycle[p] = 0U;
        pkt_len[p]   = 3U;
    }

    /* Probe Synaptics/Compaq PS/2 Active Multiplexing (AUX0..AUX3 on laptops) */
    if (mouse_probe_mux(&mux_version)) {
        uint8_t cfg;
        mux_active = TRUE;
        /* Ensure AUX ports & IRQ12 remain enabled after switching to MUX mode */
        ps2_write_cmd(0x20U);
        cfg = ps2_read_data();
        cfg |= (uint8_t)((1U << 0) | (1U << 1));
        cfg &= (uint8_t)~((1U << 4) | (1U << 5));
        ps2_write_cmd(0x60U);
        ps2_write_data(cfg);
        ps2_write_cmd(0xA8U);
        mouse_flush_buffer();

        kprintf("[MOUSE] PS/2 Active Multiplexing enabled (ver=0x%02x, probing AUX0..AUX3)\n",
                (uint32_t)mux_version);

        for (p = 0U; p < MOUSE_MAX_PORTS; p++) {
            (void)mouse_init_port(p);
        }

        if (ps2_port_mask == 0U) {
            /* No device answered on MUX AUX0..AUX3: fall back to legacy 0xD4 mode */
            uint8_t st = 0U, d = 0U;
            (void)mouse_send_cmd_raw(0xD3U, 0xF0U, &st, &d);
            (void)mouse_send_cmd_raw(0xD3U, 0x56U, &st, &d);
            (void)mouse_send_cmd_raw(0xD3U, 0xA5U, &st, &d);
            (void)mouse_send_cmd_raw(0xD3U, 0xA4U, &st, &d);
            mux_active = FALSE;
            (void)mouse_init_port(0U);
        }
    } else {
        (void)mouse_init_port(0U);
    }

    mouse_flush_buffer();

    irq_register_handler(12, mouse_irq_handler);
    pic_unmask_irq(2);  /* Slave PIC cascade */
    pic_unmask_irq(12); /* Mouse IRQ 12 */

    kprintf("[MOUSE] PS/2 mouse initialized on IRQ12 (pos=%d,%d, mux=%u, ports=0x%x)\n",
            current_mouse.x, current_mouse.y,
            mux_active ? 1U : 0U, (uint32_t)ps2_port_mask);
}
