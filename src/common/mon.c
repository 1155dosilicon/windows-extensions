/* Núcleo compartilhado: ícone de cilindro na bandeja, tooltip, popup de
 * detalhes, menu de opções e preferências (registro HKCU). */
#include "mon.h"
#include <shellapi.h>
#include <dwmapi.h>
#include <windowsx.h>
#include <stdarg.h>
#include <stdio.h>
#include <wchar.h>
#include <math.h>

#define WM_TRAY        (WM_APP + 1)
#define TIMER_SAMPLE   1
#define TIMER_RETRY    2
#define RETRY_MS       10000

#define CMD_DETAILS    100
#define CMD_TASKMGR    101
#define CMD_AUTOSTART  102
#define CMD_EXIT       103
#define CMD_MODE_CYL   110
#define CMD_MODE_PCT   111
#define CMD_IVAL_BASE  200   /* 200 + segundos */

/* ------------------------------------------------------------------ util */

void field_set(Field *f, int ok, double v)
{
    if (ok) { f->v = v; f->seen_ok = 1; f->fails = 0; }
    else if (f->fails < 1000) f->fails++;
}
int field_ok(const Field *f) { return f->seen_ok && f->fails < 3; }
const wchar_t *field_missing(const Field *f) { return f->seen_ok ? L"\x2014" : L"N/A"; }

void appendf(wchar_t *buf, size_t cap, const wchar_t *fmt, ...)
{
    size_t n = wcslen(buf);
    if (n + 1 >= cap) return;
    va_list ap;
    va_start(ap, fmt);
    _vsnwprintf_s(buf + n, cap - n, _TRUNCATE, fmt, ap);
    va_end(ap);
}

void fmt_bytes(wchar_t *out, size_t cap, double b)
{
    static const wchar_t *u[] = { L"B", L"KiB", L"MiB", L"GiB", L"TiB" };
    int i = 0;
    while (b >= 1024.0 && i < 4) { b /= 1024.0; i++; }
    if (i >= 3)       _snwprintf_s(out, cap, _TRUNCATE, L"%.1f%s", b, u[i]);
    else              _snwprintf_s(out, cap, _TRUNCATE, L"%.0f%s", b, u[i]);
}

void fmt_field(wchar_t *out, size_t cap, const Field *f, const wchar_t *fmt)
{
    if (field_ok(f)) _snwprintf_s(out, cap, _TRUNCATE, fmt, f->v);
    else             wcsncpy_s(out, cap, field_missing(f), _TRUNCATE);
}

/* ------------------------------------------------------------- estado */

static const MonDesc *D;
static HINSTANCE      g_hi;
static HWND           g_wnd, g_popup;
static UINT           g_msgTaskbarCreated;
static NOTIFYICONDATAW g_nid;
static HICON          g_icon;
static int            g_ready;
static int            g_tried;          /* init() já rodou ao menos uma vez */
static LARGE_INTEGER  g_qpf, g_last;
static MonState       g_st;
static DWORD          g_popupClosedAt;

static DWORD g_interval = 1;   /* s, 1..10 */
static DWORD g_mode     = 0;   /* 0 = cilindro, 1 = percentual */

/* ------------------------------------------------------- preferências */

static void reg_key(wchar_t *out, size_t cap)
{
    _snwprintf_s(out, cap, _TRUNCATE, L"Software\\1155dosilicon\\%s", D->appId);
}

static DWORD reg_get(const wchar_t *name, DWORD def, DWORD lo, DWORD hi)
{
    wchar_t k[128]; reg_key(k, 128);
    DWORD v, sz = sizeof v;
    if (RegGetValueW(HKEY_CURRENT_USER, k, name, RRF_RT_REG_DWORD, NULL, &v, &sz) != ERROR_SUCCESS)
        return def;
    return (v < lo || v > hi) ? def : v;
}

static void reg_put(const wchar_t *name, DWORD v)
{
    wchar_t k[128]; reg_key(k, 128);
    RegSetKeyValueW(HKEY_CURRENT_USER, k, name, REG_DWORD, &v, sizeof v);
}

#define RUN_KEY L"Software\\Microsoft\\Windows\\CurrentVersion\\Run"

static void run_name(wchar_t *out, size_t cap)
{
    _snwprintf_s(out, cap, _TRUNCATE, L"1155dosilicon.%s", D->appId);
}

static int autostart_get(void)
{
    wchar_t n[96]; run_name(n, 96);
    return RegGetValueW(HKEY_CURRENT_USER, RUN_KEY, n, RRF_RT_REG_SZ, NULL, NULL, NULL) == ERROR_SUCCESS;
}

static void autostart_set(int on)
{
    wchar_t n[96]; run_name(n, 96);
    if (on) {
        wchar_t exe[MAX_PATH], cmd[MAX_PATH + 4];
        GetModuleFileNameW(NULL, exe, MAX_PATH);
        _snwprintf_s(cmd, MAX_PATH + 4, _TRUNCATE, L"\"%s\"", exe);
        RegSetKeyValueW(HKEY_CURRENT_USER, RUN_KEY, n, REG_SZ, cmd,
                        (DWORD)((wcslen(cmd) + 1) * sizeof(wchar_t)));
    } else {
        HKEY h;
        if (RegOpenKeyExW(HKEY_CURRENT_USER, RUN_KEY, 0, KEY_SET_VALUE, &h) == ERROR_SUCCESS) {
            RegDeleteValueW(h, n);
            RegCloseKey(h);
        }
    }
}

