/* SPDX-License-Identifier: CC0-1.0 */
/*
 * Public Domain (CC0 1.0 Universal)
 * Oksinix x86 32-bit kernel - Bootloader Linear Framebuffer Driver
 */

#include "vga.h"
#include "acpi.h"
#include "syscall.h"
#include "multiboot.h"
#include "string.h"
#include "serial.h"

/* Static backbuffer pool for compact framebuffers (larger modes allocate usable RAM) */
#define FB_STATIC_POOL_SIZE (640U * 480U)
static uint8_t fb_static_pool[FB_STATIC_POOL_SIZE];

/* Dynamic logical framebuffer dimensions and active backbuffer */
static uint32_t fb_width      = 0U;
static uint32_t fb_height     = 0U;
static uint8_t *fb_backbuffer = NULL;

/* Linear Framebuffer (passed by Multiboot or BIOS VBE bootloader) state */
static bool_t            lfb_active  = FALSE;
static volatile uint8_t *lfb_base    = NULL;
static uint32_t          lfb_phys    = 0;
static uint32_t          lfb_pitch   = 0;
static uint32_t          lfb_width   = 0;
static uint32_t          lfb_height  = 0;
static uint8_t           lfb_bpp     = 0;
static uint8_t           lfb_red_pos = 16;

static int32_t dirty_y_min = 0;
static int32_t dirty_y_max = -1;

