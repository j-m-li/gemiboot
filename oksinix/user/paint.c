/* SPDX-License-Identifier: CC0-1.0 */
/*
 * Public Domain (CC0 1.0 Universal)
 * Oksinix - Ring-3 Dynamic Framebuffer (/dev/fb0) & Mouse (/dev/mouse) Paint Demo
 *
 * Built with Oksinix cc.elf and linked against user/libc.a.
 * Queries /dev/fb0 dimensions dynamically via FBIOGET_VSCREENINFO and stores
 * the canvas as 4-bit packed nibbles (2 pixels/byte) with optional 2-slab
 * allocation so any resolution from 640x480 up to 4K (3840x2160) works cleanly.
 *
 * Controls:
 *   Left button drag   - Draw freehand strokes (or straight lines in LINE mode)
 *   Right button drag  - Draw straight line with live rubber-band preview
 *   Top toolbar clicks - Pick color (0..15), toggle LINE/FREE, 1px/3px, CLR, SAVE, QUIT
 *   Keyboard shortcuts - 'l' toggle line mode, '1'/'3' brush size, 'c' clear,
 *                        's' save BMP, 'q' or ESC quit
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <linux/fb.h>

#define TOOLBAR_H      28
#define STATUS_H       16
#define CURSOR_W       8
#define CURSOR_H       12
#define MAX_PREVIEW_PX 16384
#define BLIT_BUF_BYTES 32768

/* Standard 16-color VGA palette indices */
#define COL_BLACK         0
#define COL_BLUE          1
#define COL_GREEN         2
#define COL_CYAN          3
#define COL_RED           4
#define COL_MAGENTA       5
#define COL_BROWN         6
#define COL_LIGHT_GRAY    7
#define COL_DARK_GRAY     8
#define COL_LIGHT_BLUE    9
#define COL_LIGHT_GREEN   10
#define COL_LIGHT_CYAN    11
#define COL_LIGHT_RED     12
#define COL_LIGHT_MAGENTA 13
#define COL_YELLOW        14
#define COL_WHITE         15

#define MOUSE_BTN_LEFT    0x01U
#define MOUSE_BTN_RIGHT   0x02U

/* Matches kernel struct mouse_state in include/ps2.h */
struct ok_mouse_state {
    int32_t  x;
    int32_t  y;
    int32_t  dx;
    int32_t  dy;
    uint8_t  buttons;
    uint32_t packets;
};

/* Matches kernel struct key_event in include/ps2.h */
struct ok_key_event {
    uint8_t scancode;
    char    ascii;
    int     released;
    int     shift;
    int     ctrl;
    int     alt;
    int     extended;
};

struct saved_px {
    int16_t x;
    int16_t y;
    uint8_t col;
};

/* Exact 16-color VGA RGB palette matching drivers/vga.c (scaled 0..63 -> 0..255) */
static const uint8_t vga_rgb[16][3] = {
    {   0,   0,   0 }, /* 0: Black */
    {   0,   0, 170 }, /* 1: Blue */
    {   0, 170,   0 }, /* 2: Green */
    {   0, 170, 170 }, /* 3: Cyan */
    { 170,   0,   0 }, /* 4: Red */
    { 170,   0, 170 }, /* 5: Magenta */
    { 170,  85,   0 }, /* 6: Brown */
    { 170, 170, 170 }, /* 7: Light Gray */
    {  85,  85,  85 }, /* 8: Dark Gray */
    {  85,  85, 255 }, /* 9: Light Blue */
    {  85, 255,  85 }, /* 10: Light Green */
    {  85, 255, 255 }, /* 11: Light Cyan */
    { 255,  85,  85 }, /* 12: Light Red */
    { 255,  85, 255 }, /* 13: Light Magenta */
    { 255, 255,  85 }, /* 14: Yellow */
    { 255, 255, 255 }  /* 15: White */
};

/* Compact 5x7 bitmap font for printable ASCII (uppercase, digits, punctuation) */
struct glyph5x7 {
    char    ch;
    uint8_t rows[7];
};

