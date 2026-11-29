/* SPDX-License-Identifier: CC0-1.0 */
/*
 * Public Domain (CC0 1.0 Universal)
 * Oksinix - Ring-3 Dynamic Framebuffer (/dev/fb0) & Mouse (/dev/mouse) Paint Demo
 *
 * Built with Oksinix cc.elf and linked against user/libc.a.
 * Queries /dev/fb0 dimensions dynamically via FBIOGET_VSCREENINFO and allocates
 * canvas/display buffers at runtime.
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

#define TOOLBAR_H   28
#define STATUS_H    16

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

/* Dynamic framebuffer dimensions and buffers queried from /dev/fb0 */
static int      fb_w = 0;
static int      fb_h = 0;
static size_t   fb_size = 0U;
static int      canvas_y0 = TOOLBAR_H;
static int      canvas_y1 = 0;
static uint8_t *canvas_fb = NULL;
static uint8_t *display_fb = NULL;

static void put_px(uint8_t *fb, int x, int y, uint8_t col)
{
    if (x >= 0 && x < fb_w && y >= 0 && y < fb_h) {
        fb[y * fb_w + x] = col;
    }
}

static void put_canvas_px(uint8_t *fb, int x, int y, uint8_t col, int thick)
{
    int dy, dx;
    int r = (thick > 1) ? 1 : 0;
    for (dy = -r; dy <= r; dy++) {
        for (dx = -r; dx <= r; dx++) {
            int px = x + dx;
            int py = y + dy;
            if (px >= 0 && px < fb_w && py >= canvas_y0 && py <= canvas_y1) {
                fb[py * fb_w + px] = col;
            }
        }
    }
}

static void fill_rect(uint8_t *fb, int x, int y, int w, int h, uint8_t col)
{
    int j;
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x + w > fb_w) w = fb_w - x;
    if (y + h > fb_h) h = fb_h - y;
    if (w <= 0 || h <= 0) return;
    for (j = 0; j < h; j++) {
        memset(&fb[(y + j) * fb_w + x], (int)col, (size_t)w);
    }
}

static void draw_rect(uint8_t *fb, int x, int y, int w, int h, uint8_t col)
{
    int i;
    for (i = 0; i < w; i++) {
        put_px(fb, x + i, y, col);
        put_px(fb, x + i, y + h - 1, col);
    }
    for (i = 0; i < h; i++) {
        put_px(fb, x, y + i, col);
        put_px(fb, x + w - 1, y + i, col);
    }
}

/* Bresenham integer line rasterizer clipped to the canvas region */
static void draw_line_canvas(uint8_t *fb, int x0, int y0, int x1, int y1, uint8_t col, int thick)
{
    int dx = (x1 > x0) ? (x1 - x0) : (x0 - x1);
    int dy = (y1 > y0) ? (y1 - y0) : (y0 - y1);
    int sx = (x0 < x1) ? 1 : -1;
    int sy = (y0 < y1) ? 1 : -1;
    int err = dx - dy;

    for (;;) {
        put_canvas_px(fb, x0, y0, col, thick);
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

static void draw_char(uint8_t *fb, int x, int y, char ch, uint8_t fg)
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
                        put_px(fb, x + col, y + row, fg);
                    }
                }
            }
            return;
        }
    }
}

static void draw_text(uint8_t *fb, int x, int y, const char *s, uint8_t fg)
{
    while (*s != '\0') {
        draw_char(fb, x, y, *s, fg);
        x += 6;
        s++;
    }
}

static void draw_button(uint8_t *fb, int x, int y, int w, int h,
                        const char *label, uint8_t bg, uint8_t fg, int active)
{
    fill_rect(fb, x, y, w, h, bg);
    draw_rect(fb, x, y, w, h, active ? COL_YELLOW : COL_WHITE);
    draw_text(fb, x + 5, y + 6, label, fg);
}

