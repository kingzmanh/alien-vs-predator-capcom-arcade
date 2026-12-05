/* CPS2 picture: three scrolling tile layers + sprites with per-sprite priority.
   Drawn into a 512x256 pen buffer in board coordinates (visible part is
   x 64..447, y 16..239), then converted through the palette. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "cps2.h"
#include "video.h"

u32 cps2_fb[SCR_W * SCR_H];
static u8 *gfx;                 /* one byte per pixel; 16 pixels per 8 ROM bytes */
static u32 gfx_units;           /* number of 16-pixel rows */
static u32 pal[0xc00];
static u16 pen[256][512];
static u8 pri[256][512];
static u16 obj[0x1000];         /* sprite list latched at vblank */
static u32 pri_ctrl;
static int drawn_to = 16;       /* next line to draw */

#define GFXRAM(off) BS16(*(u16 *)(m68k_mem + 0x900000 + ((off) & 0x3fffe)))

int video_init(const char *romdir)
{
    char p[600]; snprintf(p, sizeof p, "%s/gfx.bin", romdir);
    FILE *f = fopen(p, "rb");
    if (!f) { fprintf(stderr, "missing %s\n", p); return -1; }
    u8 *raw = calloc(1, 0x1000000);
    fread(raw, 1, 0x1000000, f); fclose(f);
    gfx_units = 0x1000000 / 8;
    gfx = malloc(gfx_units * 16);
    for (u32 u = 0; u < gfx_units; u++) {
        const u8 *b = raw + u * 8; u8 *o = gfx + u * 16;
        for (int h = 0; h < 2; h++, b += 4)
            for (int x = 0; x < 8; x++) {
                int s = 7 - x;
                *o++ = (((b[3] >> s) & 1) << 3) | (((b[2] >> s) & 1) << 2) | (((b[1] >> s) & 1) << 1) | ((b[0] >> s) & 1);
            }
    }
    free(raw);
    return 0;
}

void video_build_palette(void)
{
    u32 base = (cps_a[0x0a / 2] * 256) & ~0x3ff;
    u32 ctrl = cps_b[0x30 / 2];
    u32 off = base, copied = 0;
    for (int page = 0; page < 6; page++) {
        if (ctrl & (1 << page)) {
            for (int i = 0; i < 0x200; i++, off += 2) {
                u32 c = GFXRAM(off);
                int bright = 0x0f + ((c >> 12) << 1);
                int r = ((c >> 8) & 15) * 0x11 * bright / 0x2d;
                int g = ((c >> 4) & 15) * 0x11 * bright / 0x2d;
                int b = (c & 15) * 0x11 * bright / 0x2d;
                pal[0x200 * page + i] = (r << 16) | (g << 8) | b;
            }
            copied = 1;
        } else if (copied)
            off += 0x400;
    }
}