static const struct glyph5x7 font5x7[] = {
    { ' ', { 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00 } },
    { '!', { 0x04, 0x04, 0x04, 0x04, 0x04, 0x00, 0x04 } },
    { '(', { 0x02, 0x04, 0x08, 0x08, 0x08, 0x04, 0x02 } },
    { ')', { 0x08, 0x04, 0x02, 0x02, 0x02, 0x04, 0x08 } },
    { ',', { 0x00, 0x00, 0x00, 0x00, 0x00, 0x04, 0x08 } },
    { '-', { 0x00, 0x00, 0x00, 0x1F, 0x00, 0x00, 0x00 } },
    { '.', { 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x04 } },
    { '/', { 0x01, 0x02, 0x02, 0x04, 0x08, 0x08, 0x10 } },
    { ':', { 0x00, 0x04, 0x00, 0x00, 0x00, 0x04, 0x00 } },
    { '=', { 0x00, 0x00, 0x1F, 0x00, 0x1F, 0x00, 0x00 } },
    { '_', { 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x1F } },
    { '0', { 0x0E, 0x11, 0x13, 0x15, 0x19, 0x11, 0x0E } },
    { '1', { 0x04, 0x0C, 0x04, 0x04, 0x04, 0x04, 0x0E } },
    { '2', { 0x0E, 0x11, 0x01, 0x06, 0x08, 0x10, 0x1F } },
    { '3', { 0x0E, 0x11, 0x01, 0x06, 0x01, 0x11, 0x0E } },
    { '4', { 0x02, 0x06, 0x0A, 0x12, 0x1F, 0x02, 0x02 } },
    { '5', { 0x1F, 0x10, 0x1E, 0x01, 0x01, 0x11, 0x0E } },
    { '6', { 0x06, 0x08, 0x10, 0x1E, 0x11, 0x11, 0x0E } },
    { '7', { 0x1F, 0x01, 0x02, 0x04, 0x08, 0x08, 0x08 } },
    { '8', { 0x0E, 0x11, 0x11, 0x0E, 0x11, 0x11, 0x0E } },
    { '9', { 0x0E, 0x11, 0x11, 0x0F, 0x01, 0x02, 0x0C } },
    { 'A', { 0x0E, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11 } },
    { 'B', { 0x1E, 0x11, 0x11, 0x1E, 0x11, 0x11, 0x1E } },
    { 'C', { 0x0E, 0x11, 0x10, 0x10, 0x10, 0x11, 0x0E } },
    { 'D', { 0x1E, 0x11, 0x11, 0x11, 0x11, 0x11, 0x1E } },
    { 'E', { 0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x1F } },
    { 'F', { 0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x10 } },
    { 'G', { 0x0E, 0x11, 0x10, 0x17, 0x11, 0x11, 0x0F } },
    { 'H', { 0x11, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11 } },
    { 'I', { 0x0E, 0x04, 0x04, 0x04, 0x04, 0x04, 0x0E } },
    { 'J', { 0x07, 0x02, 0x02, 0x02, 0x12, 0x12, 0x0C } },
    { 'K', { 0x11, 0x12, 0x14, 0x18, 0x14, 0x12, 0x11 } },
    { 'L', { 0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x1F } },
    { 'M', { 0x11, 0x1B, 0x15, 0x15, 0x11, 0x11, 0x11 } },
    { 'N', { 0x11, 0x19, 0x15, 0x13, 0x11, 0x11, 0x11 } },
    { 'O', { 0x0E, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E } },
    { 'P', { 0x1E, 0x11, 0x11, 0x1E, 0x10, 0x10, 0x10 } },
    { 'Q', { 0x0E, 0x11, 0x11, 0x11, 0x15, 0x12, 0x0D } },
    { 'R', { 0x1E, 0x11, 0x11, 0x1E, 0x14, 0x12, 0x11 } },
    { 'S', { 0x0F, 0x10, 0x10, 0x0E, 0x01, 0x01, 0x1E } },
    { 'T', { 0x1F, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04 } },
    { 'U', { 0x11, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E } },
    { 'V', { 0x11, 0x11, 0x11, 0x11, 0x11, 0x0A, 0x04 } },
    { 'W', { 0x11, 0x11, 0x11, 0x15, 0x15, 0x1B, 0x11 } },
    { 'X', { 0x11, 0x11, 0x0A, 0x04, 0x0A, 0x11, 0x11 } },
    { 'Y', { 0x11, 0x11, 0x0A, 0x04, 0x04, 0x04, 0x04 } },
    { 'Z', { 0x1F, 0x01, 0x02, 0x04, 0x08, 0x10, 0x1F } },
    { '\0', { 0, 0, 0, 0, 0, 0, 0 } }
};

/* Dynamic framebuffer dimensions & 4-bit packed canvas (up to 2 slabs for 4K+) */
static int      fb_w = 0;
static int      fb_h = 0;
static int      packed_stride = 0;
static int      canvas_y0 = TOOLBAR_H;
static int      canvas_y1 = 0;
static int      slab_split_y = 0;
static uint8_t *canvas_slab0 = NULL;
static uint8_t *canvas_slab1 = NULL;
static uint8_t  blit_buf[BLIT_BUF_BYTES];

/* Save-under buffers for non-destructive cursor and rubber-band line preview */
static uint8_t         cursor_under[CURSOR_W * CURSOR_H];
static struct saved_px preview_saved[MAX_PREVIEW_PX];
static int             preview_count = 0;