static void draw_ui(uint8_t *fb, uint8_t active_col, int line_mode, int brush_sz,
                    int mx, int my, const char *status_msg)
{
    int c;
    char info[128];

    /* Top toolbar background */
    fill_rect(fb, 0, 0, fb_w, TOOLBAR_H, COL_DARK_GRAY);
    fill_rect(fb, 0, TOOLBAR_H - 1, fb_w, 1, COL_BLACK);

    /* 16 color swatches: x = 4 + c * 20, width 18, height 20 */
    for (c = 0; c < 16; c++) {
        int sx = 4 + c * 20;
        fill_rect(fb, sx, 4, 18, 20, (uint8_t)c);
        if ((uint8_t)c == active_col) {
            draw_rect(fb, sx, 4, 18, 20, (c == COL_YELLOW || c == COL_WHITE) ? COL_RED : COL_YELLOW);
            draw_rect(fb, sx + 1, 5, 16, 18, COL_WHITE);
        } else {
            draw_rect(fb, sx, 4, 18, 20, COL_BLACK);
        }
    }

    /* Tool buttons */
    draw_button(fb, 332, 4, 52, 20, line_mode ? "LINE" : "FREE",
                line_mode ? COL_BLUE : COL_LIGHT_GRAY,
                line_mode ? COL_WHITE : COL_BLACK, line_mode);
    draw_button(fb, 390, 4, 40, 20, (brush_sz > 1) ? "3PX" : "1PX",
                COL_LIGHT_GRAY, COL_BLACK, brush_sz > 1);
    draw_button(fb, 436, 4, 44, 20, "CLR", COL_BROWN, COL_WHITE, 0);
    draw_button(fb, 486, 4, 52, 20, "SAVE", COL_GREEN, COL_WHITE, 0);
    draw_button(fb, 544, 4, 52, 20, "QUIT", COL_RED, COL_WHITE, 0);

    /* Bottom status bar */
    fill_rect(fb, 0, fb_h - STATUS_H, fb_w, STATUS_H, COL_BLUE);
    fill_rect(fb, 0, fb_h - STATUS_H, fb_w, 1, COL_WHITE);
    sprintf(info, "%dx%d POS:(%3d,%3d) COL:%2u %s %s",
            fb_w, fb_h, mx, my, (unsigned int)active_col,
            line_mode ? "LINE" : "FREE",
            status_msg);
    draw_text(fb, 6, fb_h - STATUS_H + 5, info, COL_WHITE);
}