#define THEME_KEY L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize"

static int light_theme(const wchar_t *value)
{
    DWORD v = 0, sz = sizeof v;
    if (RegGetValueW(HKEY_CURRENT_USER, THEME_KEY, value, RRF_RT_REG_DWORD, NULL, &v, &sz) != ERROR_SUCCESS)
        return 0;
    return v != 0;
}

/* Tema da barra de tarefas, que dá a cor do ícone. É relido só quando a chave
 * do registro muda: o aviso do próprio registro chega também ao cpu-monitor
 * elevado, que pode não receber o WM_SETTINGCHANGE do Explorer. Sem a chave,
 * lê a cada amostra. */
static HKEY   g_themeKey;
static HANDLE g_themeEv;
static int    g_lightBar;

static void theme_init(void)
{
    if (RegOpenKeyExW(HKEY_CURRENT_USER, THEME_KEY, 0, KEY_NOTIFY, &g_themeKey) != ERROR_SUCCESS) {
        g_themeKey = NULL;
        return;
    }
    g_themeEv = CreateEventW(NULL, FALSE, TRUE, NULL);   /* sinalizado: força a 1ª leitura */
    if (!g_themeEv) { RegCloseKey(g_themeKey); g_themeKey = NULL; }
}

static void theme_refresh(void)
{
    if (g_themeEv) {
        if (WaitForSingleObject(g_themeEv, 0) != WAIT_OBJECT_0) return;   /* nada mudou */
        /* religa o aviso antes de ler, para não perder uma mudança no meio */
        if (RegNotifyChangeKeyValue(g_themeKey, FALSE, REG_NOTIFY_CHANGE_LAST_SET, g_themeEv, TRUE) != ERROR_SUCCESS) {
            CloseHandle(g_themeEv);
            RegCloseKey(g_themeKey);
            g_themeEv = NULL;
            g_themeKey = NULL;
        }
    }
    g_lightBar = light_theme(L"SystemUsesLightTheme");
}

/* ------------------------------------------------------------ o ícone */

typedef struct { double r, g, b; } RGBf;

static RGBf rgbf(COLORREF c)
{
    RGBf o = { GetRValue(c) / 255.0, GetGValue(c) / 255.0, GetBValue(c) / 255.0 };
    return o;
}

static RGBf mix(RGBf a, RGBf b, double t)
{
    RGBf o = { a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t };
    return o;
}

/* Meia largura, na altura y, da elipse de centro (cx, cy) e raios rx, ry: o
 * ponto (x, y) está dentro dela se |x - cx| <= meia largura. Negativa se a
 * linha não corta a elipse. */
static double half_width(double y, double cy, double rx, double ry)
{
    if (rx <= 0 || ry <= 0) return -1;
    double dy = (y - cy) / ry, k = 1.0 - dy * dy;
    return k < 0 ? -1 : rx * sqrt(k);
}

/* O bitmap de cor e a máscara são criados uma vez por tamanho e reaproveitados:
 * o CreateIconIndirect copia os bitmaps, e criar um DIB custa ~250 µs. */
static HBITMAP g_bmColor, g_bmMask;
static void   *g_bmBits;
static int     g_bmS;

static void icon_bitmaps_free(void)
{
    if (g_bmColor) DeleteObject(g_bmColor);
    if (g_bmMask) DeleteObject(g_bmMask);
    g_bmColor = g_bmMask = NULL;
    g_bmBits = NULL;
    g_bmS = 0;
}

static HICON icon_from_argb(int s, const DWORD *argb)
{
    if (s != g_bmS) {
        icon_bitmaps_free();
        BITMAPV5HEADER bh = { 0 };
        bh.bV5Size = sizeof bh;
        bh.bV5Width = s;
        bh.bV5Height = -s;
        bh.bV5Planes = 1;
        bh.bV5BitCount = 32;
        bh.bV5Compression = BI_BITFIELDS;
        bh.bV5RedMask = 0x00FF0000;
        bh.bV5GreenMask = 0x0000FF00;
        bh.bV5BlueMask = 0x000000FF;
        bh.bV5AlphaMask = 0xFF000000;
        HDC dc = GetDC(NULL);
        g_bmColor = CreateDIBSection(dc, (BITMAPINFO *)&bh, DIB_RGB_COLORS, &g_bmBits, NULL, 0);
        ReleaseDC(NULL, dc);
        g_bmMask = CreateBitmap(s, s, 1, 1, NULL);
        if (!g_bmColor || !g_bmMask) { icon_bitmaps_free(); return NULL; }
        g_bmS = s;
    }
    memcpy(g_bmBits, argb, (size_t)s * s * 4);
    ICONINFO ii = { TRUE, 0, 0, g_bmMask, g_bmColor };
    return CreateIconIndirect(&ii);
}