/* Dirty scanline tracking for fast partial /dev/fb0 blits */
static int dirty_y0 = 0;
static int dirty_y1 = -1;

static uint8_t *canvas_row(int y)
{
    if (canvas_slab1 != NULL && y >= slab_split_y) {
        return canvas_slab1 + (size_t)(y - slab_split_y) * (size_t)packed_stride;
    }
    return canvas_slab0 + (size_t)y * (size_t)packed_stride;
}

static uint8_t get_px(int x, int y)
{
    uint8_t b;
    if (x < 0 || x >= fb_w || y < 0 || y >= fb_h) {
        return 0U;
    }
    b = canvas_row(y)[x >> 1];
    return ((x & 1) == 0) ? (uint8_t)((b >> 4) & 0x0FU) : (uint8_t)(b & 0x0FU);
}

static void put_px(int x, int y, uint8_t col)
{
    uint8_t *p;
    if (x < 0 || x >= fb_w || y < 0 || y >= fb_h) {
        return;
    }
    p = &canvas_row(y)[x >> 1];
    if ((x & 1) == 0) {
        *p = (uint8_t)((*p & 0x0FU) | ((col & 0x0FU) << 4));
    } else {
        *p = (uint8_t)((*p & 0xF0U) | (col & 0x0FU));
    }
}

static void mark_rows_dirty(int y0, int y1)
{
    if (y0 > y1) {
        int tmp = y0;
        y0 = y1;
        y1 = tmp;
    }
    if (y0 < 0) y0 = 0;
    if (y1 >= fb_h) y1 = fb_h - 1;
    if (y0 > y1) return;
    if (dirty_y0 > dirty_y1) {
        dirty_y0 = y0;
        dirty_y1 = y1;
    } else {
        if (y0 < dirty_y0) dirty_y0 = y0;
        if (y1 > dirty_y1) dirty_y1 = y1;
    }
}

static void put_canvas_px(int x, int y, uint8_t col, int thick, int save_preview)
{
    int dy, dx;
    int r = (thick > 1) ? 1 : 0;
    for (dy = -r; dy <= r; dy++) {
        for (dx = -r; dx <= r; dx++) {
            int px = x + dx;
            int py = y + dy;
            if (px >= 0 && px < fb_w && py >= canvas_y0 && py <= canvas_y1) {
                if (save_preview && preview_count < MAX_PREVIEW_PX) {
                    preview_saved[preview_count].x = (int16_t)px;
                    preview_saved[preview_count].y = (int16_t)py;
                    preview_saved[preview_count].col = get_px(px, py);
                    preview_count++;
                }
                put_px(px, py, col);
            }
        }
    }
}

static void fill_rect(int x, int y, int w, int h, uint8_t col)
{
    int j, i;
    uint8_t pair = (uint8_t)(((col & 0x0FU) << 4) | (col & 0x0FU));
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x + w > fb_w) w = fb_w - x;
    if (y + h > fb_h) h = fb_h - y;
    if (w <= 0 || h <= 0) return;

    if (x == 0 && w == fb_w) {
        for (j = 0; j < h; j++) {
            memset(canvas_row(y + j), (int)pair, (size_t)packed_stride);
        }
        return;
    }
    for (j = 0; j < h; j++) {
        int py = y + j;
        int x_end = x + w;
        int cur = x;
        if ((cur & 1) != 0 && cur < x_end) {
            put_px(cur, py, col);
            cur++;
        }
        if (cur + 1 < x_end) {
            int pairs = (x_end - cur) >> 1;
            memset(&canvas_row(py)[cur >> 1], (int)pair, (size_t)pairs);
            cur += pairs * 2;
        }
        for (i = cur; i < x_end; i++) {
            put_px(i, py, col);
        }
    }
}

static void draw_rect(int x, int y, int w, int h, uint8_t col)
{
    int i;
    for (i = 0; i < w; i++) {
        put_px(x + i, y, col);
        put_px(x + i, y + h - 1, col);
    }
    for (i = 0; i < h; i++) {
        put_px(x, y + i, col);
        put_px(x + w - 1, y + i, col);
    }
}

/* Bresenham integer line rasterizer clipped to the canvas region */
static void draw_line_canvas(int x0, int y0, int x1, int y1,
                             uint8_t col, int thick, int save_preview)
{
    int dx = (x1 > x0) ? (x1 - x0) : (x0 - x1);
    int dy = (y1 > y0) ? (y1 - y0) : (y0 - y1);
    int sx = (x0 < x1) ? 1 : -1;
    int sy = (y0 < y1) ? 1 : -1;
    int err = dx - dy;

    mark_rows_dirty(y0 - 2, y1 + 2);

    for (;;) {
        put_canvas_px(x0, y0, col, thick, save_preview);
        if (x0 == x1 && y0 == y1) {
            break;
        }
        {
            int e2 = err * 2;
            if (e2 > -dy) {
                err -= dy;
                x0 += sx;
            }
            if (e2 < dx) {
                err += dx;
                y0 += sy;
            }
        }
    }
}