/* Public domain 8x8 bitmap font for printable ASCII 32..127 */
static const uint8_t font8x8_basic[96][8] = {
    {0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00}, /* 32 ' ' */
    {0x18,0x3C,0x3C,0x18,0x18,0x00,0x18,0x00}, /* 33 '!' */
    {0x6C,0x6C,0x24,0x00,0x00,0x00,0x00,0x00}, /* 34 '"' */
    {0x6C,0x6C,0xFE,0x6C,0xFE,0x6C,0x6C,0x00}, /* 35 '#' */
    {0x18,0x3E,0x60,0x3C,0x06,0x7C,0x18,0x00}, /* 36 '$' */
    {0x00,0xC6,0xCC,0x18,0x30,0x66,0xC6,0x00}, /* 37 '%' */
    {0x38,0x6C,0x38,0x76,0xDC,0xCC,0x76,0x00}, /* 38 '&' */
    {0x18,0x18,0x30,0x00,0x00,0x00,0x00,0x00}, /* 39 ''' */
    {0x0C,0x18,0x30,0x30,0x30,0x18,0x0C,0x00}, /* 40 '(' */
    {0x30,0x18,0x0C,0x0C,0x0C,0x18,0x30,0x00}, /* 41 ')' */
    {0x00,0x66,0x3C,0xFF,0x3C,0x66,0x00,0x00}, /* 42 '*' */
    {0x00,0x18,0x18,0x7E,0x18,0x18,0x00,0x00}, /* 43 '+' */
    {0x00,0x00,0x00,0x00,0x00,0x18,0x18,0x30}, /* 44 ',' */
    {0x00,0x00,0x00,0x7E,0x00,0x00,0x00,0x00}, /* 45 '-' */
    {0x00,0x00,0x00,0x00,0x00,0x18,0x18,0x00}, /* 46 '.' */
    {0x06,0x0C,0x18,0x30,0x60,0xC0,0x80,0x00}, /* 47 '/' */
    {0x7C,0xC6,0xCE,0xDE,0xF6,0xE6,0x7C,0x00}, /* 48 '0' */
    {0x18,0x38,0x18,0x18,0x18,0x18,0x7E,0x00}, /* 49 '1' */
    {0x7C,0xC6,0x06,0x1C,0x30,0x66,0xFE,0x00}, /* 50 '2' */
    {0x7C,0xC6,0x06,0x3C,0x06,0xC6,0x7C,0x00}, /* 51 '3' */
    {0x1C,0x3C,0x6C,0xCC,0xFE,0x0C,0x1E,0x00}, /* 52 '4' */
    {0xFE,0xC0,0xFC,0x06,0x06,0xC6,0x7C,0x00}, /* 53 '5' */
    {0x38,0x60,0xC0,0xFC,0xC6,0xC6,0x7C,0x00}, /* 54 '6' */
    {0xFE,0xC6,0x0C,0x18,0x30,0x30,0x30,0x00}, /* 55 '7' */
    {0x7C,0xC6,0xC6,0x7C,0xC6,0xC6,0x7C,0x00}, /* 56 '8' */
    {0x7C,0xC6,0xC6,0x7E,0x06,0x0C,0x78,0x00}, /* 57 '9' */
    {0x00,0x18,0x18,0x00,0x00,0x18,0x18,0x00}, /* 58 ':' */
    {0x00,0x18,0x18,0x00,0x00,0x18,0x18,0x30}, /* 59 ';' */
    {0x0C,0x18,0x30,0x60,0x30,0x18,0x0C,0x00}, /* 60 '<' */
    {0x00,0x00,0x7E,0x00,0x00,0x7E,0x00,0x00}, /* 61 '=' */
    {0x60,0x30,0x18,0x0C,0x18,0x30,0x60,0x00}, /* 62 '>' */
    {0x7C,0xC6,0x0C,0x18,0x18,0x00,0x18,0x00}, /* 63 '?' */
    {0x7C,0xC6,0xDE,0xDE,0xDE,0xC0,0x78,0x00}, /* 64 '@' */
    {0x38,0x6C,0xC6,0xFE,0xC6,0xC6,0xC6,0x00}, /* 65 'A' */
    {0xFC,0x66,0x66,0x7C,0x66,0x66,0xFC,0x00}, /* 66 'B' */
    {0x3C,0x66,0xC0,0xC0,0xC0,0x66,0x3C,0x00}, /* 67 'C' */
    {0xF8,0x6C,0x66,0x66,0x66,0x6C,0xF8,0x00}, /* 68 'D' */
    {0xFE,0x62,0x68,0x78,0x68,0x62,0xFE,0x00}, /* 69 'E' */
    {0xFE,0x62,0x68,0x78,0x68,0x60,0xF0,0x00}, /* 70 'F' */
    {0x3C,0x66,0xC0,0xC0,0xCE,0x66,0x3E,0x00}, /* 71 'G' */
    {0xC6,0xC6,0xC6,0xFE,0xC6,0xC6,0xC6,0x00}, /* 72 'H' */
    {0x3C,0x18,0x18,0x18,0x18,0x18,0x3C,0x00}, /* 73 'I' */
    {0x1E,0x0C,0x0C,0x0C,0xCC,0xCC,0x78,0x00}, /* 74 'J' */
    {0xE6,0x66,0x6C,0x78,0x6C,0x66,0xE6,0x00}, /* 75 'K' */
    {0xF0,0x60,0x60,0x60,0x62,0x66,0xFE,0x00}, /* 76 'L' */
    {0xC6,0xEE,0xFE,0xFE,0xD6,0xC6,0xC6,0x00}, /* 77 'M' */
    {0xC6,0xE6,0xF6,0xDE,0xCE,0xC6,0xC6,0x00}, /* 78 'N' */
    {0x7C,0xC6,0xC6,0xC6,0xC6,0xC6,0x7C,0x00}, /* 79 'O' */
    {0xFC,0x66,0x66,0x7C,0x60,0x60,0xF0,0x00}, /* 80 'P' */
    {0x7C,0xC6,0xC6,0xC6,0xD6,0xDE,0x7C,0x06}, /* 81 'Q' */
    {0xFC,0x66,0x66,0x7C,0x6C,0x66,0xE6,0x00}, /* 82 'R' */
    {0x7C,0xC6,0x60,0x38,0x0C,0xC6,0x7C,0x00}, /* 83 'S' */
    {0x7E,0x5A,0x18,0x18,0x18,0x18,0x3C,0x00}, /* 84 'T' */
    {0xC6,0xC6,0xC6,0xC6,0xC6,0xC6,0x7C,0x00}, /* 85 'U' */
    {0xC6,0xC6,0xC6,0xC6,0xC6,0x6C,0x38,0x00}, /* 86 'V' */
    {0xC6,0xC6,0xD6,0xFE,0xFE,0xEE,0xC6,0x00}, /* 87 'W' */
    {0xC6,0xC6,0x6C,0x38,0x6C,0xC6,0xC6,0x00}, /* 88 'X' */
    {0x66,0x66,0x66,0x3C,0x18,0x18,0x3C,0x00}, /* 89 'Y' */
    {0xFE,0xC6,0x8C,0x18,0x32,0x66,0xFE,0x00}, /* 90 'Z' */
    {0x3C,0x30,0x30,0x30,0x30,0x30,0x3C,0x00}, /* 91 '[' */
    {0xC0,0x60,0x30,0x18,0x0C,0x06,0x02,0x00}, /* 92 '\' */
    {0x3C,0x0C,0x0C,0x0C,0x0C,0x0C,0x3C,0x00}, /* 93 ']' */
    {0x10,0x38,0x6C,0xC6,0x00,0x00,0x00,0x00}, /* 94 '^' */
    {0x00,0x00,0x00,0x00,0x00,0x00,0x00,0xFF}, /* 95 '_' */
    {0x30,0x18,0x0C,0x00,0x00,0x00,0x00,0x00}, /* 96 '`' */
    {0x00,0x00,0x78,0x0C,0x7C,0xCC,0x76,0x00}, /* 97 'a' */
    {0xE0,0x60,0x7C,0x66,0x66,0x66,0xDC,0x00}, /* 98 'b' */
    {0x00,0x00,0x7C,0xC6,0xC0,0xC6,0x7C,0x00}, /* 99 'c' */
    {0x1C,0x0C,0x7C,0xCC,0xCC,0xCC,0x76,0x00}, /* 100 'd' */
    {0x00,0x00,0x7C,0xC6,0xFE,0xC0,0x7C,0x00}, /* 101 'e' */
    {0x3C,0x66,0x60,0xF8,0x60,0x60,0xF0,0x00}, /* 102 'f' */
    {0x00,0x00,0x76,0xCC,0xCC,0x7C,0x0C,0xF8}, /* 103 'g' */
    {0xE0,0x60,0x6C,0x76,0x66,0x66,0xE6,0x00}, /* 104 'h' */
    {0x18,0x00,0x38,0x18,0x18,0x18,0x3C,0x00}, /* 105 'i' */
    {0x06,0x00,0x06,0x06,0x06,0x66,0x66,0x3C}, /* 106 'j' */
    {0xE0,0x60,0x66,0x6C,0x78,0x6C,0xE6,0x00}, /* 107 'k' */
    {0x38,0x18,0x18,0x18,0x18,0x18,0x3C,0x00}, /* 108 'l' */
    {0x00,0x00,0xEC,0xFE,0xD6,0xD6,0xD6,0x00}, /* 109 'm' */
    {0x00,0x00,0xDC,0x66,0x66,0x66,0x66,0x00}, /* 110 'n' */
    {0x00,0x00,0x7C,0xC6,0xC6,0xC6,0x7C,0x00}, /* 111 'o' */
    {0x00,0x00,0xDC,0x66,0x66,0x7C,0x60,0xF0}, /* 112 'p' */
    {0x00,0x00,0x76,0xCC,0xCC,0x7C,0x0C,0x1E}, /* 113 'q' */
    {0x00,0x00,0xDC,0x76,0x60,0x60,0xF0,0x00}, /* 114 'r' */
    {0x00,0x00,0x7E,0xC0,0x7C,0x06,0xFC,0x00}, /* 115 's' */
    {0x30,0x30,0xFC,0x30,0x30,0x36,0x1C,0x00}, /* 116 't' */
    {0x00,0x00,0xCC,0xCC,0xCC,0xCC,0x76,0x00}, /* 117 'u' */
    {0x00,0x00,0xC6,0xC6,0xC6,0x6C,0x38,0x00}, /* 118 'v' */
    {0x00,0x00,0xC6,0xD6,0xFE,0xFE,0x6C,0x00}, /* 119 'w' */
    {0x00,0x00,0xC6,0x6C,0x38,0x6C,0xC6,0x00}, /* 120 'x' */
    {0x00,0x00,0xC6,0xC6,0xC6,0x7E,0x06,0xFC}, /* 121 'y' */
    {0x00,0x00,0xFE,0x8C,0x18,0x32,0xFE,0x00}, /* 122 'z' */
    {0x0E,0x18,0x18,0x70,0x18,0x18,0x0E,0x00}, /* 123 '{' */
    {0x18,0x18,0x18,0x00,0x18,0x18,0x18,0x00}, /* 124 '|' */
    {0x70,0x18,0x18,0x0E,0x18,0x18,0x70,0x00}, /* 125 '}' */
    {0x76,0xDC,0x00,0x00,0x00,0x00,0x00,0x00}, /* 126 '~' */
    {0xFE,0xFE,0xFE,0xFE,0xFE,0xFE,0xFE,0x00}  /* 127 DEL */
};