/* Cobertura (0..1) de um texto branco desenhado pelo GDI, por pixel. */
static void text_coverage(int s, const wchar_t *txt, double *cov)
{
    BITMAPINFO bi = { 0 };
    bi.bmiHeader.biSize = sizeof bi.bmiHeader;
    bi.bmiHeader.biWidth = s;
    bi.bmiHeader.biHeight = -s;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    void *bits;
    HDC dc = CreateCompatibleDC(NULL);
    HBITMAP bm = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &bits, NULL, 0);
    HGDIOBJ ob = SelectObject(dc, bm);
    memset(bits, 0, (size_t)s * s * 4);

    int len = (int)wcslen(txt);
    /* "100" não cabe em negrito: o Segoe UI espremido fundia os dois zeros num
     * bloco só em 16 px. Tahoma normal tem traço de 1 px e cabe com folga. */
    HFONT f = len >= 3
        ? CreateFontW(-(s * 68 / 100), 0, 0, 0, FW_NORMAL, 0, 0, 0,
                      DEFAULT_CHARSET, OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS,
                      s <= 24 ? NONANTIALIASED_QUALITY : ANTIALIASED_QUALITY, DEFAULT_PITCH, L"Tahoma")
        : CreateFontW(-(s * 88 / 100), 0, 0, 0, FW_BOLD, 0, 0, 0,
                      DEFAULT_CHARSET, OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS,
                      ANTIALIASED_QUALITY, DEFAULT_PITCH, L"Segoe UI");
    HGDIOBJ of = SelectObject(dc, f);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, RGB(255, 255, 255));
    RECT r = { -2, -1, s + 2, s - s / 8 };
    DrawTextW(dc, txt, -1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP);
    GdiFlush();
    const BYTE *p = bits;
    for (int i = 0; i < s * s; i++) cov[i] = p[i * 4 + 1] / 255.0;
    SelectObject(dc, of);
    DeleteObject(f);
    SelectObject(dc, ob);
    DeleteObject(bm);
    DeleteDC(dc);
}

/* Desenha o ícone em px (s*s ARGB). pct = 1: o número v (modo percentual);
 * pct = 0: o cilindro cheio até a fração v (0..1). Devolve 0 se faltou memória. */
static int draw_icon(int pct, double v, int s, int light, DWORD *px)
{
    RGBf fg  = light ? rgbf(RGB(32, 32, 32)) : rgbf(RGB(240, 240, 240));
    RGBf acc = rgbf(D->accent);
    RGBf top = mix(acc, rgbf(RGB(255, 255, 255)), 0.35);
    memset(px, 0, (size_t)s * s * sizeof *px);

    if (pct) {
        /* modo percentual: número + barrinha da cor do monitor embaixo */
        double *cov = calloc((size_t)s * s, sizeof(double));
        if (!cov) return 0;
        wchar_t t[8];
        _snwprintf_s(t, 8, _TRUNCATE, L"%d", (int)v);
        text_coverage(s, t, cov);
        int bar = s / 8 < 2 ? 2 : s / 8;
        for (int y = 0; y < s; y++)
            for (int x = 0; x < s; x++) {
                double a = cov[y * s + x];
                RGBf c = fg;
                if (y >= s - bar && x >= s / 8 && x < s - s / 8) { a = 1.0; c = acc; }
                BYTE A = (BYTE)(a * 255 + 0.5);
                px[y * s + x] = ((DWORD)A << 24) | ((DWORD)(c.r * 255) << 16) |
                                ((DWORD)(c.g * 255) << 8) | (DWORD)(c.b * 255);
            }
        free(cov);
        return 1;
    }

    double u   = v;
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
            oT[sy]   = half_width(Y[sy], yt, rx, ry);     /* tampa, borda de fora */
            oB[sy]   = half_width(Y[sy], yb, rx, ry);     /* fundo, borda de fora */
            iT[sy]   = half_width(Y[sy], yt, irx, iry);   /* tampa, borda de dentro */
            iB[sy]   = half_width(Y[sy], yb, irx, iry);   /* fundo, borda de dentro */
            lv[sy]   = half_width(Y[sy], lvl, irx, iry);  /* superfície do líquido */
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
    return 1;
}

/* -------------------------------------------------------------- bandeja */

/* O ícone só é recriado, e o Explorer só é chamado, quando a imagem ou o
 * tooltip mudam: cada ícone novo custa GDI aqui e um redesenho no Explorer. */
static struct { int s, pct, light; double v; } g_ikey;   /* o que o ícone atual mostra */
static DWORD *g_px, *g_pxNew;     /* imagem do ícone atual e a candidata */
static int    g_pxS;

/* Tamanho do ícone na bandeja. Guardado: só muda com o DPI ou as configurações,
 * e a 1ª chamada ao USER32 depois de acordar custa ~100 µs. */
static int g_iconS;   /* 0 = recalcular */

static int icon_size(void)
{
    if (!g_iconS) {
        int s = GetSystemMetricsForDpi(SM_CXSMICON, GetDpiForSystem());
        g_iconS = s < 16 ? 16 : (s > 64 ? 64 : s);
    }
    return g_iconS;
}