static void restore_preview_line(void)
{
    int i;
    for (i = preview_count - 1; i >= 0; i--) {
        put_px((int)preview_saved[i].x, (int)preview_saved[i].y, preview_saved[i].col);
    }
    preview_count = 0;
}

static void draw_char(int x, int y, char ch, uint8_t fg)
{
    int i, row, col;
    if (ch >= 'a' && ch <= 'z') {
        ch = (char)(ch - 'a' + 'A');
    }
    for (i = 0; font5x7[i].ch != '\0'; i++) {
        if (font5x7[i].ch == ch) {
            for (row = 0; row < 7; row++) {
                uint8_t bits = font5x7[i].rows[row];
                for (col = 0; col < 5; col++) {
                    if ((bits & (uint8_t)(0x10U >> col)) != 0U) {
                        put_px(x + col, y + row, fg);
                    }
                }
            }
            return;
        }
    }
}

static void draw_text(int x, int y, const char *s, uint8_t fg)
{
    while (*s != '\0') {
        draw_char(x, y, *s, fg);
        x += 6;
        s++;
    }
}

static void draw_button(int x, int y, int w, int h,
                        const char *label, uint8_t bg, uint8_t fg, int active)
{
    fill_rect(x, y, w, h, bg);
    draw_rect(x, y, w, h, active ? COL_YELLOW : COL_WHITE);
    draw_text(x + 5, y + 6, label, fg);
}

static void draw_toolbar(uint8_t active_col, int line_mode, int brush_sz)
{
    int c;
    fill_rect(0, 0, fb_w, TOOLBAR_H, COL_DARK_GRAY);
    fill_rect(0, TOOLBAR_H - 1, fb_w, 1, COL_BLACK);

    for (c = 0; c < 16; c++) {
        int sx = 4 + c * 20;
        fill_rect(sx, 4, 18, 20, (uint8_t)c);
        if ((uint8_t)c == active_col) {
            draw_rect(sx, 4, 18, 20, (c == COL_YELLOW || c == COL_WHITE) ? COL_RED : COL_YELLOW);
            draw_rect(sx + 1, 5, 16, 18, COL_WHITE);
        } else {
            draw_rect(sx, 4, 18, 20, COL_BLACK);
        }
    }

    draw_button(332, 4, 52, 20, line_mode ? "LINE" : "FREE",
                line_mode ? COL_BLUE : COL_LIGHT_GRAY,
                line_mode ? COL_WHITE : COL_BLACK, line_mode);
    draw_button(390, 4, 40, 20, (brush_sz > 1) ? "3PX" : "1PX",
                COL_LIGHT_GRAY, COL_BLACK, brush_sz > 1);
    draw_button(436, 4, 44, 20, "CLR", COL_BROWN, COL_WHITE, 0);
    draw_button(486, 4, 52, 20, "SAVE", COL_GREEN, COL_WHITE, 0);
    draw_button(544, 4, 52, 20, "QUIT", COL_RED, COL_WHITE, 0);
    mark_rows_dirty(0, TOOLBAR_H - 1);
}

static void draw_status_bar(uint8_t active_col, int line_mode,
                            int mx, int my, const char *status_msg)
{
    char info[128];
    fill_rect(0, fb_h - STATUS_H, fb_w, STATUS_H, COL_BLUE);
    fill_rect(0, fb_h - STATUS_H, fb_w, 1, COL_WHITE);
    sprintf(info, "%dx%d POS:(%3d,%3d) COL:%2u %s %s",
            fb_w, fb_h, mx, my, (unsigned int)active_col,
            line_mode ? "LINE" : "FREE",
            status_msg);
    draw_text(6, fb_h - STATUS_H + 5, info, COL_WHITE);
}

static void save_cursor_under(int x, int y)
{
    int r, c;
    for (r = 0; r < CURSOR_H; r++) {
        for (c = 0; c < CURSOR_W; c++) {
            cursor_under[r * CURSOR_W + c] = get_px(x + c, y + r);
        }
    }
}

static void restore_cursor_under(int x, int y)
{
    int r, c;
    for (r = 0; r < CURSOR_H; r++) {
        for (c = 0; c < CURSOR_W; c++) {
            put_px(x + c, y + r, cursor_under[r * CURSOR_W + c]);
        }
    }
}