/* 12x12 Mouse cursor bitmap: 0=transparent, 1=border(black), 2=fill */
static const uint8_t cursor_sprite[12][12] = {
    { 1, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 },
    { 1, 2, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0 },
    { 1, 2, 2, 1, 0, 0, 0, 0, 0, 0, 0, 0 },
    { 1, 2, 2, 2, 1, 0, 0, 0, 0, 0, 0, 0 },
    { 1, 2, 2, 2, 2, 1, 0, 0, 0, 0, 0, 0 },
    { 1, 2, 2, 2, 2, 2, 1, 0, 0, 0, 0, 0 },
    { 1, 2, 2, 2, 2, 2, 2, 1, 0, 0, 0, 0 },
    { 1, 2, 2, 2, 2, 1, 1, 1, 0, 0, 0, 0 },
    { 1, 2, 1, 1, 2, 2, 1, 0, 0, 0, 0, 0 },
    { 1, 1, 0, 1, 2, 2, 1, 0, 0, 0, 0, 0 },
    { 0, 0, 0, 0, 1, 2, 2, 1, 0, 0, 0, 0 },
    { 0, 0, 0, 0, 0, 1, 1, 0, 0, 0, 0, 0 }
};

static void mark_dirty(int32_t y0, int32_t y1)
{
    if (y0 < 0) {
        y0 = 0;
    }
    if (y1 >= (int32_t)fb_height) {
        y1 = (int32_t)fb_height - 1;
    }
    if (y0 < dirty_y_min) {
        dirty_y_min = y0;
    }
    if (y1 > dirty_y_max) {
        dirty_y_max = y1;
    }
}