/* Atualiza g_icon. Devolve 1 se ele mudou; o anterior vai para *old. */
static int icon_refresh(HICON *old)
{
    int s = icon_size();
    theme_refresh();
    double usage = g_ready ? g_st.usage : -1;
    /* O percentual só aparece com valor; o cilindro vazio vale para "desconhecido".
     * Os dois andam de 1 em 1%, como o número do modo percentual: no ícone de
     * 16 px, 1% é 0,1 px de líquido, e o degrau corta pela metade os ícones
     * novos (cada um custa ~2 ms no Explorer). Popup e tooltip seguem exatos. */
    int pct = g_mode == 1 && usage >= 0;
    double r = floor(usage + 0.5);   /* inteiro mais próximo */
    double v = pct ? r : (usage < 0 ? 0 : (usage > 100 ? 1 : r / 100.0));
    if (g_icon && s == g_ikey.s && pct == g_ikey.pct && g_lightBar == g_ikey.light && v == g_ikey.v)
        return 0;

    if (s != g_pxS) {
        free(g_px);
        free(g_pxNew);
        g_px = malloc((size_t)s * s * sizeof(DWORD));
        g_pxNew = malloc((size_t)s * s * sizeof(DWORD));
        g_pxS = g_px && g_pxNew ? s : 0;
        g_ikey.s = 0;   /* g_px não guarda mais a imagem do ícone atual */
        if (!g_pxS) return 0;
    }
    if (!draw_icon(pct, v, s, g_lightBar, g_pxNew)) return 0;
    /* o mesmo desenho (variação menor que um subpixel): o ícone atual serve */
    if (g_icon && s == g_ikey.s && !memcmp(g_pxNew, g_px, (size_t)s * s * sizeof(DWORD))) {
        g_ikey.pct = pct; g_ikey.light = g_lightBar; g_ikey.v = v;
        return 0;
    }
    HICON ic = icon_from_argb(s, g_pxNew);
    if (!ic) return 0;
    DWORD *t = g_px; g_px = g_pxNew; g_pxNew = t;
    *old = g_icon;
    g_icon = ic;
    g_ikey.s = s; g_ikey.pct = pct; g_ikey.light = g_lightBar; g_ikey.v = v;
    return 1;
}

static void tray_update(int add)
{
    HICON old = NULL;
    int newIcon = icon_refresh(&old);
    /* o aviso de falha só depois que o init() falhou de fato */
    const wchar_t *t = !g_tried ? D->label : !g_ready ? D->notFound : (g_st.tip[0] ? g_st.tip : D->label);
    wchar_t tip[128];
    wcsncpy_s(tip, 128, t, _TRUNCATE);
    if (add) {
        /* O Windows guarda o tooltip do NIM_ADD e o usa como nome do ícone em
         * Configurações (Outros ícones da bandeja): vai o nome do monitor, e o
         * tooltip de verdade segue no NIM_MODIFY abaixo. */
        wcsncpy_s(g_nid.szTip, 128, D->label, _TRUNCATE);
        g_nid.hIcon = g_icon;
        g_nid.uFlags = NIF_ICON | NIF_TIP | NIF_SHOWTIP | NIF_MESSAGE;
        Shell_NotifyIconW(NIM_ADD, &g_nid);
        g_nid.uVersion = NOTIFYICON_VERSION_4;
        Shell_NotifyIconW(NIM_SETVERSION, &g_nid);
        newIcon = 0;   /* o ícone foi junto */
    }
    if (newIcon || wcscmp(tip, g_nid.szTip)) {   /* senão nada mudou: o Explorer nem é chamado */
        wcscpy_s(g_nid.szTip, 128, tip);
        g_nid.hIcon = g_icon;
        g_nid.uFlags = NIF_TIP | NIF_SHOWTIP | (newIcon ? NIF_ICON : 0);
        Shell_NotifyIconW(NIM_MODIFY, &g_nid);
    }
    if (old) DestroyIcon(old);
}

/* ---------------------------------------------------------- o popup */

typedef struct {
    COLORREF bg, fg, dim, border;
} Pal;

static Pal palette(void)
{
    Pal p;
    if (light_theme(L"AppsUseLightTheme")) {
        p.bg = RGB(249, 249, 249); p.fg = RGB(26, 26, 26);
        p.dim = RGB(96, 96, 96);   p.border = RGB(210, 210, 210);
    } else {
        p.bg = RGB(32, 32, 32);    p.fg = RGB(240, 240, 240);
        p.dim = RGB(160, 160, 160); p.border = RGB(64, 64, 64);
    }
    return p;
}

static HFONT mkfont(UINT dpi, int pt, int weight, const wchar_t *face)
{
    return CreateFontW(-MulDiv(pt, dpi, 72), 0, 0, 0, weight, 0, 0, 0, DEFAULT_CHARSET,
                       OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                       DEFAULT_PITCH, face);
}

#define SC(v) MulDiv((v), (int)dpi, 96)