static void draw_cursor_overlay(int x, int y, uint8_t buttons)
{
    static const char *const arrow[CURSOR_H] = {
        "X.......",
        "XX......",
        "XOX.....",
        "XOOX....",
        "XOOOX...",
        "XOOOOX..",
        "XOOOOOX.",
        "XOOXXXX.",
        "XOX.....",
        "XX......",
        "X.......",
        "........"
    };
    int r, c;
    uint8_t fill = (buttons != 0U) ? COL_YELLOW : COL_WHITE;
    for (r = 0; r < CURSOR_H; r++) {
        for (c = 0; c < CURSOR_W; c++) {
            char ch = arrow[r][c];
            if (ch == 'X') {
                put_px(x + c, y + r, COL_BLACK);
            } else if (ch == 'O') {
                put_px(x + c, y + r, fill);
            }
        }
    }
}

/* Unpack 4-bit packed rows [y0..y1] in batched chunks into /dev/fb0 */
static void blit_rows(int fb_fd, int y0, int y1)
{
    int max_rows;
    int y;

    if (y0 < 0) y0 = 0;
    if (y1 >= fb_h) y1 = fb_h - 1;
    if (y0 > y1 || fb_w <= 0) return;

    max_rows = BLIT_BUF_BYTES / fb_w;
    if (max_rows < 1) max_rows = 1;

    y = y0;
    while (y <= y1) {
        int n = y1 - y + 1;
        int r, x;
        size_t off;
        if (n > max_rows) n = max_rows;

        for (r = 0; r < n; r++) {
            const uint8_t *src = canvas_row(y + r);
            uint8_t *dst = &blit_buf[(size_t)r * (size_t)fb_w];
            int pairs = fb_w >> 1;
            for (x = 0; x < pairs; x++) {
                uint8_t b = src[x];
                dst[x * 2]     = (uint8_t)((b >> 4) & 0x0FU);
                dst[x * 2 + 1] = (uint8_t)(b & 0x0FU);
            }
            if ((fb_w & 1) != 0) {
                dst[fb_w - 1] = (uint8_t)((src[pairs] >> 4) & 0x0FU);
            }
        }

        off = (size_t)y * (size_t)fb_w;
        (void)lseek(fb_fd, (off_t)off, SEEK_SET);
        (void)write(fb_fd, blit_buf, (size_t)n * (size_t)fb_w);
        y += n;
    }
}

static void write_u16_le(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)(v & 0xFFU);
    p[1] = (uint8_t)((v >> 8) & 0xFFU);
}

static void write_u32_le(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v & 0xFFU);
    p[1] = (uint8_t)((v >> 8) & 0xFFU);
    p[2] = (uint8_t)((v >> 16) & 0xFFU);
    p[3] = (uint8_t)((v >> 24) & 0xFFU);
}

/* Save dynamic fb_w x fb_h 4-bit (16-color VGA palette) Windows BMP */
static int save_bmp(const char *path, uint32_t *out_bytes)
{
    FILE *fp;
    uint8_t hdr[14 + 40 + 64];
    uint8_t pad_zeros[4];
    int y, i;
    uint32_t bmp_stride = (uint32_t)((packed_stride + 3) & ~3);
    uint32_t pad_len = bmp_stride - (uint32_t)packed_stride;
    uint32_t img_size = bmp_stride * (uint32_t)fb_h;
    uint32_t file_size = 118U + img_size;

    pad_zeros[0] = 0U; pad_zeros[1] = 0U; pad_zeros[2] = 0U; pad_zeros[3] = 0U;

    fp = fopen(path, "wb");
    if (fp == NULL) {
        return -1;
    }

    memset(hdr, 0, sizeof(hdr));
    /* BITMAPFILEHEADER (14 bytes) */
    hdr[0] = (uint8_t)'B';
    hdr[1] = (uint8_t)'M';
    write_u32_le(&hdr[2], file_size);
    write_u32_le(&hdr[10], 118U);

    /* BITMAPINFOHEADER (40 bytes) */
    write_u32_le(&hdr[14], 40U);
    write_u32_le(&hdr[18], (uint32_t)fb_w);
    write_u32_le(&hdr[22], (uint32_t)fb_h);
    write_u16_le(&hdr[26], 1U);   /* planes */
    write_u16_le(&hdr[28], 4U);   /* 4 bpp (16 colors) */
    write_u32_le(&hdr[30], 0U);   /* BI_RGB */
    write_u32_le(&hdr[34], img_size);
    write_u32_le(&hdr[38], 2835U);
    write_u32_le(&hdr[42], 2835U);
    write_u32_le(&hdr[46], 16U);
    write_u32_le(&hdr[50], 16U);

    /* 16-entry BGRA palette */
    for (i = 0; i < 16; i++) {
        uint8_t *q = &hdr[54 + i * 4];
        q[0] = vga_rgb[i][2]; /* Blue */
        q[1] = vga_rgb[i][1]; /* Green */
        q[2] = vga_rgb[i][0]; /* Red */
        q[3] = 0U;
    }

    if (fwrite(hdr, 1U, sizeof(hdr), fp) != sizeof(hdr)) {
        fclose(fp);
        return -1;
    }

    /* Packed 4-bit rows match 4-bit BMP layout directly (written bottom-up) */
    for (y = fb_h - 1; y >= 0; y--) {
        if (fwrite(canvas_row(y), 1U, (size_t)packed_stride, fp) != (size_t)packed_stride) {
            fclose(fp);
            return -1;
        }
        if (pad_len > 0U && fwrite(pad_zeros, 1U, (size_t)pad_len, fp) != (size_t)pad_len) {
            fclose(fp);
            return -1;
        }
    }

    if (fclose(fp) != 0) {
        return -1;
    }
    if (out_bytes != NULL) {
        *out_bytes = file_size;
    }
    return 0;
}

