/* Desenho vetorial (supersampling 4x4) dos símbolos de cada monitor para a
 * faixa da barra de tarefas: CPU (chip quadrado), GPU (chip horizontal),
 * RAM (pente de memória), disco (cilindro alongado) e rede (setas ↑↓). */
#pragma once
#include "cylinder.h"
#include "mon.h"

/* Dimensões lógicas (em 96 DPI) de cada símbolo. */
static inline void symbol_base_size(MonIcon kind, int *w, int *h)
{
    switch (kind) {
    case MON_ICON_CPU:  *w = 16; *h = 16; break;
    case MON_ICON_GPU:  *w = 21; *h = 14; break;
    case MON_ICON_RAM:  *w = 20; *h = 14; break;
    case MON_ICON_DISK: *w = 12; *h = 16; break;
    case MON_ICON_NET:  *w = 16; *h = 16; break;
    default:            *w = 16; *h = 16; break;
    }
}

/* Ajusta o brilho da cor de destaque para ficar legível sobre a barra escura
 * ou clara, preservando o matiz de cada monitor. */
static inline RGBf symbol_tune_accent(COLORREF c, int light)
{
    RGBf col = rgbf(c);
    double lum = 0.2126 * col.r + 0.7152 * col.g + 0.0722 * col.b;
    if (!light) {
        if (lum < 0.50) {
            double t = (0.50 - lum) / (1.0 - lum);
            if (t > 0.50) t = 0.50;
            col = mix_rgb(col, rgbf(RGB(255, 255, 255)), t);
        }
    } else {
        if (lum > 0.36) {
            double k = 0.36 / lum;
            col.r *= k; col.g *= k; col.b *= k;
        }
    }
    return col;
}

static inline int sym_rect(double x, double y, double x0, double y0, double x1, double y1)
{
    return x >= x0 && x <= x1 && y >= y0 && y <= y1;
}

static inline int sym_rrect(double x, double y, double x0, double y0, double x1, double y1, double r)
{
    if (x < x0 || x > x1 || y < y0 || y > y1) return 0;
    if (r <= 0) return 1;
    double cx = x < x0 + r ? x0 + r : (x > x1 - r ? x1 - r : x);
    double cy = y < y0 + r ? y0 + r : (y > y1 - r ? y1 - r : y);
    double dx = x - cx, dy = y - cy;
    return dx * dx + dy * dy <= r * r;
}

/* Avalia um subpixel (x, y) em [0..w] x [0..h].
 * Devolve 0 = fora, 1 = traço principal, 2 = preenchimento suave interno. */