/* 24-bit RGB888 lookup table for Linear Framebuffer modes */
static const uint32_t lfb_palette32[16] = {
    0x00000000UL, /* 0: Black */
    0x000000AAUL, /* 1: Blue */
    0x0000AA00UL, /* 2: Green */
    0x0000AAAAUL, /* 3: Cyan */
    0x00AA0000UL, /* 4: Red */
    0x00AA00AAUL, /* 5: Magenta */
    0x00AA5500UL, /* 6: Brown */
    0x00AAAAAAUL, /* 7: Light Gray */
    0x00555555UL, /* 8: Dark Gray */
    0x005555FFUL, /* 9: Light Blue */
    0x0055FF55UL, /* 10: Light Green */
    0x0055FFFFUL, /* 11: Light Cyan */
    0x00FF5555UL, /* 12: Light Red */
    0x00FF55FFUL, /* 13: Light Magenta */
    0x00FFFF55UL, /* 14: Yellow */
    0x00FFFFFFUL  /* 15: White */
};

static int vga_activate_lfb(uint32_t phys, uint32_t width, uint32_t height,
                            uint32_t pitch, uint8_t bpp, uint8_t red_pos,
                            const char *source)
{
    uint32_t y;
    uint32_t target_w;
    uint32_t target_h;
    uint32_t need;
    uint32_t min_pitch;

    if (phys == 0 ||
        width < 320U || height < 200U ||
        (bpp != 32U && bpp != 24U && bpp != 16U && bpp != 15U && bpp != 8U)) {
        return -1;
    }
    min_pitch = width * ((uint32_t)(bpp + 7U) / 8U);
    if (pitch < min_pitch) {
        pitch = min_pitch;
    }

    lfb_active  = TRUE;
    lfb_phys    = phys;
    lfb_base    = (volatile uint8_t *)(uintptr_t)phys;
    lfb_width   = width;
    lfb_height  = height;
    lfb_pitch   = pitch;
    lfb_bpp     = bpp;
    lfb_red_pos = (red_pos == 0U || red_pos == 16U) ? red_pos : 16U;

    /* Do not cap native LFB dimensions provided by the bootloader. */
    if (height > 0x04000000U / width) {
        lfb_active = FALSE;
        return -1;
    }
    target_w = width;
    target_h = height;
    need = target_w * target_h;

    if (need <= (uint32_t)FB_STATIC_POOL_SIZE) {
        fb_width      = target_w;
        fb_height     = target_h;
        fb_backbuffer = fb_static_pool;
    } else {
        uint32_t linux_base = syscall_get_linux_phys_base();
        uint32_t linux_end  = linux_base + 0x01000000U;
        uint32_t bb_phys    = 0U;

        /* Prefer usable RAM below Linux userland arena [0x00800000 .. linux_base) */
        if (linux_base >= 0x00800000U + need && acpi_is_usable_ram(0x00800000U, need)) {
            bb_phys = 0x00800000U;
        } else {
            /* Otherwise allocate strictly above [linux_base .. linux_base + 16 MiB) */
            uint32_t cand = acpi_find_usable_ram(linux_end, need, 4096U);
            if (cand >= linux_end && acpi_is_usable_ram(cand, need)) {
                bb_phys = cand;
            }
        }

        if (bb_phys != 0U) {
            fb_width      = target_w;
            fb_height     = target_h;
            fb_backbuffer = (uint8_t *)(uintptr_t)bb_phys;
        } else {
            kprintf("[FB] Out of usable RAM for %ux%u backbuffer (%u bytes)\n",
                    target_w, target_h, need);
            lfb_active = FALSE;
            return -1;
        }
    }

    for (y = 0; y < lfb_height; y++) {
        memset((void *)(uintptr_t)(phys + y * lfb_pitch), 0, lfb_pitch);
    }

    kprintf("[FB] Linear Framebuffer active via %s (%ux%ux%u at 0x%08x, pitch=%u, fb=%ux%u, bb=0x%08x)\n",
            source, lfb_width, lfb_height, (uint32_t)lfb_bpp, lfb_phys, lfb_pitch,
            fb_width, fb_height, (uint32_t)(uintptr_t)fb_backbuffer);
    return 0;
}