static void clear_canvas(void)
{
    fill_rect(0, canvas_y0, fb_w, canvas_y1 - canvas_y0 + 1, COL_WHITE);
    mark_rows_dirty(canvas_y0, canvas_y1);
}

static void log_serial(const char *msg)
{
    int sfd = open("/dev/ttyS0", O_WRONLY);
    if (sfd >= 0) {
        (void)write(sfd, msg, strlen(msg));
        (void)close(sfd);
    }
}

static int alloc_canvas(void)
{
    size_t total = (size_t)packed_stride * (size_t)fb_h;

    canvas_slab0 = (uint8_t *)malloc(total);
    if (canvas_slab0 != NULL) {
        canvas_slab1 = NULL;
        slab_split_y = fb_h;
        return 0;
    }

    /* 2-slab fallback for ultra-high resolutions (e.g. 4K across brk + mmap2) */
    slab_split_y = (fb_h * 3) / 4;
    canvas_slab0 = (uint8_t *)malloc((size_t)packed_stride * (size_t)slab_split_y);
    canvas_slab1 = (uint8_t *)malloc((size_t)packed_stride * (size_t)(fb_h - slab_split_y));
    if (canvas_slab0 == NULL || canvas_slab1 == NULL) {
        free(canvas_slab0);
        free(canvas_slab1);
        canvas_slab0 = NULL;
        canvas_slab1 = NULL;
        return -1;
    }
    return 0;
}