/* ---- tile layers ---- */
static void draw_layer(int layer, int y0, int y1, int primask)
{
    u32 videoctl = cps_a[0x22 / 2];
    u32 base = ((cps_a[1 + layer] * 256) & ~0x3fff) & 0x3ffff;
    int scrollx = cps_a[(0x0c + layer * 4) / 2], scrolly = cps_a[(0x0e + layer * 4) / 2];
    int shift = 3 + layer, size = 1 << shift, mapmask = (64 << shift) - 1;
    int rowscroll = layer == 1 && (videoctl & 1);
    u32 otherbase = ((cps_a[0x08 / 2] * 256) & ~0x7ff) & 0x3ffff;
    int otheroffs = cps_a[0x20 / 2];
    int colbase = 0x200 + 0x200 * layer;
    for (int y = y0; y < y1; y++) {
        int sx = scrollx;
        if (rowscroll) sx += GFXRAM(otherbase + 2 * ((y + otheroffs) & 0x3ff));
        int ty = (y + scrolly) & mapmask, row = ty >> shift, iny = ty & (size - 1);
        const u8 *src = NULL; int color = 0, flipx = 0, lastcol = -1;
        for (int x = 64; x < 448; x++) {
            int tx = (x + sx) & mapmask, col = tx >> shift, inx = tx & (size - 1);
            if (col != lastcol) {
                lastcol = col;
                u32 idx;
                if (layer == 0) idx = (row & 0x1f) + ((col & 0x3f) << 5) + ((row & 0x20) << 6);
                else if (layer == 1) idx = (row & 0x0f) + ((col & 0x3f) << 4) + ((row & 0x30) << 6);
                else idx = (row & 0x07) + ((col & 0x3f) << 3) + ((row & 0x38) << 6);
                u32 code = GFXRAM(base + idx * 4), attr = GFXRAM(base + idx * 4 + 2);
                int yy = (attr & 0x40) ? size - 1 - iny : iny;
                flipx = attr & 0x20; color = colbase + ((attr & 0x1f) << 4);
                u32 unit;
                if (layer == 0) { unit = (0x20000 + (code & 0x1ffff)) * 8 + yy; src = gfx + (size_t)unit * 16 + ((idx & 0x20) ? 8 : 0); }
                else if (layer == 1) { unit = (0x10000 + (code & 0xffff)) * 16 + yy; src = gfx + (size_t)unit * 16; }
                else { unit = (0x4000 + (code & 0x3fff)) * 64 + yy * 2; src = gfx + (size_t)unit * 16; }
            }
            int p = src[flipx ? size - 1 - inx : inx];
            if (p != 15) { pen[y][x] = color + p; pri[y][x] |= primask; }
        }
    }
}

/* ---- sprites ---- */
static void draw_sprite_tile(u32 code, int color, int flipx, int flipy, int sx, int sy, u32 pmask, int y0, int y1)
{
    const u8 *t = gfx + (size_t)((code & 0x1ffff) * 16) * 16;
    for (int yy = 0; yy < 16; yy++) {
        int y = sy + yy;
        if (y < y0 || y >= y1) continue;
        const u8 *row = t + (flipy ? 15 - yy : yy) * 16;
        for (int xx = 0; xx < 16; xx++) {
            int x = sx + xx;
            if (x < 64 || x >= 448) continue;
            int p = row[flipx ? 15 - xx : xx];
            if (p == 15) continue;
            u32 pv = pri[y][x];
            if (!((1u << (pv & 31)) & pmask)) pen[y][x] = color + p;
            pri[y][x] = 31;
        }
    }
}

static void draw_sprites(const u32 *primasks, int y0, int y1)
{
    int last = 0x1000 - 4;
    for (int o = 0; o < 0x1000; o += 4)
        if (obj[o + 1] >= 0x8000 || obj[o + 3] >= 0xff00) { last = o - 4; break; }
    int xoffs = 64 - cps2_output[4], yoffs = 16 - cps2_output[5];
    for (int i = last; i >= 0; i -= 4) {
        int x = obj[i], y = obj[i + 1];
        int priority = (x >> 13) & 7;
        u32 code = obj[i + 2] + ((y & 0x6000) << 3);
        int colour = obj[i + 3], col = (colour & 0x1f) << 4;
        int flipx = (colour >> 5) & 1, flipy = (colour >> 6) & 1;
        if (colour & 0x80) { x += cps2_output[4]; y += cps2_output[5]; }
        u32 pm = primasks[priority] | 0x80000000u;
        int nx = ((colour >> 8) & 15) + 1, ny = ((colour >> 12) & 15) + 1;
        if (!(colour & 0xff00)) {
            draw_sprite_tile(code, col, flipx, flipy, (x + xoffs) & 0x3ff, (y + yoffs) & 0x3ff, pm, y0, y1);
            continue;
        }
        for (int nys = 0; nys < ny; nys++) {
            int sy = (y + nys * 16 + yoffs) & 0x3ff;
            if (sy + 16 <= y0 || sy >= y1) continue;
            for (int nxs = 0; nxs < nx; nxs++) {
                int sx = (x + nxs * 16 + xoffs) & 0x3ff;
                u32 c;
                if (flipy) c = flipx ? code + (nx - 1) - nxs + 0x10 * (ny - 1 - nys) : code + nxs + 0x10 * (ny - 1 - nys);
                else c = flipx ? code + (nx - 1) - nxs + 0x10 * nys : (code & ~0xf) + ((code + nxs) & 0xf) + 0x10 * nys;
                draw_sprite_tile(c, col, flipx, flipy, sx, sy, pm, y0, y1);
            }
        }
    }
}