/* Desenha (paint=1) ou só mede (paint=0) o conteúdo do popup. */
static SIZE popup_layout(HDC dc, UINT dpi, int paint, RECT *client)
{
    Pal pal = palette();
    HFONT ftitle = mkfont(dpi, 10, FW_SEMIBOLD, L"Segoe UI");
    HFONT fmono  = mkfont(dpi, 10, FW_NORMAL, L"Consolas");
    HFONT fsmall = mkfont(dpi, 8, FW_NORMAL, L"Segoe UI");
    HGDIOBJ of = SelectObject(dc, ftitle);
    SetBkMode(dc, TRANSPARENT);

    int pad = SC(14), y = pad, w = 0;
    SIZE sz;

    if (paint) {
        HBRUSH b = CreateSolidBrush(pal.bg);
        FillRect(dc, client, b);
        DeleteObject(b);
    }

    /* título */
    const wchar_t *title = g_ready ? g_st.title : D->notFound;
    GetTextExtentPoint32W(dc, title, (int)wcslen(title), &sz);
    if (paint) {
        /* marca de cor do monitor */
        HBRUSH b = CreateSolidBrush(D->accent);
        RECT m = { pad, y + SC(3), pad + SC(4), y + sz.cy - SC(3) };
        FillRect(dc, &m, b);
        DeleteObject(b);
        SetTextColor(dc, pal.fg);
        TextOutW(dc, pad + SC(10), y, title, (int)wcslen(title));
    }
    w = max(w, SC(10) + sz.cx);
    y += sz.cy + SC(8);

    if (g_ready) {
        /* linhas "Rótulo\tValor" */
        SelectObject(dc, fmono);
        TEXTMETRICW tm;
        GetTextMetricsW(dc, &tm);
        int lh = tm.tmHeight + SC(2);
        int labelw = 0;
        const wchar_t *p = g_st.lines;
        while (*p) {                       /* 1ª passada: largura dos rótulos */
            const wchar_t *e = wcschr(p, L'\n'); if (!e) e = p + wcslen(p);
            const wchar_t *t = wcschr(p, L'\t');
            int n = (t && t < e) ? (int)(t - p) : (int)(e - p);
            GetTextExtentPoint32W(dc, p, n, &sz);
            if (t && t < e) labelw = max(labelw, sz.cx);
            p = *e ? e + 1 : e;
        }
        labelw += SC(16);
        p = g_st.lines;
        while (*p) {
            const wchar_t *e = wcschr(p, L'\n'); if (!e) e = p + wcslen(p);
            const wchar_t *t = wcschr(p, L'\t');
            if (t && t < e) {
                int n1 = (int)(t - p), n2 = (int)(e - t - 1);
                GetTextExtentPoint32W(dc, t + 1, n2, &sz);
                w = max(w, labelw + sz.cx);
                if (paint) {
                    SetTextColor(dc, pal.dim);
                    TextOutW(dc, pad, y, p, n1);
                    SetTextColor(dc, pal.fg);
                    TextOutW(dc, pad + labelw, y, t + 1, n2);
                }
            } else {
                int n = (int)(e - p);
                GetTextExtentPoint32W(dc, p, n, &sz);
                w = max(w, sz.cx);
                if (paint && n) { SetTextColor(dc, pal.dim); TextOutW(dc, pad, y, p, n); }
            }
            y += lh;
            p = *e ? e + 1 : e;
        }

        /* barras (ex.: uso por núcleo) */
        if (g_st.nbars > 0) {
            y += SC(8);
            SelectObject(dc, fsmall);
            int bw = SC(16), gap = SC(8), bh = SC(48);
            if (g_st.barsLabel[0]) {
                GetTextExtentPoint32W(dc, g_st.barsLabel, (int)wcslen(g_st.barsLabel), &sz);
                if (paint) { SetTextColor(dc, pal.dim); TextOutW(dc, pad, y, g_st.barsLabel, (int)wcslen(g_st.barsLabel)); }
                y += sz.cy + SC(4);
            }
            int x = pad;
            HBRUSH bAcc = CreateSolidBrush(D->accent);
            HBRUSH bTrk = CreateSolidBrush(pal.border);
            for (int i = 0; i < g_st.nbars; i++) {
                double v = g_st.bars[i]; if (v < 0) v = 0; if (v > 100) v = 100;
                if (paint) {
                    RECT tr = { x, y, x + bw, y + bh };
                    FillRect(dc, &tr, bTrk);
                    RECT fr = { x, y + bh - (int)(bh * v / 100.0 + 0.5), x + bw, y + bh };
                    FillRect(dc, &fr, bAcc);
                    wchar_t t[8];
                    _snwprintf_s(t, 8, _TRUNCATE, L"%d", (int)(v + 0.5));
                    RECT lr = { x - gap / 2, y + bh + SC(2), x + bw + gap / 2, y + bh + SC(20) };
                    SetTextColor(dc, pal.fg);
                    DrawTextW(dc, t, -1, &lr, DT_CENTER | DT_TOP | DT_SINGLELINE);
                    if (g_st.barNames[i][0]) wcsncpy_s(t, 8, g_st.barNames[i], _TRUNCATE);
                    else _snwprintf_s(t, 8, _TRUNCATE, L"%d", i);
                    OffsetRect(&lr, 0, SC(14));
                    SetTextColor(dc, pal.dim);
                    DrawTextW(dc, t, -1, &lr, DT_CENTER | DT_TOP | DT_SINGLELINE);
                }
                x += bw + gap;
            }
            DeleteObject(bAcc);
            DeleteObject(bTrk);
            w = max(w, x - gap - pad);
            y += bh + SC(34);
        }
    }

    /* rodapé */
    SelectObject(dc, fsmall);
    const wchar_t *foot = L"Clique direito no ícone: opções";
    GetTextExtentPoint32W(dc, foot, (int)wcslen(foot), &sz);
    y += SC(4);
    if (paint) { SetTextColor(dc, pal.dim); TextOutW(dc, pad, y, foot, (int)wcslen(foot)); }
    w = max(w, sz.cx);
    y += sz.cy + pad;

    SelectObject(dc, of);
    DeleteObject(ftitle);
    DeleteObject(fmono);
    DeleteObject(fsmall);
    SIZE out = { w + 2 * pad, y };
    return out;
}