int main(int argc, char **argv)
{
    const char *out_path = "/mnt/DRAW.BMP";
    int fb_fd;
    int mouse_fd;
    int kbd_fd;
    struct fb_var_screeninfo vinfo;
    uint8_t active_col = COL_RED;
    int line_mode = 0;
    int brush_sz = 3;
    int running = 1;
    int saved_ok = 0;
    uint32_t saved_bytes = 0U;
    int need_present = 1;

    struct ok_mouse_state ms;
    int prev_x;
    int prev_y;
    int last_cx;
    int last_cy;
    uint8_t prev_btn = 0U;

    int drawing_free = 0;
    int drawing_line = 0;
    int line_x0 = 0, line_y0 = 0;
    int prev_line_y0 = 0, prev_line_y1 = -1;

    char status_msg[48];
    char log_buf[64];

    if (argc >= 2 && argv[1][0] != '\0') {
        out_path = argv[1];
    }

    fb_fd = open("/dev/fb0", O_RDWR);
    if (fb_fd < 0) {
        printf("paint: cannot open /dev/fb0\n");
        return 1;
    }

    memset(&vinfo, 0, sizeof(vinfo));
    if (ioctl(fb_fd, FBIOGET_VSCREENINFO, &vinfo) != 0 ||
        vinfo.xres < 320U || vinfo.yres < 200U) {
        printf("paint: framebuffer not available or invalid geometry\n");
        (void)close(fb_fd);
        return 1;
    }
    fb_w = (int)vinfo.xres;
    fb_h = (int)vinfo.yres;
    packed_stride = (fb_w + 1) / 2;
    canvas_y0 = TOOLBAR_H;
    canvas_y1 = fb_h - STATUS_H - 1;

    if (alloc_canvas() < 0) {
        printf("paint: out of memory for %dx%d framebuffer (%u bytes packed)\n",
               fb_w, fb_h, (unsigned int)((size_t)packed_stride * (size_t)fb_h));
        (void)close(fb_fd);
        return 1;
    }

    sprintf(log_buf, "[PAINT] Active framebuffer %dx%d (%u bytes packed)\n",
            fb_w, fb_h, (unsigned int)((size_t)packed_stride * (size_t)fb_h));
    log_serial(log_buf);

    mouse_fd = open("/dev/mouse", O_RDONLY);
    kbd_fd = open("/dev/kbd", O_RDONLY);

    memset(&ms, 0, sizeof(ms));
    ms.x = fb_w / 2;
    ms.y = fb_h / 2;
    prev_x = ms.x;
    prev_y = ms.y;
    last_cx = ms.x;
    last_cy = ms.y;

    sprintf(status_msg, "L:DRAW R:LINE S:SAVE Q:QUIT");
    clear_canvas();
    draw_toolbar(active_col, line_mode, brush_sz);
    draw_status_bar(active_col, line_mode, ms.x, ms.y, status_msg);
    mark_rows_dirty(0, fb_h - 1);

    while (running) {
        struct ok_key_event kev;
        uint8_t ch;
        int cur_x = ms.x;
        int cur_y = ms.y;
        uint8_t cur_btn = ms.buttons;

        if (mouse_fd >= 0 && read(mouse_fd, &ms, sizeof(ms)) == (ssize_t)sizeof(ms)) {
            if (ms.x < 0) ms.x = 0;
            if (ms.x >= fb_w) ms.x = fb_w - 1;
            if (ms.y < 0) ms.y = 0;
            if (ms.y >= fb_h) ms.y = fb_h - 1;
            cur_x = ms.x;
            cur_y = ms.y;
            cur_btn = ms.buttons;
        }

        if (cur_x != prev_x || cur_y != prev_y || cur_btn != prev_btn) {
            int left_now  = ((cur_btn & MOUSE_BTN_LEFT) != 0U) ? 1 : 0;
            int left_was  = ((prev_btn & MOUSE_BTN_LEFT) != 0U) ? 1 : 0;
            int right_now = ((cur_btn & MOUSE_BTN_RIGHT) != 0U) ? 1 : 0;
            int right_was = ((prev_btn & MOUSE_BTN_RIGHT) != 0U) ? 1 : 0;

            /* Left button newly pressed */
            if (left_now && !left_was) {
                if (cur_y < TOOLBAR_H) {
                    if (cur_x >= 4 && cur_x < 4 + 16 * 20) {
                        active_col = (uint8_t)((cur_x - 4) / 20);
                        sprintf(status_msg, "COLOR %u SELECTED", (unsigned int)active_col);
                        draw_toolbar(active_col, line_mode, brush_sz);
                    } else if (cur_x >= 332 && cur_x < 384) {
                        line_mode = !line_mode;
                        sprintf(status_msg, line_mode ? "MODE: STRAIGHT LINE" : "MODE: FREEHAND");
                        draw_toolbar(active_col, line_mode, brush_sz);
                    } else if (cur_x >= 390 && cur_x < 430) {
                        brush_sz = (brush_sz == 1) ? 3 : 1;
                        sprintf(status_msg, "BRUSH: %dPX", brush_sz);
                        draw_toolbar(active_col, line_mode, brush_sz);
                    } else if (cur_x >= 436 && cur_x < 480) {
                        clear_canvas();
                        sprintf(status_msg, "CANVAS CLEARED");
                    } else if (cur_x >= 486 && cur_x < 538) {
                        draw_status_bar(active_col, line_mode, cur_x, cur_y, "SAVED");
                        if (save_bmp(out_path, &saved_bytes) == 0) {
                            saved_ok = 1;
                            sprintf(status_msg, "SAVED %s", out_path);
                            log_serial("[PAINT] Saved BMP successfully\n");
                        } else {
                            sprintf(status_msg, "SAVE FAILED!");
                        }
                    } else if (cur_x >= 544 && cur_x < 596) {
                        running = 0;
                    }
                } else if (cur_y >= canvas_y0 && cur_y <= canvas_y1) {
                    if (line_mode) {
                        drawing_line = 1;
                        line_x0 = cur_x;
                        line_y0 = cur_y;
                    } else {
                        drawing_free = 1;
                        draw_line_canvas(cur_x, cur_y, cur_x, cur_y, active_col, brush_sz, 0);
                    }
                }
            } else if (left_now && left_was) {
                if (drawing_free) {
                    draw_line_canvas(prev_x, prev_y, cur_x, cur_y, active_col, brush_sz, 0);
                }
            } else if (!left_now && left_was) {
                if (drawing_free) {
                    drawing_free = 0;
                }
                if (drawing_line && !right_now) {
                    draw_line_canvas(line_x0, line_y0, cur_x, cur_y, active_col, brush_sz, 0);
                    drawing_line = 0;
                }
            }

            /* Right button always draws a rubber-band straight line */
            if (right_now && !right_was && cur_y >= canvas_y0 && cur_y <= canvas_y1) {
                drawing_line = 1;
                line_x0 = cur_x;
                line_y0 = cur_y;
            } else if (!right_now && right_was && drawing_line) {
                draw_line_canvas(line_x0, line_y0, cur_x, cur_y, active_col, brush_sz, 0);
                drawing_line = 0;
            }

            prev_x = cur_x;
            prev_y = cur_y;
            prev_btn = cur_btn;
            need_present = 1;
        }

        /* Poll keyboard shortcuts (bounded per frame so rendering is never starved) */
        {
            int kburst;
            for (kburst = 0; kburst < 16; kburst++) {
                char key = '\0';
                if (kbd_fd >= 0 && read(kbd_fd, &kev, sizeof(kev)) == (ssize_t)sizeof(kev)) {
                    if (kev.released) {
                        continue;
                    }
                    key = kev.ascii;
                } else if (read(0, &ch, 1U) == 1) {
                    key = (char)ch;
                } else {
                    break;
                }

                if (key == 'q' || key == 'Q' || key == 27) {
                    running = 0;
                    break;
                } else if (key == 'c' || key == 'C') {
                    clear_canvas();
                    sprintf(status_msg, "CANVAS CLEARED");
                    need_present = 1;
                } else if (key == 'l' || key == 'L') {
                    line_mode = !line_mode;
                    sprintf(status_msg, line_mode ? "MODE: STRAIGHT LINE" : "MODE: FREEHAND");
                    draw_toolbar(active_col, line_mode, brush_sz);
                    need_present = 1;
                } else if (key == '1') {
                    brush_sz = 1;
                    sprintf(status_msg, "BRUSH: 1PX");
                    draw_toolbar(active_col, line_mode, brush_sz);
                    need_present = 1;
                } else if (key == '3') {
                    brush_sz = 3;
                    sprintf(status_msg, "BRUSH: 3PX");
                    draw_toolbar(active_col, line_mode, brush_sz);
                    need_present = 1;
                } else if (key == 's' || key == 'S') {
                    draw_status_bar(active_col, line_mode, cur_x, cur_y, "SAVED");
                    if (save_bmp(out_path, &saved_bytes) == 0) {
                        saved_ok = 1;
                        sprintf(status_msg, "SAVED %s", out_path);
                        log_serial("[PAINT] Saved BMP successfully\n");
                    } else {
                        sprintf(status_msg, "SAVE FAILED!");
                    }
                    need_present = 1;
                }
            }
        }

        if (need_present && running) {
            mark_rows_dirty(last_cy, last_cy + CURSOR_H - 1);
            mark_rows_dirty(cur_y, cur_y + CURSOR_H - 1);
            if (prev_line_y0 <= prev_line_y1) {
                mark_rows_dirty(prev_line_y0, prev_line_y1);
                prev_line_y0 = 0;
                prev_line_y1 = -1;
            }

            draw_status_bar(active_col, line_mode, cur_x, cur_y, status_msg);

            if (drawing_line) {
                draw_line_canvas(line_x0, line_y0, cur_x, cur_y, active_col, brush_sz, 1);
                prev_line_y0 = ((line_y0 < cur_y) ? line_y0 : cur_y) - 2;
                prev_line_y1 = ((line_y0 > cur_y) ? line_y0 : cur_y) + 2;
            }
            save_cursor_under(cur_x, cur_y);
            draw_cursor_overlay(cur_x, cur_y, cur_btn);

            if (dirty_y0 <= dirty_y1) {
                if (dirty_y1 >= fb_h - STATUS_H - 1) {
                    blit_rows(fb_fd, dirty_y0, fb_h - 1);
                } else {
                    blit_rows(fb_fd, dirty_y0, dirty_y1);
                    blit_rows(fb_fd, fb_h - STATUS_H, fb_h - 1);
                }
                dirty_y0 = 0;
                dirty_y1 = -1;
            } else {
                blit_rows(fb_fd, fb_h - STATUS_H, fb_h - 1);
            }

            restore_cursor_under(cur_x, cur_y);
            if (preview_count > 0) {
                restore_preview_line();
            }

            last_cx = cur_x;
            last_cy = cur_y;
            need_present = 0;
        } else {
            (void)usleep(10000UL);
        }
    }

    (void)close(fb_fd);
    if (mouse_fd >= 0) (void)close(mouse_fd);
    if (kbd_fd >= 0) (void)close(kbd_fd);
    free(canvas_slab0);
    free(canvas_slab1);

    /* Restore clean shell console */
    (void)write(1, "\x1b[2J\x1b[H\x1b[?25h", 13U);
    if (saved_ok) {
        printf("paint: saved %s (%dx%d 4-bit BMP, %u bytes)\n",
               out_path, fb_w, fb_h, (unsigned int)saved_bytes);
    }
    return 0;
}