static void draw_lines(int y0, int y1)
{
    if (y0 < 16) y0 = 16;
    if (y1 > 240) y1 = 240;
    if (y0 >= y1) return;
    u32 layerctl = cps_b[0x26 / 2], videoctl = cps_a[0x22 / 2];
    int l0 = (layerctl >> 6) & 3, l1 = (layerctl >> 8) & 3, l2 = (layerctl >> 10) & 3, l3 = (layerctl >> 12) & 3;
    int l0pri = (pri_ctrl >> (4 * l0)) & 15, l1pri = (pri_ctrl >> (4 * l1)) & 15;
    int l2pri = (pri_ctrl >> (4 * l2)) & 15, l3pri = (pri_ctrl >> (4 * l3)) & 15;
    /* the board has no separate CPS1 sprite layer: drop it from the order */
    if (l0 == 0) { l0 = l1; l1 = 0; l0pri = l1pri; }
    if (l1 == 0) { l1 = l2; l2 = 0; l1pri = l2pri; }
    if (l2 == 0) { l2 = l3; l3 = 0; l2pri = l3pri; }
    u32 primasks[8], mask0 = 0xaa, mask1 = 0xcc;
    if (l0pri > l1pri) mask0 &= ~0x88;
    if (l0pri > l2pri) mask0 &= ~0xa0;
    if (l1pri > l2pri) mask1 &= ~0xc0;
    primasks[0] = 0xff;
    for (int i = 1; i < 8; i++) {
        if (i <= l0pri && i <= l1pri && i <= l2pri) { primasks[i] = 0xfe; continue; }
        primasks[i] = 0;
        if (i <= l0pri) primasks[i] |= mask0;
        if (i <= l1pri) primasks[i] |= mask1;
        if (i <= l2pri) primasks[i] |= 0xf0;
    }
    for (int y = y0; y < y1; y++) {
        for (int x = 64; x < 448; x++) pen[y][x] = 0xbff;
        memset(pri[y] + 64, 0, 384);
    }
    int en[4];
    en[1] = layerctl & 0x02;
    en[2] = (layerctl & 0x04) && (videoctl & 4);
    en[3] = (layerctl & 0x08) && (videoctl & 8);
    int order[3] = { l0, l1, l2 };
    for (int k = 0; k < 3; k++)
        if (order[k] >= 1 && en[order[k]]) draw_layer(order[k] - 1, y0, y1, 1 << k);
    draw_sprites(primasks, y0, y1);
    for (int y = y0; y < y1; y++) {
        u32 *d = cps2_fb + (y - 16) * SCR_W;
        for (int x = 0; x < SCR_W; x++) d[x] = pal[pen[y][x + 64]];
    }
}

void video_partial(int line)
{
    if (line > drawn_to) { draw_lines(drawn_to, line); drawn_to = line; }
}

void video_vblank(void)
{
    /* a frame with no mid-screen register changes is drawn in one go with the new sprite list */
    if (drawn_to <= 16) {
        pri_ctrl = cps2_output[2];
        memcpy(obj, cps2_objram[cps2_objbank], sizeof obj);
        draw_lines(16, 240);
    } else {
        draw_lines(drawn_to, 240);
        pri_ctrl = cps2_output[2];
        memcpy(obj, cps2_objram[cps2_objbank], sizeof obj);
    }
    drawn_to = 16;
}