static void popup_place(int keepPos)
{
    UINT dpi = GetDpiForWindow(g_popup);
    HDC dc = GetDC(g_popup);
    SIZE s = popup_layout(dc, dpi, 0, NULL);
    ReleaseDC(g_popup, dc);
    /* popup_layout mede a área cliente; a janela ainda tem a borda */
    RECT ar = { 0, 0, s.cx, s.cy };
    AdjustWindowRectExForDpi(&ar, (DWORD)GetWindowLongW(g_popup, GWL_STYLE), FALSE,
                             (DWORD)GetWindowLongW(g_popup, GWL_EXSTYLE), dpi);
    s.cx = ar.right - ar.left;
    s.cy = ar.bottom - ar.top;

    RECT wr; GetWindowRect(g_popup, &wr);
    if (keepPos) {
        /* cresce mantendo a borda mais próxima da barra de tarefas */
        int w = wr.right - wr.left, h = wr.bottom - wr.top;
        if (s.cx <= w && s.cy == h) return;
        s.cx = max(s.cx, w);
        HMONITOR mon = MonitorFromRect(&wr, MONITOR_DEFAULTTONEAREST);
        MONITORINFO mi = { sizeof mi }; GetMonitorInfoW(mon, &mi);
        int y = wr.top;
        if (wr.bottom >= mi.rcWork.bottom - SC(24)) y = wr.bottom - s.cy;
        int x = min(wr.left, mi.rcWork.right - s.cx - SC(12));
        SetWindowPos(g_popup, NULL, x, y, s.cx, s.cy, SWP_NOZORDER | SWP_NOACTIVATE);
        return;
    }

    NOTIFYICONIDENTIFIER id = { sizeof id };
    id.hWnd = g_wnd; id.uID = 1;
    RECT ir;
    POINT cp; GetCursorPos(&cp);
    if (FAILED(Shell_NotifyIconGetRect(&id, &ir))) SetRect(&ir, cp.x, cp.y, cp.x, cp.y);

    HMONITOR mon = MonitorFromRect(&ir, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi = { sizeof mi }; GetMonitorInfoW(mon, &mi);
    RECT wa = mi.rcWork;
    int m = SC(12);
    int x = (ir.left + ir.right) / 2 - s.cx / 2;
    int y;
    if (ir.top >= wa.bottom)      y = wa.bottom - s.cy - m;   /* barra embaixo */
    else if (ir.bottom <= wa.top) y = wa.top + m;              /* barra em cima */
    else                          y = ir.top - s.cy - m;       /* lateral/overflow */
    if (x < wa.left + m) x = wa.left + m;
    if (x + s.cx > wa.right - m) x = wa.right - m - s.cx;
    if (y < wa.top + m) y = wa.top + m;
    if (y + s.cy > wa.bottom - m) y = wa.bottom - m - s.cy;
    SetWindowPos(g_popup, HWND_TOPMOST, x, y, s.cx, s.cy, SWP_NOACTIVATE);
}

static LRESULT CALLBACK popup_proc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        RECT rc; GetClientRect(h, &rc);
        HDC mdc = CreateCompatibleDC(dc);
        HBITMAP bm = CreateCompatibleBitmap(dc, rc.right, rc.bottom);
        HGDIOBJ ob = SelectObject(mdc, bm);
        popup_layout(mdc, GetDpiForWindow(h), 1, &rc);
        BitBlt(dc, 0, 0, rc.right, rc.bottom, mdc, 0, 0, SRCCOPY);
        SelectObject(mdc, ob);
        DeleteObject(bm);
        DeleteDC(mdc);
        EndPaint(h, &ps);
        return 0;
    }
    case WM_ERASEBKGND:
        return 1;
    case WM_ACTIVATE:
        if (LOWORD(wp) == WA_INACTIVE && IsWindowVisible(h)) {
            ShowWindow(h, SW_HIDE);
            g_popupClosedAt = GetTickCount();
        }
        return 0;
    case WM_KEYDOWN:
        if (wp == VK_ESCAPE) { ShowWindow(h, SW_HIDE); return 0; }
        break;
    case WM_DPICHANGED:
        if (IsWindowVisible(h)) popup_place(0);
        return 0;
    }
    return DefWindowProcW(h, msg, wp, lp);
}

static void popup_toggle(void)
{
    if (IsWindowVisible(g_popup)) { ShowWindow(g_popup, SW_HIDE); return; }
    /* o clique no ícone desativa o popup antes de chegar aqui: não reabrir */
    if (GetTickCount() - g_popupClosedAt < 300) return;
    popup_place(0);
    ShowWindow(g_popup, SW_SHOW);
    SetForegroundWindow(g_popup);
    InvalidateRect(g_popup, NULL, FALSE);
}

/* --------------------------------------------------------------- ciclo */

static void do_sample(void)
{
    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);
    double dt = (double)(now.QuadPart - g_last.QuadPart) / (double)g_qpf.QuadPart;
    g_last = now;
    if (dt <= 0) return;
    MonState st;
    memset(&st, 0, sizeof st);
    st.usage = -1;
    D->sample(dt, &st);
    g_st = st;
    tray_update(0);
    if (IsWindowVisible(g_popup)) {
        popup_place(1);
        InvalidateRect(g_popup, NULL, FALSE);
    }
}

