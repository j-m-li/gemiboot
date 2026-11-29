/* SPDX-License-Identifier: CC0-1.0 */
/*
 * Public Domain (CC0 1.0 Universal)
 * Oksinix x86 32-bit kernel - Serial console (COM1) and kprintf
 */

#include <stdarg.h>
#include "serial.h"
#include "io.h"

static int serial_present = 0;

void serial_init(void)
{
    uint8_t lsr;

    outb(COM1_PORT + 1, 0x00); /* Disable all interrupts */
    outb(COM1_PORT + 3, 0x80); /* Enable DLAB (set baud rate divisor) */
    outb(COM1_PORT + 0, 0x01); /* Divisor 1 (115200 baud) lo byte */
    outb(COM1_PORT + 1, 0x00); /* Divisor hi byte */
    outb(COM1_PORT + 3, 0x03); /* 8 bits, no parity, one stop bit */
    outb(COM1_PORT + 2, 0xC7); /* Enable FIFO, clear them, 14-byte threshold */

    /* Probe 16550 UART via loopback mode (absent ports float 0xFF or 0x00) */
    outb(COM1_PORT + 4, 0x1E); /* Loopback + RTS/DTR/OUT1/OUT2 */
    outb(COM1_PORT + 0, 0xAE); /* Send test byte 0xAE */
    if (inb(COM1_PORT + 0) != 0xAEU) {
        serial_present = 0;
        return;
    }

    /* Normal operation mode: IRQs enabled, RTS/DSR set */
    outb(COM1_PORT + 4, 0x0B);

    /* Reject floating bus and drain any stale RX bytes */
    lsr = inb(COM1_PORT + 5);
    if (lsr == 0xFFU) {
        serial_present = 0;
        return;
    }
    while ((lsr & 0x01U) != 0U && lsr != 0xFFU) {
        (void)inb(COM1_PORT);
        lsr = inb(COM1_PORT + 5);
    }
    serial_present = 1;
}

void serial_putc(char c)
{
    int timeout = 100000;
    if (!serial_present) {
        return;
    }
    if (c == '\n') {
        serial_putc('\r');
    }
    while ((inb(COM1_PORT + 5) & 0x20) == 0 && timeout > 0) {
        timeout--;
    }
    outb(COM1_PORT, (uint8_t)c);
}

void serial_puts(const char *s)
{
    while (*s != '\0') {
        serial_putc(*s++);
    }
}

int serial_received(void)
{
    uint8_t lsr;
    if (!serial_present) {
        return 0;
    }
    lsr = inb(COM1_PORT + 5);
    if (lsr == 0xFFU || (lsr & 0x01U) == 0U) {
        return 0;
    }
    /* Discard framing/parity/break/overrun noise on unconnected COM1 lines */
    if ((lsr & 0x1EU) != 0U) {
        (void)inb(COM1_PORT);
        return 0;
    }
    return 1;
}

char serial_getc(void)
{
    if (!serial_present) {
        return '\0';
    }
    while (!serial_received()) {
        /* wait */
    }
    return (char)inb(COM1_PORT);
}

static void print_uint(uint32_t val, uint32_t base, int width, char pad_char, int upper)
{
    char buf[32];
    const char *digits = upper ? "0123456789ABCDEF" : "0123456789abcdef";
    int i = 0;

    if (val == 0) {
        buf[i++] = '0';
    } else {
        while (val > 0) {
            buf[i++] = digits[val % base];
            val /= base;
        }
    }
    while (i < width) {
        buf[i++] = pad_char;
    }
    while (i > 0) {
        serial_putc(buf[--i]);
    }
}

static void print_int(int32_t val)
{
    uint32_t uval;
    if (val < 0) {
        serial_putc('-');
        uval = (uint32_t)(-(val + 1)) + 1U;
    } else {
        uval = (uint32_t)val;
    }
    print_uint(uval, 10, 0, ' ', 0);
}

void kprintf(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);

    while (*fmt != '\0') {
        if (*fmt != '%') {
            serial_putc(*fmt++);
            continue;
        }
        fmt++; /* skip '%' */

        {
            char pad_char = ' ';
            int width = 0;

            if (*fmt == '0') {
                pad_char = '0';
                fmt++;
            }
            while (*fmt >= '0' && *fmt <= '9') {
                width = width * 10 + (*fmt - '0');
                fmt++;
            }

            switch (*fmt) {
            case 'c':
                serial_putc((char)va_arg(ap, int));
                break;
            case 's': {
                const char *s = va_arg(ap, const char *);
                if (s == NULL) {
                    s = "(null)";
                }
                serial_puts(s);
                break;
            }
            case 'd':
            case 'i':
                print_int(va_arg(ap, int32_t));
                break;
            case 'u':
                print_uint(va_arg(ap, uint32_t), 10, width, pad_char, 0);
                break;
            case 'x':
                print_uint(va_arg(ap, uint32_t), 16, width, pad_char, 0);
                break;
            case 'X':
                print_uint(va_arg(ap, uint32_t), 16, width, pad_char, 1);
                break;
            case '%':
                serial_putc('%');
                break;
            default:
                serial_putc('%');
                if (*fmt != '\0') {
                    serial_putc(*fmt);
                }
                break;
            }
        }
        if (*fmt != '\0') {
            fmt++;
        }
    }

    va_end(ap);
}