static inline int symbol_hit(MonIcon kind, double x, double y, double w, double h)
{
    double st = h / 12.5;
    if (st < 1.25) st = 1.25;

    switch (kind) {
    case MON_ICON_CPU: {
        double bx0 = w * 0.21, bx1 = w * 0.79;
        double by0 = h * 0.21, by1 = h * 0.79;
        double r = h * 0.08;
        if (sym_rrect(x, y, bx0, by0, bx1, by1, r)) {
            double ir = r - st * 0.5; if (ir < 0) ir = 0;
            if (!sym_rrect(x, y, bx0 + st, by0 + st, bx1 - st, by1 - st, ir)) return 1;
            if (sym_rrect(x, y, w * 0.37, h * 0.37, w * 0.63, h * 0.63, h * 0.04)) return 1;
            return 2;
        }
        double pw = st * 0.46;
        static const double pos[3] = { 0.33, 0.50, 0.67 };
        for (int i = 0; i < 3; i++) {
            double p = pos[i];
            if ((x >= w * 0.04 && x <= bx0 && fabs(y - p * h) <= pw) ||
                (x >= bx1 && x <= w * 0.96 && fabs(y - p * h) <= pw) ||
                (y >= h * 0.04 && y <= by0 && fabs(x - p * w) <= pw) ||
                (y >= by1 && y <= h * 0.96 && fabs(x - p * w) <= pw))
                return 1;
        }
        return 0;
    }

    case MON_ICON_GPU: {
        /* Chip mais alongado na horizontal, com pinos em cima/embaixo e núcleo largo. */
        double bx0 = w * 0.07, bx1 = w * 0.93;
        double by0 = h * 0.22, by1 = h * 0.78;
        double r = h * 0.10;
        if (sym_rrect(x, y, bx0, by0, bx1, by1, r)) {
            double ir = r - st * 0.5; if (ir < 0) ir = 0;
            if (!sym_rrect(x, y, bx0 + st, by0 + st, bx1 - st, by1 - st, ir)) return 1;
            if (sym_rrect(x, y, w * 0.22, h * 0.39, w * 0.78, h * 0.61, h * 0.05)) return 1;
            return 2;
        }
        double pw = st * 0.46;
        static const double pos[4] = { 0.22, 0.41, 0.59, 0.78 };
        for (int i = 0; i < 4; i++) {
            double px = pos[i] * w;
            if (fabs(x - px) <= pw &&
                ((y >= h * 0.04 && y <= by0) || (y >= by1 && y <= h * 0.96)))
                return 1;
        }
        return 0;
    }

    case MON_ICON_RAM: {
        /* Pente de memória horizontal com 3 chips internos e contatos com entalhe. */
        double bx0 = w * 0.04, bx1 = w * 0.96;
        double by0 = h * 0.16, by1 = h * 0.74;
        double r = h * 0.07;
        if (sym_rrect(x, y, bx0, by0, bx1, by1, r)) {
            double ir = r - st * 0.5; if (ir < 0) ir = 0;
            if (!sym_rrect(x, y, bx0 + st, by0 + st, bx1 - st, by1 - st, ir)) return 1;
            if (y >= h * 0.33 && y <= h * 0.57 &&
                ((x >= w * 0.16 && x <= w * 0.32) ||
                 (x >= w * 0.42 && x <= w * 0.58) ||
                 (x >= w * 0.68 && x <= w * 0.84)))
                return 1;
            return 2;
        }
        if (y >= by1 && y <= h * 0.95) {
            double pw = st * 0.48;
            static const double pos[4] = { 0.19, 0.35, 0.65, 0.81 };
            for (int i = 0; i < 4; i++) {
                if (fabs(x - pos[i] * w) <= pw) return 1;
            }
        }
        return 0;
    }

    case MON_ICON_DISK: {
        /* Cilindro vertical alongado de armazenamento com divisão de prato no meio. */
        double cx = w * 0.5;
        double rx = w * 0.43;
        double ry = h * 0.135;
        double yt = ry + 0.6;
        double yb = h - ry - 0.6;
        double irx = rx - st;
        double iry = ry - st * 0.7;
        double dx = fabs(x - cx);
        double oT = cyl_half_width(y, yt, rx, ry);
        double oB = cyl_half_width(y, yb, rx, ry);
        int body = y >= yt && y <= yb;
        if (!((body && dx <= rx) || dx <= oT || dx <= oB)) return 0;

        double iT = cyl_half_width(y, yt, irx, iry);
        double iB = cyl_half_width(y, yb, irx, iry);
        int inner = (body && dx <= irx) || dx <= iT || dx <= iB;
        int rim = dx <= oT && !(dx <= iT);
        if (!inner || rim) return 1;

        /* arco sutil do prato intermediário na metade do cilindro */
        double ym = (yt + yb) * 0.52;
        if (y >= ym) {
            double oM = cyl_half_width(y, ym, rx, ry);
            double iM = cyl_half_width(y, ym, irx, iry);
            if (dx <= oM && !(dx <= iM)) return 1;
        }
        return 2;
    }

    case MON_ICON_NET: {
        /* Setas opostas ↑↓ */
        double sw = st * 0.58;
        /* Seta para cima (esquerda) */
        double cx1 = w * 0.28;
        if (y >= h * 0.10 && y <= h * 0.43) {
            double frac = (y - h * 0.10) / (h * 0.33);
            if (fabs(x - cx1) <= w * 0.20 * frac) return 1;
        }
        if (y >= h * 0.38 && y <= h * 0.88 && fabs(x - cx1) <= sw) return 1;

        /* Seta para baixo (direita) */
        double cx2 = w * 0.72;
        if (y >= h * 0.57 && y <= h * 0.90) {
            double frac = (h * 0.90 - y) / (h * 0.33);
            if (fabs(x - cx2) <= w * 0.20 * frac) return 1;
        }
        if (y >= h * 0.12 && y <= h * 0.62 && fabs(x - cx2) <= sw) return 1;
        return 0;
    }

    default:
        return 0;
    }
}

/* Compõe o símbolo em dst (pré-multiplicado BGRA, stride = dstW) na posição (ox, oy). */
static inline void draw_symbol_over(DWORD *dst, int dstW, int dstH,
                                    int ox, int oy, int iw, int ih,
                                    MonIcon kind, COLORREF accCol, int light)
{
    RGBf col = symbol_tune_accent(accCol, light);
    enum { SS = 4 };
    const double invSS = 1.0 / (SS * SS);

    for (int y = 0; y < ih; y++) {
        int dy = oy + y;
        if (dy < 0 || dy >= dstH) continue;
        for (int x = 0; x < iw; x++) {
            int dx = ox + x;
            if (dx < 0 || dx >= dstW) continue;
            double aa = 0;
            for (int sy = 0; sy < SS; sy++) {
                double py = y + (sy + 0.5) / SS;
                for (int sx = 0; sx < SS; sx++) {
                    double px = x + (sx + 0.5) / SS;
                    int hit = symbol_hit(kind, px, py, (double)iw, (double)ih);
                    if (hit == 1) aa += 1.0;
                    else if (hit == 2) aa += 0.18;
                }
            }
            if (aa <= 0) continue;
            double sa = aa * invSS;
            double sr = col.r * sa, sg = col.g * sa, sb = col.b * sa;

            DWORD dp = dst[dy * dstW + dx];
            double da = ((dp >> 24) & 0xFF) / 255.0;
            double dr = ((dp >> 16) & 0xFF) / 255.0;
            double dg = ((dp >> 8)  & 0xFF) / 255.0;
            double db = (dp         & 0xFF) / 255.0;

            double oa = sa + da * (1.0 - sa);
            double or_ = sr + dr * (1.0 - sa);
            double og_ = sg + dg * (1.0 - sa);
            double ob_ = sb + db * (1.0 - sa);
            if (oa > 1.0) oa = 1.0;
            if (or_ > oa) or_ = oa;
            if (og_ > oa) og_ = oa;
            if (ob_ > oa) ob_ = oa;

            dst[dy * dstW + dx] = ((DWORD)(oa * 255.0 + 0.5) << 24) |
                                  ((DWORD)(or_ * 255.0 + 0.5) << 16) |
                                  ((DWORD)(og_ * 255.0 + 0.5) << 8) |
                                  (DWORD)(ob_ * 255.0 + 0.5);
        }
    }
}