static void try_init(void)
{
    g_tried = 1;
    if (D->init()) {
        g_ready = 1;
        KillTimer(g_wnd, TIMER_RETRY);
        QueryPerformanceCounter(&g_last);
        SetTimer(g_wnd, TIMER_SAMPLE, g_interval * 1000, NULL);
    } else {
        SetTimer(g_wnd, TIMER_RETRY, RETRY_MS, NULL);
    }
    tray_update(0);
}

static void show_menu(int x, int y)
{
    HMENU m = CreatePopupMenu();
    HMENU mi = CreatePopupMenu();
    HMENU mm = CreatePopupMenu();
    static const DWORD ivals[] = { 1, 2, 3, 5, 10 };
    for (int i = 0; i < 5; i++) {
        wchar_t t[16];
        _snwprintf_s(t, 16, _TRUNCATE, L"%u s", ivals[i]);
        AppendMenuW(mi, MF_STRING | (g_interval == ivals[i] ? MF_CHECKED : 0),
                    CMD_IVAL_BASE + ivals[i], t);
    }
    AppendMenuW(mm, MF_STRING | (g_mode == 0 ? MF_CHECKED : 0), CMD_MODE_CYL, L"Cilindro");
    AppendMenuW(mm, MF_STRING | (g_mode == 1 ? MF_CHECKED : 0), CMD_MODE_PCT, L"Percentual");

    AppendMenuW(m, MF_STRING, CMD_DETAILS, L"Detalhes");
    AppendMenuW(m, MF_STRING, CMD_TASKMGR, L"Gerenciador de Tarefas");
    AppendMenuW(m, MF_SEPARATOR, 0, NULL);
    AppendMenuW(m, MF_POPUP, (UINT_PTR)mi, L"Atualização");
    AppendMenuW(m, MF_POPUP, (UINT_PTR)mm, L"Ícone");
    AppendMenuW(m, MF_STRING | (autostart_get() ? MF_CHECKED : 0), CMD_AUTOSTART, L"Iniciar com o Windows");
    AppendMenuW(m, MF_SEPARATOR, 0, NULL);
    AppendMenuW(m, MF_STRING, CMD_EXIT, L"Sair");
    SetMenuDefaultItem(m, CMD_DETAILS, FALSE);

    SetForegroundWindow(g_wnd);
    UINT cmd = TrackPopupMenu(m, TPM_RETURNCMD | TPM_RIGHTBUTTON | TPM_BOTTOMALIGN, x, y, 0, g_wnd, NULL);
    PostMessageW(g_wnd, WM_NULL, 0, 0);
    DestroyMenu(m);   /* destrói os submenus junto */

    if (cmd == CMD_DETAILS) { g_popupClosedAt = 0; popup_toggle(); }
    else if (cmd == CMD_TASKMGR) ShellExecuteW(NULL, L"open", L"taskmgr.exe", NULL, NULL, SW_SHOWNORMAL);
    else if (cmd == CMD_AUTOSTART) autostart_set(!autostart_get());
    else if (cmd == CMD_EXIT) DestroyWindow(g_wnd);
    else if (cmd == CMD_MODE_CYL || cmd == CMD_MODE_PCT) {
        g_mode = cmd - CMD_MODE_CYL;
        reg_put(L"IconMode", g_mode);
        tray_update(0);
    } else if (cmd > CMD_IVAL_BASE && cmd <= CMD_IVAL_BASE + 10) {
        g_interval = cmd - CMD_IVAL_BASE;
        reg_put(L"UpdateInterval", g_interval);
        if (g_ready) SetTimer(g_wnd, TIMER_SAMPLE, g_interval * 1000, NULL);
    }
}

static LRESULT CALLBACK main_proc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    if (msg == g_msgTaskbarCreated && msg) {   /* Explorer reiniciou */
        tray_update(1);
        return 0;
    }
    switch (msg) {
    case WM_TIMER:
        if (wp == TIMER_SAMPLE) do_sample();
        else if (wp == TIMER_RETRY) try_init();
        return 0;
    case WM_TRAY:
        switch (LOWORD(lp)) {
        case NIN_SELECT:
        case NIN_KEYSELECT:
            popup_toggle();
            break;
        case WM_CONTEXTMENU:
            show_menu(GET_X_LPARAM(wp), GET_Y_LPARAM(wp));
            break;
        }
        return 0;
    case WM_SETTINGCHANGE:
    case WM_DPICHANGED:
    case WM_DISPLAYCHANGE:
        g_iconS = 0;      /* o tamanho do ícone pode ter mudado */
        tray_update(0);   /* tema claro/escuro ou DPI mudou */
        if (IsWindowVisible(g_popup)) InvalidateRect(g_popup, NULL, FALSE);
        return 0;
    case WM_DESTROY:
        Shell_NotifyIconW(NIM_DELETE, &g_nid);
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(h, msg, wp, lp);
}

/* ------------------------------------------------------------- --dump */

static HANDLE g_out;

static void out_w(const wchar_t *s)
{
    char buf[8192];
    int n = WideCharToMultiByte(CP_UTF8, 0, s, -1, buf, sizeof buf, NULL, NULL);
    DWORD w;
    if (n > 1) WriteFile(g_out, buf, (DWORD)(n - 1), &w, NULL);
}