static int vga_try_vbe_mode_info(uint32_t mode_info_addr, const char *source)
{
    const uint8_t *mi = (const uint8_t *)(uintptr_t)mode_info_addr;
    uint16_t attrs = (uint16_t)((uint16_t)mi[0] | ((uint16_t)mi[1] << 8));
    uint16_t pitch = (uint16_t)((uint16_t)mi[16] | ((uint16_t)mi[17] << 8));
    uint16_t width = (uint16_t)((uint16_t)mi[18] | ((uint16_t)mi[19] << 8));
    uint16_t height = (uint16_t)((uint16_t)mi[20] | ((uint16_t)mi[21] << 8));
    uint8_t  bpp = mi[25];
    uint8_t  red_mask = mi[31];
    uint8_t  red_pos = (red_mask != 0U) ? mi[32] : 16U;
    uint32_t phys = (uint32_t)mi[40] |
                    ((uint32_t)mi[41] << 8) |
                    ((uint32_t)mi[42] << 16) |
                    ((uint32_t)mi[43] << 24);

    if ((attrs & 0x0080U) == 0U) {
        return -1;
    }
    return vga_activate_lfb(phys, width, height, pitch, bpp, red_pos, source);
}

void vga_init(uint32_t mbi_addr)
{
    lfb_active    = FALSE;
    fb_width      = 0U;
    fb_height     = 0U;
    fb_backbuffer = NULL;

    /* 1. Use framebuffer passed by Multiboot v1 bootloader */
    if (mbi_addr != 0) {
        const struct multiboot_info *mbi = (const struct multiboot_info *)(uintptr_t)mbi_addr;
        if ((mbi->flags & MULTIBOOT_INFO_FRAMEBUFFER_INFO) != 0) {
            uint8_t red_pos = (mbi->color_info[1] != 0U) ? mbi->color_info[0] : 16U;
            if (mbi->framebuffer_type != 2U) { /* Ignore EGA text mode (type 2) */
                if (mbi->framebuffer_addr_hi == 0U) {
                    (void)vga_activate_lfb(mbi->framebuffer_addr_lo,
                                           mbi->framebuffer_width,
                                           mbi->framebuffer_height,
                                           mbi->framebuffer_pitch,
                                           mbi->framebuffer_bpp,
                                           red_pos,
                                           "Multiboot Framebuffer");
                }
                if (!lfb_active) {
                    kprintf("[FB] Multiboot framebuffer unsupported (addr=0x%08x%08x %ux%ux%u pitch=%u type=%u)\n",
                            mbi->framebuffer_addr_hi, mbi->framebuffer_addr_lo,
                            mbi->framebuffer_width, mbi->framebuffer_height,
                            (uint32_t)mbi->framebuffer_bpp, mbi->framebuffer_pitch,
                            (uint32_t)mbi->framebuffer_type);
                }
            }
        }
        if (!lfb_active && (mbi->flags & MULTIBOOT_INFO_VBE_INFO) != 0 &&
            mbi->vbe_mode_info != 0) {
            (void)vga_try_vbe_mode_info(mbi->vbe_mode_info, "Multiboot VBE");
        }
    }

    /* 2. Use VESA VBE 2.0 ModeInfoBlock passed by boot/mbr.S at 0x00007E00 */
    if (!lfb_active && mbi_addr == 0 &&
        *(const uint16_t *)0x00007E12UL >= 320U &&
        *(const uint16_t *)0x00007E14UL >= 200U) {
        (void)vga_try_vbe_mode_info(0x00007E00UL, "VESA VBE 2.0 BIOS");
    }

    if (!lfb_active) {
        kprintf("[FB] No bootloader framebuffer provided; running headless\n");
        return;
    }

    vga_clear(COLOR_BLACK);
    vga_present();

    kprintf("[FB] Framebuffer initialized (%ux%ux%u at 0x%08x)\n",
            fb_width, fb_height, (uint32_t)lfb_bpp, lfb_phys);
}

