/* Desenho do cilindro de uso em ARGB (usado pelo ícone da bandeja e pelo
 * gerador dos .ico embutidos nos executáveis). */
#pragma once
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <math.h>
#include <string.h>

typedef struct { double r, g, b; } RGBf;

static inline RGBf rgbf(COLORREF c)
{
    RGBf o = { GetRValue(c) / 255.0, GetGValue(c) / 255.0, GetBValue(c) / 255.0 };
    return o;
}

static inline RGBf mix_rgb(RGBf a, RGBf b, double t)
{
    RGBf o = { a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t };
    return o;
}

/* Meia largura, na altura y, da elipse de centro (cx, cy) e raios rx, ry: o
 * ponto (x, y) está dentro dela se |x - cx| <= meia largura. Negativa se a
 * linha não corta a elipse. */
static inline double cyl_half_width(double y, double cy, double rx, double ry)
{
    if (rx <= 0 || ry <= 0) return -1;
    double dy = (y - cy) / ry, k = 1.0 - dy * dy;
    return k < 0 ? -1 : rx * sqrt(k);
}

/* Desenha o cilindro cheio até u (0..1) em px (s*s, BGRA / 0xAARRGGBB). */
static inline void draw_cylinder(int s, double u, COLORREF fgCol, COLORREF accCol, DWORD *px)
{
    RGBf fg  = rgbf(fgCol);
    RGBf acc = rgbf(accCol);
    RGBf top = mix_rgb(acc, rgbf(RGB(255, 255, 255)), 0.35);
    memset(px, 0, (size_t)s * s * sizeof *px);

    double cx  = s / 2.0;
    double rx  = s * 0.32;
    double ry  = s * 0.15;
    double yt  = ry + 0.6;
    double yb  = s - ry - 0.6;
    double t   = s / 16.0 < 1 ? 1 : s / 16.0;   /* espessura do traço */
    double irx = rx - t, iry = ry - t * 0.75;
    double lvl = yb - (yb - yt) * u;            /* altura do líquido */
    enum { SS = 4 };                            /* supersampling SS x SS */
    int x0 = (int)floor(cx - rx), x1 = (int)ceil(cx + rx);   /* colunas que o cilindro alcança */
    if (x0 < 0) x0 = 0;
    if (x1 > s) x1 = s;

    for (int y = 0; y < s; y++) {
        /* Cilindro = retângulo [cx-rx, cx+rx] x [yt, yb] + elipses da tampa e do
         * fundo. Por linha de subamostra, a meia largura de cada elipse. */
        double Y[SS], oT[SS], oB[SS], iT[SS], iB[SS], lv[SS];
        int body[SS];
        for (int sy = 0; sy < SS; sy++) {
            Y[sy]    = y + (sy + 0.5) / SS;
            body[sy] = Y[sy] >= yt && Y[sy] <= yb;
            oT[sy]   = cyl_half_width(Y[sy], yt, rx, ry);     /* tampa, borda de fora */
            oB[sy]   = cyl_half_width(Y[sy], yb, rx, ry);     /* fundo, borda de fora */
            iT[sy]   = cyl_half_width(Y[sy], yt, irx, iry);   /* tampa, borda de dentro */
            iB[sy]   = cyl_half_width(Y[sy], yb, irx, iry);   /* fundo, borda de dentro */
            lv[sy]   = cyl_half_width(Y[sy], lvl, irx, iry);  /* superfície do líquido */
        }
        for (int x = x0; x < x1; x++) {
            double ar = 0, ag = 0, ab = 0, aa = 0;
            for (int sy = 0; sy < SS; sy++)
                for (int sx = 0; sx < SS; sx++) {
                    double dx = fabs(x + (sx + 0.5) / SS - cx);
                    if (!((body[sy] && dx <= rx) || dx <= oT[sy] || dx <= oB[sy])) continue;
                    RGBf c; double a;
                    int inner = (body[sy] && dx <= irx) || dx <= iT[sy] || dx <= iB[sy];
                    int rim = dx <= oT[sy] && !(dx <= iT[sy]);
                    if (!inner || rim) { c = fg; a = 1.0; }
                    else if (u > 0 && dx <= lv[sy]) { c = top; a = 1.0; }
                    else if (u > 0 && Y[sy] >= lvl) { c = acc; a = 1.0; }
                    else { c = fg; a = 0.14; }
                    ar += c.r * a; ag += c.g * a; ab += c.b * a; aa += a;
                }
            if (aa <= 0) continue;
            double A = aa / (SS * SS);
            px[y * s + x] = ((DWORD)(A * 255 + 0.5) << 24) |
                            ((DWORD)(ar / aa * 255 + 0.5) << 16) |
                            ((DWORD)(ag / aa * 255 + 0.5) << 8) |
                            (DWORD)(ab / aa * 255 + 0.5);
        }
    }
}