static void draw_cursor(uint8_t *fb, int x, int y, uint8_t buttons)
{
    static const char *const arrow[12] = {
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
    for (r = 0; r < 12; r++) {
        for (c = 0; c < 8; c++) {
            char ch = arrow[r][c];
            if (ch == 'X') {
                put_px(fb, x + c, y + r, COL_BLACK);
            } else if (ch == 'O') {
                put_px(fb, x + c, y + r, fill);
            }
        }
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
static int save_bmp(const char *path, const uint8_t *fb, uint32_t *out_bytes)
{
    FILE *fp;
    uint8_t hdr[14 + 40 + 64];
    uint8_t *row_buf;
    int y, x, i;
    uint32_t row_stride = (uint32_t)((((fb_w + 1) / 2) + 3) & ~3);
    uint32_t img_size = row_stride * (uint32_t)fb_h;
    uint32_t file_size = 118U + img_size;

    row_buf = (uint8_t *)malloc((size_t)row_stride);
    if (row_buf == NULL) {
        return -1;
    }

    fp = fopen(path, "wb");
    if (fp == NULL) {
        free(row_buf);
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
        free(row_buf);
        return -1;
    }

    /* BMP pixel rows are stored bottom-up, 2 pixels per byte (high nibble first) */
    for (y = fb_h - 1; y >= 0; y--) {
        const uint8_t *src = &fb[y * fb_w];
        memset(row_buf, 0, (size_t)row_stride);
        for (x = 0; x < fb_w; x += 2) {
            uint8_t hi = (uint8_t)(src[x] & 0x0FU);
            uint8_t lo = (x + 1 < fb_w) ? (uint8_t)(src[x + 1] & 0x0FU) : 0U;
            row_buf[x >> 1] = (uint8_t)((hi << 4) | lo);
        }
        if (fwrite(row_buf, 1U, (size_t)row_stride, fp) != (size_t)row_stride) {
            fclose(fp);
            free(row_buf);
            return -1;
        }
    }

    free(row_buf);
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
    fill_rect(canvas_fb, 0, canvas_y0, fb_w, canvas_y1 - canvas_y0 + 1, COL_WHITE);
}

static void present_fb(int fb_fd, uint8_t active_col, int line_mode, int brush_sz,
                       int mx, int my, uint8_t buttons,
                       int preview_active, int px0, int py0, int px1, int py1,
                       const char *status_msg)
{
    memcpy(display_fb, canvas_fb, fb_size);
    if (preview_active) {
        draw_line_canvas(display_fb, px0, py0, px1, py1, active_col, brush_sz);
    }
    draw_ui(display_fb, active_col, line_mode, brush_sz, mx, my, status_msg);
    draw_cursor(display_fb, mx, my, buttons);
    (void)lseek(fb_fd, 0L, SEEK_SET);
    (void)write(fb_fd, display_fb, fb_size);
}

static void log_serial(const char *msg)
{
    int sfd = open("/dev/ttyS0", O_WRONLY);
    if (sfd >= 0) {
        (void)write(sfd, msg, strlen(msg));
        (void)close(sfd);
    }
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
    int dirty = 1;

    struct ok_mouse_state ms;
    int prev_x;
    int prev_y;
    uint8_t prev_btn = 0U;

    int drawing_free = 0;
    int drawing_line = 0;
    int line_x0 = 0, line_y0 = 0;

    char status_msg[48];

    if (argc >= 2 && argv[1][0] != '\0') {
        out_path = argv[1];
    }

    fb_fd = open("/dev/fb0", O_RDWR);
    if (fb_fd < 0) {
        printf("paint: cannot open /dev/fb0\n");
        return 1;
    }

    memset(&vinfo, 0, sizeof(vinfo));
    if (ioctl(fb_fd, FBIOGET_VSCREENINFO, &vinfo) == 0 &&
        vinfo.xres >= 320U && vinfo.yres >= 200U) {
        fb_w = (int)vinfo.xres;
        fb_h = (int)vinfo.yres;
    } else {
        fb_w = 640;
        fb_h = 480;
    }
    fb_size = (size_t)fb_w * (size_t)fb_h;
    canvas_y0 = TOOLBAR_H;
    canvas_y1 = fb_h - STATUS_H - 1;

    canvas_fb = (uint8_t *)malloc(fb_size);
    display_fb = (uint8_t *)malloc(fb_size);
    if (canvas_fb == NULL || display_fb == NULL) {
        printf("paint: out of memory for %dx%d framebuffer\n", fb_w, fb_h);
        free(canvas_fb);
        free(display_fb);
        (void)close(fb_fd);
        return 1;
    }

    mouse_fd = open("/dev/mouse", O_RDONLY);
    kbd_fd = open("/dev/kbd", O_RDONLY);

    memset(&ms, 0, sizeof(ms));
    ms.x = fb_w / 2;
    ms.y = fb_h / 2;
    prev_x = ms.x;
    prev_y = ms.y;
    clear_canvas();
    sprintf(status_msg, "L:DRAW R:LINE S:SAVE Q:QUIT");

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
                    /* Toolbar click */
                    if (cur_x >= 4 && cur_x < 4 + 16 * 20) {
                        active_col = (uint8_t)((cur_x - 4) / 20);
                        sprintf(status_msg, "COLOR %u SELECTED", (unsigned int)active_col);
                    } else if (cur_x >= 332 && cur_x < 384) {
                        line_mode = !line_mode;
                        sprintf(status_msg, line_mode ? "MODE: STRAIGHT LINE" : "MODE: FREEHAND");
                    } else if (cur_x >= 390 && cur_x < 430) {
                        brush_sz = (brush_sz == 1) ? 3 : 1;
                        sprintf(status_msg, "BRUSH: %dPX", brush_sz);
                    } else if (cur_x >= 436 && cur_x < 480) {
                        clear_canvas();
                        sprintf(status_msg, "CANVAS CLEARED");
                    } else if (cur_x >= 486 && cur_x < 538) {
                        draw_ui(canvas_fb, active_col, line_mode, brush_sz, cur_x, cur_y, "SAVED");
                        if (save_bmp(out_path, canvas_fb, &saved_bytes) == 0) {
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
                        draw_line_canvas(canvas_fb, cur_x, cur_y, cur_x, cur_y, active_col, brush_sz);
                    }
                }
            } else if (left_now && left_was) {
                if (drawing_free) {
                    draw_line_canvas(canvas_fb, prev_x, prev_y, cur_x, cur_y, active_col, brush_sz);
                }
            } else if (!left_now && left_was) {
                if (drawing_free) {
                    drawing_free = 0;
                }
                if (drawing_line && !right_now) {
                    draw_line_canvas(canvas_fb, line_x0, line_y0, cur_x, cur_y, active_col, brush_sz);
                    drawing_line = 0;
                }
            }

            /* Right button always draws a rubber-band straight line */
            if (right_now && !right_was && cur_y >= canvas_y0 && cur_y <= canvas_y1) {
                drawing_line = 1;
                line_x0 = cur_x;
                line_y0 = cur_y;
            } else if (!right_now && right_was && drawing_line) {
                draw_line_canvas(canvas_fb, line_x0, line_y0, cur_x, cur_y, active_col, brush_sz);
                drawing_line = 0;
            }

            prev_x = cur_x;
            prev_y = cur_y;
            prev_btn = cur_btn;
            dirty = 1;
        }

        /* Poll keyboard shortcuts */
        for (;;) {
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
                dirty = 1;
            } else if (key == 'l' || key == 'L') {
                line_mode = !line_mode;
                sprintf(status_msg, line_mode ? "MODE: STRAIGHT LINE" : "MODE: FREEHAND");
                dirty = 1;
            } else if (key == '1') {
                brush_sz = 1;
                sprintf(status_msg, "BRUSH: 1PX");
                dirty = 1;
            } else if (key == '3') {
                brush_sz = 3;
                sprintf(status_msg, "BRUSH: 3PX");
                dirty = 1;
            } else if (key == 's' || key == 'S') {
                draw_ui(canvas_fb, active_col, line_mode, brush_sz, cur_x, cur_y, "SAVED");
                if (save_bmp(out_path, canvas_fb, &saved_bytes) == 0) {
                    saved_ok = 1;
                    sprintf(status_msg, "SAVED %s", out_path);
                    log_serial("[PAINT] Saved BMP successfully\n");
                } else {
                    sprintf(status_msg, "SAVE FAILED!");
                }
                dirty = 1;
            }
        }

        if (dirty && running) {
            present_fb(fb_fd, active_col, line_mode, brush_sz,
                       cur_x, cur_y, cur_btn,
                       drawing_line, line_x0, line_y0, cur_x, cur_y,
                       status_msg);
            dirty = 0;
        } else {
            (void)usleep(10000UL);
        }
    }

    (void)close(fb_fd);
    if (mouse_fd >= 0) (void)close(mouse_fd);
    if (kbd_fd >= 0) (void)close(kbd_fd);
    free(canvas_fb);
    free(display_fb);

    /* Restore clean shell console */
    (void)write(1, "\x1b[2J\x1b[H\x1b[?25h", 13U);
    if (saved_ok) {
        printf("paint: saved %s (%dx%d 4-bit BMP, %u bytes)\n",
               out_path, fb_w, fb_h, (unsigned int)saved_bytes);
    }
    return 0;
}