void vga_get_fb_info(struct fb_info *out)
{
    if (out == NULL) {
        return;
    }
    if (lfb_active) {
        out->is_lfb    = TRUE;
        out->phys_addr = lfb_phys;
        out->width     = fb_width;
        out->height    = fb_height;
        out->pitch     = lfb_pitch;
        out->bpp       = lfb_bpp;
    } else {
        out->is_lfb    = FALSE;
        out->phys_addr = 0U;
        out->width     = 0U;
        out->height    = 0U;
        out->pitch     = 0U;
        out->bpp       = 0U;
    }
}

void vga_clear(uint8_t color)
{
    if (fb_backbuffer == NULL || fb_width == 0U || fb_height == 0U) {
        return;
    }
    memset(fb_backbuffer, color & 0x0FU, fb_width * fb_height);
    dirty_y_min = 0;
    dirty_y_max = (int32_t)fb_height - 1;
}

void vga_putpixel(int32_t x, int32_t y, uint8_t color)
{
    if (fb_backbuffer != NULL &&
        x >= 0 && x < (int32_t)fb_width && y >= 0 && y < (int32_t)fb_height) {
        fb_backbuffer[(uint32_t)y * fb_width + (uint32_t)x] = (uint8_t)(color & 0x0FU);
        mark_dirty(y, y);
    }
}

uint8_t vga_getpixel(int32_t x, int32_t y)
{
    if (fb_backbuffer != NULL &&
        x >= 0 && x < (int32_t)fb_width && y >= 0 && y < (int32_t)fb_height) {
        return fb_backbuffer[(uint32_t)y * fb_width + (uint32_t)x];
    }
    return 0;
}

uint8_t vga_getpixel_vram(int32_t x, int32_t y)
{
    if (fb_backbuffer == NULL ||
        x < 0 || x >= (int32_t)fb_width || y < 0 || y >= (int32_t)fb_height) {
        return 0;
    }

    if (lfb_active) {
        uint32_t x_off = (lfb_width > fb_width) ? ((lfb_width - fb_width) / 2U) : 0U;
        uint32_t y_off = (lfb_height > fb_height) ? ((lfb_height - fb_height) / 2U) : 0U;
        volatile const uint8_t *row_ptr = lfb_base + ((uint32_t)y + y_off) * lfb_pitch;
        uint32_t px_x = (uint32_t)x + x_off;
        uint32_t i;

        if (lfb_bpp == 32U) {
            uint32_t raw = *((volatile const uint32_t *)(const void *)row_ptr + px_x) & 0x00FFFFFFUL;
            if (lfb_red_pos == 0U) {
                raw = ((raw & 0xFFU) << 16) | (raw & 0xFF00U) | ((raw >> 16) & 0xFFU);
            }
            for (i = 0; i < 16U; i++) {
                if (lfb_palette32[i] == raw) {
                    return (uint8_t)i;
                }
            }
        } else if (lfb_bpp == 24U) {
            volatile const uint8_t *p24 = row_ptr + px_x * 3U;
            uint32_t raw;
            if (lfb_red_pos == 0U) {
                raw = ((uint32_t)p24[0] << 16) | ((uint32_t)p24[1] << 8) | (uint32_t)p24[2];
            } else {
                raw = ((uint32_t)p24[2] << 16) | ((uint32_t)p24[1] << 8) | (uint32_t)p24[0];
            }
            for (i = 0; i < 16U; i++) {
                if (lfb_palette32[i] == raw) {
                    return (uint8_t)i;
                }
            }
        } else if (lfb_bpp == 8U) {
            return row_ptr[px_x] & 0x0FU;
        }
    }

    return fb_backbuffer[(uint32_t)y * fb_width + (uint32_t)x];
}

void vga_fill_rect(int32_t x, int32_t y, int32_t w, int32_t h, uint8_t color)
{
    int32_t row, col;
    uint8_t c = (uint8_t)(color & 0x0FU);

    if (fb_backbuffer == NULL || fb_width == 0U || fb_height == 0U) {
        return;
    }
    for (row = y; row < y + h; row++) {
        if (row < 0 || row >= (int32_t)fb_height) {
            continue;
        }
        for (col = x; col < x + w; col++) {
            if (col >= 0 && col < (int32_t)fb_width) {
                fb_backbuffer[(uint32_t)row * fb_width + (uint32_t)col] = c;
            }
        }
    }
    mark_dirty(y, y + h - 1);
}