static int run_dump(void)
{
    g_out = GetStdHandle(STD_OUTPUT_HANDLE);
    if (!g_out || g_out == INVALID_HANDLE_VALUE) {
        if (!AttachConsole(ATTACH_PARENT_PROCESS)) AllocConsole();
        g_out = CreateFileW(L"CONOUT$", GENERIC_WRITE, FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
    }
    if (!D->init()) { out_w(D->notFound); out_w(L"\n"); return 1; }
    LARGE_INTEGER a, b;
    QueryPerformanceCounter(&a);
    for (int i = 0; i < 2; i++) {
        Sleep(1000);
        QueryPerformanceCounter(&b);
        MonState st; memset(&st, 0, sizeof st); st.usage = -1;
        D->sample((double)(b.QuadPart - a.QuadPart) / (double)g_qpf.QuadPart, &st);
        a = b;
        if (i == 1) {
            wchar_t t[64];
            out_w(st.title); out_w(L"\n");
            for (wchar_t *p = st.lines; *p; p++) if (*p == L'\t') *p = L' ';
            out_w(st.lines);
            out_w(L"\n");
            for (int k = 0; k < st.nbars; k++) {
                wchar_t nm[8];
                if (st.barNames[k][0]) wcsncpy_s(nm, 8, st.barNames[k], _TRUNCATE);
                else _snwprintf_s(nm, 8, _TRUNCATE, L"%d", k);
                _snwprintf_s(t, 64, _TRUNCATE, L"%s%s:%.0f%%", k ? L"  " : L"barras  ", nm, st.bars[k]);
                out_w(t);
            }
            if (st.nbars) out_w(L"\n");
            out_w(L"--- tooltip ---\n"); out_w(st.tip); out_w(L"\n");
        }
    }
    if (D->dump) { out_w(L"--- bruto ---\n"); D->dump(out_w); }
    if (D->shutdown) D->shutdown();
    return 0;
}

/* --------------------------------------------------------------- main */

int mon_run(const MonDesc *d, HINSTANCE hi, LPWSTR cmdline)
{
    D = d;
    g_hi = hi;
    QueryPerformanceFrequency(&g_qpf);
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

    if (cmdline && wcsstr(cmdline, L"--dump")) return run_dump();

    wchar_t mx[96];
    _snwprintf_s(mx, 96, _TRUNCATE, L"Local\\1155dosilicon.%s", d->appId);
    HANDLE mutex = CreateMutexW(NULL, TRUE, mx);
    if (GetLastError() == ERROR_ALREADY_EXISTS) return 0;   /* já está rodando */

    g_interval = reg_get(L"UpdateInterval", 1, 1, 10);
    g_mode     = reg_get(L"IconMode", 0, 0, 1);
    theme_init();

    WNDCLASSEXW wc = { sizeof wc };
    wc.lpfnWndProc = main_proc;
    wc.hInstance = hi;
    wc.lpszClassName = L"1155dosilicon.mon";
    RegisterClassExW(&wc);

    WNDCLASSEXW pc = { sizeof pc };
    pc.lpfnWndProc = popup_proc;
    pc.hInstance = hi;
    pc.hCursor = LoadCursorW(NULL, IDC_ARROW);
    pc.lpszClassName = L"1155dosilicon.popup";
    pc.style = CS_DROPSHADOW;
    RegisterClassExW(&pc);

    g_msgTaskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");
    g_wnd = CreateWindowExW(0, wc.lpszClassName, d->appId, 0, 0, 0, 0, 0, NULL, NULL, hi, NULL);
    g_popup = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_TOPMOST, pc.lpszClassName, d->label,
                              WS_POPUP | WS_BORDER, 0, 0, 300, 200, NULL, NULL, hi, NULL);
    DWORD corner = 2; /* DWMWCP_ROUND */
    DwmSetWindowAttribute(g_popup, 33 /* DWMWA_WINDOW_CORNER_PREFERENCE */, &corner, sizeof corner);
    BOOL dark = !light_theme(L"AppsUseLightTheme");
    DwmSetWindowAttribute(g_popup, 20 /* DWMWA_USE_IMMERSIVE_DARK_MODE */, &dark, sizeof dark);
    /* se rodar elevado, o Explorer (sem elevação) ainda precisa falar conosco */
    ChangeWindowMessageFilterEx(g_wnd, g_msgTaskbarCreated, MSGFLT_ALLOW, NULL);
    ChangeWindowMessageFilterEx(g_wnd, WM_TRAY, MSGFLT_ALLOW, NULL);

    g_nid.cbSize = sizeof g_nid;
    g_nid.hWnd = g_wnd;
    g_nid.uID = 1;
    g_nid.uCallbackMessage = WM_TRAY;
    tray_update(1);
    try_init();

    MSG m;
    while (GetMessageW(&m, NULL, 0, 0) > 0) {
        TranslateMessage(&m);
        DispatchMessageW(&m);
    }
    if (D->shutdown) D->shutdown();
    if (g_icon) DestroyIcon(g_icon);
    icon_bitmaps_free();
    if (g_themeEv) CloseHandle(g_themeEv);
    if (g_themeKey) RegCloseKey(g_themeKey);
    if (mutex) { ReleaseMutex(mutex); CloseHandle(mutex); }
    return 0;
}