void vga_draw_rect(int32_t x, int32_t y, int32_t w, int32_t h, uint8_t color)
{
    int32_t i;
    for (i = 0; i < w; i++) {
        vga_putpixel(x + i, y, color);
        vga_putpixel(x + i, y + h - 1, color);
    }
    for (i = 0; i < h; i++) {
        vga_putpixel(x, y + i, color);
        vga_putpixel(x + w - 1, y + i, color);
    }
}

void vga_draw_line(int32_t x0, int32_t y0, int32_t x1, int32_t y1, uint8_t color)
{
    int32_t dx = (x1 > x0) ? (x1 - x0) : (x0 - x1);
    int32_t sx = (x0 < x1) ? 1 : -1;
    int32_t dy = (y1 > y0) ? -(y1 - y0) : -(y0 - y1);
    int32_t sy = (y0 < y1) ? 1 : -1;
    int32_t err = dx + dy;

    for (;;) {
        int32_t e2;
        vga_putpixel(x0, y0, color);
        if (x0 == x1 && y0 == y1) {
            break;
        }
        e2 = 2 * err;
        if (e2 >= dy) {
            err += dy;
            x0 += sx;
        }
        if (e2 <= dx) {
            err += dx;
            y0 += sy;
        }
    }
}

void vga_draw_char(int32_t x, int32_t y, char c, uint8_t fg, uint8_t bg, bool_t transparent)
{
    uint8_t idx;
    int32_t row, col;

    if (fb_backbuffer == NULL || fb_width == 0U || fb_height == 0U) {
        return;
    }
    if (c < 32 || c > 127) {
        idx = (uint8_t)('?' - 32);
    } else {
        idx = (uint8_t)(c - 32);
    }

    for (row = 0; row < 8; row++) {
        uint8_t bits = font8x8_basic[idx][row];
        int32_t py = y + row;
        if (py < 0 || py >= (int32_t)fb_height) {
            continue;
        }
        for (col = 0; col < 8; col++) {
            int32_t px = x + col;
            if (px < 0 || px >= (int32_t)fb_width) {
                continue;
            }
            if ((bits & (0x80U >> col)) != 0) {
                fb_backbuffer[(uint32_t)py * fb_width + (uint32_t)px] = (uint8_t)(fg & 0x0FU);
            } else if (!transparent) {
                fb_backbuffer[(uint32_t)py * fb_width + (uint32_t)px] = (uint8_t)(bg & 0x0FU);
            }
        }
    }
    mark_dirty(y, y + 7);
}

void vga_draw_string(int32_t x, int32_t y, const char *str, uint8_t fg, uint8_t bg, bool_t transparent)
{
    int32_t cur_x = x;
    int32_t cur_y = y;

    while (*str != '\0') {
        if (*str == '\n') {
            cur_x = x;
            cur_y += 10;
        } else {
            vga_draw_char(cur_x, cur_y, *str, fg, bg, transparent);
            cur_x += 8;
        }
        str++;
    }
}

void vga_draw_cursor(int32_t x, int32_t y, uint8_t buttons)
{
    int32_t r, c;
    uint8_t fill_color = COLOR_WHITE;

    if ((buttons & MOUSE_BTN_LEFT) != 0) {
        fill_color = COLOR_LIGHT_RED;
    } else if ((buttons & MOUSE_BTN_RIGHT) != 0) {
        fill_color = COLOR_LIGHT_GREEN;
    } else if ((buttons & MOUSE_BTN_MIDDLE) != 0) {
        fill_color = COLOR_YELLOW;
    }

    for (r = 0; r < 12; r++) {
        for (c = 0; c < 12; c++) {
            uint8_t px = cursor_sprite[r][c];
            if (px == 1) {
                vga_putpixel(x + c, y + r, COLOR_BLACK);
            } else if (px == 2) {
                vga_putpixel(x + c, y + r, fill_color);
            }
        }
    }
}

void vga_present(void)
{
    int32_t y;
    int32_t y_start = dirty_y_min;
    int32_t y_end   = dirty_y_max;

    if (fb_backbuffer == NULL || fb_width == 0U || fb_height == 0U || y_start > y_end) {
        return;
    }
    if (y_start < 0) {
        y_start = 0;
    }
    if (y_end >= (int32_t)fb_height) {
        y_end = (int32_t)fb_height - 1;
    }

    if (lfb_active) {
        uint32_t x_off = (lfb_width > fb_width) ? ((lfb_width - fb_width) / 2U) : 0U;
        uint32_t y_off = (lfb_height > fb_height) ? ((lfb_height - fb_height) / 2U) : 0U;

        for (y = y_start; y <= y_end; y++) {
            const uint8_t *row_src = &fb_backbuffer[(uint32_t)y * fb_width];
            volatile uint8_t *row_dst = lfb_base + ((uint32_t)y + y_off) * lfb_pitch;
            uint32_t x;

            if (lfb_bpp == 32U) {
                volatile uint32_t *dst32 = (volatile uint32_t *)(void *)row_dst + x_off;
                if (lfb_red_pos == 0U) {
                    for (x = 0; x < fb_width; x++) {
                        uint32_t rgb = lfb_palette32[row_src[x] & 0x0FU];
                        dst32[x] = ((rgb & 0xFFU) << 16) | (rgb & 0xFF00U) | ((rgb >> 16) & 0xFFU);
                    }
                } else {
                    for (x = 0; x < fb_width; x++) {
                        dst32[x] = lfb_palette32[row_src[x] & 0x0FU];
                    }
                }
            } else if (lfb_bpp == 24U) {
                volatile uint8_t *dst24 = row_dst + x_off * 3U;
                for (x = 0; x < fb_width; x++) {
                    uint32_t rgb = lfb_palette32[row_src[x] & 0x0FU];
                    if (lfb_red_pos == 0U) {
                        dst24[x * 3 + 0] = (uint8_t)((rgb >> 16) & 0xFFU);
                        dst24[x * 3 + 1] = (uint8_t)((rgb >> 8) & 0xFFU);
                        dst24[x * 3 + 2] = (uint8_t)(rgb & 0xFFU);
                    } else {
                        dst24[x * 3 + 0] = (uint8_t)(rgb & 0xFFU);
                        dst24[x * 3 + 1] = (uint8_t)((rgb >> 8) & 0xFFU);
                        dst24[x * 3 + 2] = (uint8_t)((rgb >> 16) & 0xFFU);
                    }
                }
            } else if (lfb_bpp == 16U) {
                volatile uint16_t *dst16 = (volatile uint16_t *)(void *)row_dst + x_off;
                for (x = 0; x < fb_width; x++) {
                    uint32_t rgb = lfb_palette32[row_src[x] & 0x0FU];
                    uint16_t r5 = (uint16_t)((rgb >> 19) & 0x1FU);
                    uint16_t g6 = (uint16_t)((rgb >> 10) & 0x3FU);
                    uint16_t b5 = (uint16_t)((rgb >> 3) & 0x1FU);
                    dst16[x] = (uint16_t)((r5 << 11) | (g6 << 5) | b5);
                }
            } else if (lfb_bpp == 15U) {
                volatile uint16_t *dst16 = (volatile uint16_t *)(void *)row_dst + x_off;
                for (x = 0; x < fb_width; x++) {
                    uint32_t rgb = lfb_palette32[row_src[x] & 0x0FU];
                    uint16_t r5 = (uint16_t)((rgb >> 19) & 0x1FU);
                    uint16_t g5 = (uint16_t)((rgb >> 11) & 0x1FU);
                    uint16_t b5 = (uint16_t)((rgb >> 3) & 0x1FU);
                    dst16[x] = (uint16_t)((r5 << 10) | (g5 << 5) | b5);
                }
            } else if (lfb_bpp == 8U) {
                volatile uint8_t *dst8 = row_dst + x_off;
                for (x = 0; x < fb_width; x++) {
                    dst8[x] = row_src[x] & 0x0FU;
                }
            }
        }
    }

    dirty_y_min = (int32_t)fb_height;
    dirty_y_max = -1;
}

uint8_t *vga_get_backbuffer(void)
{
    dirty_y_min = 0;
    dirty_y_max = (int32_t)fb_height - 1;
    return fb_backbuffer;
}

uint8_t *vga_get_backbuffer_raw(void)
{
    return fb_backbuffer;
}

void vga_mark_dirty_range(uint32_t offset, uint32_t size)
{
    if (size == 0U || fb_width == 0U) {
        return;
    }
    mark_dirty((int32_t)(offset / fb_width),
               (int32_t)((offset + size - 1U) / fb_width));
}

uint32_t vga_get_width(void)
{
    return fb_width;
}

uint32_t vga_get_height(void)
{
    return fb_height;
}

uint32_t vga_get_fb_size(void)
{
    return fb_width * fb_height;
}
