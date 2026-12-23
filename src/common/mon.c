/* Núcleo compartilhado: faixa na barra de tarefas, ícone na bandeja, tooltip,
 * popup de detalhes, menu de opções e preferências (registro HKCU). */
#include "mon.h"
#include "cylinder.h"
#include "symbol.h"
#include <shellapi.h>
#include <dwmapi.h>
#include <windowsx.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <wchar.h>
#include <math.h>

#define WM_TRAY        (WM_APP + 1)
#define WM_STRIP_SYNC  (WM_APP + 2)
#define TIMER_SAMPLE   1
#define TIMER_RETRY    2
#define RETRY_MS       10000

#define CMD_DETAILS    100
#define CMD_TASKMGR    101
#define CMD_AUTOSTART  102
#define CMD_EXIT       103
#define CMD_MODE_CYL   110
#define CMD_MODE_PCT   111
#define CMD_MODE_STRIP 112
#define CMD_ONE_CYL    115   /* os mesmos três modos, só neste monitor */
#define CMD_ONE_PCT    116
#define CMD_ONE_STRIP  117
#define CMD_SIDE_LEFT  120
#define CMD_SIDE_RIGHT 121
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

void fmt_comma(wchar_t *s)
{
    for (; *s; s++) if (*s == L'.') *s = L',';
}

void fmt_bytes(wchar_t *out, size_t cap, double b)
{
    static const wchar_t *u[] = { L"B", L"KiB", L"MiB", L"GiB", L"TiB" };
    int i = 0;
    while (b >= 1024.0 && i < 4) { b /= 1024.0; i++; }
    if (i >= 3)       _snwprintf_s(out, cap, _TRUNCATE, L"%.1f %s", b, u[i]);
    else              _snwprintf_s(out, cap, _TRUNCATE, L"%.0f %s", b, u[i]);
    fmt_comma(out);
}

void fmt_field(wchar_t *out, size_t cap, const Field *f, const wchar_t *fmt)
{
    if (field_ok(f)) { _snwprintf_s(out, cap, _TRUNCATE, fmt, f->v); fmt_comma(out); }
    else             wcsncpy_s(out, cap, field_missing(f), _TRUNCATE);
}

/* ------------------------------------------------------------- estado */

static const MonDesc *D;
static HWND           g_wnd, g_popup, g_strip;
static UINT           g_msgTaskbarCreated;
static UINT           g_msgStripSync;
static HWINEVENTHOOK  g_fgHook;
static NOTIFYICONDATAW g_nid;
static int            g_trayAdded;
static HICON          g_icon;
static int            g_ready;
static int            g_tried;          /* init() já rodou ao menos uma vez */
static LARGE_INTEGER  g_qpf, g_last;
static MonState       g_st;
static DWORD          g_popupClosedAt;

static DWORD g_interval  = 1;  /* s, 1..10 */
static DWORD g_mode      = 2;  /* 0 = cilindro, 1 = percentual, 2 = faixa na barra */
static DWORD g_stripSide = 1;  /* 0 = esquerda, 1 = direita (junto à bandeja) */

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

#define SHARED_KEY L"Software\\1155dosilicon"
#define ADV_KEY    L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Advanced"

static DWORD shared_reg_get(const wchar_t *name, DWORD def, DWORD lo, DWORD hi)
{
    DWORD v, sz = sizeof v;
    if (RegGetValueW(HKEY_CURRENT_USER, SHARED_KEY, name, RRF_RT_REG_DWORD, NULL, &v, &sz) != ERROR_SUCCESS)
        return def;
    return (v < lo || v > hi) ? def : v;
}

static void shared_reg_put(const wchar_t *name, DWORD v)
{
    RegSetKeyValueW(HKEY_CURRENT_USER, SHARED_KEY, name, REG_DWORD, &v, sizeof v);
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
    COLORREF fgCol = light ? RGB(32, 32, 32) : RGB(240, 240, 240);
    if (!pct) {
        draw_cylinder(s, v, fgCol, D->accent, px);
        return 1;
    }

    /* modo percentual: número + barrinha da cor do monitor embaixo */
    RGBf fg  = rgbf(fgCol);
    RGBf acc = rgbf(D->accent);
    memset(px, 0, (size_t)s * s * sizeof *px);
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

static void strip_update(int forcePos);
static void strip_hide(void);
static void strip_notify_peers(void);
static void strip_free(void);
static void mode_put_all(DWORD mode);

static void tray_update(int add)
{
    if (g_mode == 2) {
        if (g_trayAdded) {
            Shell_NotifyIconW(NIM_DELETE, &g_nid);
            g_trayAdded = 0;
        }
        strip_update(add);
        return;
    }

    strip_hide();
    if (!g_trayAdded) add = 1;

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
        /* O NIM_ADD falha se o ícone já existe (aí o NIM_MODIFY serve) ou se o
         * Explorer não respondeu a tempo: nesse caso a próxima amostra tenta de
         * novo, senão o monitor sumiria da barra e da bandeja. */
        g_trayAdded = Shell_NotifyIconW(NIM_ADD, &g_nid) || Shell_NotifyIconW(NIM_MODIFY, &g_nid);
        if (g_trayAdded) {
            g_nid.uVersion = NOTIFYICON_VERSION_4;
            Shell_NotifyIconW(NIM_SETVERSION, &g_nid);
        }
        newIcon = 0;   /* o ícone foi junto */
    }
    if (g_trayAdded && (newIcon || wcscmp(tip, g_nid.szTip))) {   /* senão nada mudou: o Explorer nem é chamado */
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

static int CALLBACK font_found(const LOGFONTW *lf, const TEXTMETRICW *tm, DWORD type, LPARAM lp)
{
    (void)lf; (void)tm; (void)type;
    *(int *)lp = 1;
    return 0;
}

enum { UI_TEXT, UI_SMALL, UI_SEMIBOLD };

/* Segoe UI Variable (Windows 11) no tamanho óptico de cada uso. No Windows 10
 * ela não existe e o GDI trocaria por outra fonte qualquer, então cai para a
 * Segoe UI. O semibold é uma família à parte e vai com FW_NORMAL: pedir
 * FW_SEMIBOLD na família normal faz o GDI entregar negrito (peso 700). */
static const wchar_t *ui_face(int kind)
{
    static int checked, has;
    if (!checked) {
        LOGFONTW lf = { 0 };
        lf.lfCharSet = DEFAULT_CHARSET;
        wcscpy_s(lf.lfFaceName, LF_FACESIZE, L"Segoe UI Variable Text");
        HDC dc = GetDC(NULL);
        EnumFontFamiliesExW(dc, &lf, font_found, (LPARAM)&has, 0);
        ReleaseDC(NULL, dc);
        checked = 1;
    }
    switch (kind) {
    case UI_SMALL:    return has ? L"Segoe UI Variable Small" : L"Segoe UI";
    case UI_SEMIBOLD: return has ? L"Segoe UI Variable Text Semibold" : L"Segoe UI Semibold";
    default:          return has ? L"Segoe UI Variable Text" : L"Segoe UI";
    }
}

static HFONT mkfont(UINT dpi, int pt, int weight, const wchar_t *face)
{
    return CreateFontW(-MulDiv(pt, dpi, 72), 0, 0, 0, weight, 0, 0, 0, DEFAULT_CHARSET,
                       OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                       DEFAULT_PITCH, face);
}

#define SC(v) MulDiv((v), (int)dpi, 96)

/* Uma linha de MonState.lines, já separada (veja MON_SECTION e MON_METER). */
typedef struct {
    const wchar_t *lab, *val;
    int nlab, nval;
    int tab, section, meter;
    double pct;
} PopLine;

static const wchar_t *popline_next(const wchar_t *p, PopLine *l)
{
    const wchar_t *e = wcschr(p, L'\n');
    if (!e) e = p + wcslen(p);
    memset(l, 0, sizeof *l);
    if (*p == MON_SECTION[0]) { l->section = 1; p++; }
    const wchar_t *t = wcschr(p, L'\t');
    l->lab = p;
    if (t && t < e) {
        l->tab = 1;
        l->nlab = (int)(t - p);
        l->val = t + 1;
        if (*l->val == MON_METER[0]) {
            wchar_t *end = NULL;
            double v = wcstod(l->val + 1, &end);
            if (end && end < e && *end == MON_METER[0]) {
                l->meter = 1;
                l->pct = v < 0 ? 0 : v > 100 ? 100 : v;
                l->val = end + 1;
            }
        }
        l->nval = (int)(e - l->val);
    } else {
        l->nlab = (int)(e - p);
    }
    return *e ? e + 1 : e;
}

/* Cor da barra quase cheia (MON_METER >= 90). Vermelho, ou laranja quando o
 * monitor já é vermelho (GPU): senão o aviso não se distingue da barra normal. */
static COLORREF alert_color(void)
{
    COLORREF a = D->accent;
    if (GetRValue(a) > 200 && GetGValue(a) < 100 && GetBValue(a) < 100) return RGB(255, 140, 0);
    return RGB(232, 72, 85);
}

static void fill_round(HDC dc, int l, int t, int r, int b, COLORREF c)
{
    HBRUSH br = CreateSolidBrush(c);
    HGDIOBJ ob = SelectObject(dc, br), op = SelectObject(dc, GetStockObject(NULL_PEN));
    int rad = b - t;
    RoundRect(dc, l, t, r + 1, b + 1, rad, rad);
    SelectObject(dc, op);
    SelectObject(dc, ob);
    DeleteObject(br);
}

/* Desenha (paint=1) ou só mede (paint=0) o conteúdo do popup. */
static SIZE popup_layout(HDC dc, UINT dpi, int paint, RECT *client)
{
    Pal pal = palette();
    HFONT ftitle = mkfont(dpi, 10, FW_NORMAL, ui_face(UI_SEMIBOLD));
    HFONT fbody  = mkfont(dpi, 10, FW_NORMAL, ui_face(UI_TEXT));
    HFONT fsmall = mkfont(dpi, 8, FW_NORMAL, ui_face(UI_SMALL));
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
        SelectObject(dc, fbody);
        TEXTMETRICW tm;
        GetTextMetricsW(dc, &tm);
        int lh = tm.tmHeight + SC(2);
        int labelw = 0;
        int mw = SC(72), mh = SC(6);       /* barra de MON_METER */
        PopLine ln;
        const wchar_t *p = g_st.lines;
        while (*p) {                       /* 1ª passada: largura dos rótulos */
            p = popline_next(p, &ln);
            if (ln.section || !ln.tab) continue;
            GetTextExtentPoint32W(dc, ln.lab, ln.nlab, &sz);
            labelw = max(labelw, sz.cx);
        }
        labelw += SC(16);
        int right = client ? client->right - pad : 0;
        int first = 1;
        p = g_st.lines;
        while (*p) {
            p = popline_next(p, &ln);
            if (ln.section) {
                /* título da seção, com o detalhe alinhado à direita */
                if (!first) y += SC(10);
                SelectObject(dc, ftitle);
                GetTextExtentPoint32W(dc, ln.lab, ln.nlab, &sz);
                int lw = sz.cx;
                if (paint) { SetTextColor(dc, pal.fg); TextOutW(dc, pad, y, ln.lab, ln.nlab); }
                SelectObject(dc, fbody);
                int rw = 0;
                if (ln.tab && ln.nval) {
                    GetTextExtentPoint32W(dc, ln.val, ln.nval, &sz);
                    rw = sz.cx;
                    if (paint) { SetTextColor(dc, pal.dim); TextOutW(dc, right - rw, y, ln.val, ln.nval); }
                }
                w = max(w, lw + (rw ? SC(24) + rw : 0));
                y += lh + SC(2);
            } else if (ln.tab) {
                /* o valor fica na coluna de todos; a barra, na ponta direita */
                int x = pad + labelw;
                GetTextExtentPoint32W(dc, ln.val, ln.nval, &sz);
                w = max(w, labelw + sz.cx + (ln.meter ? SC(16) + mw : 0));
                if (ln.meter && paint) {
                    int mx = right - mw, my = y + (lh - mh) / 2;
                    fill_round(dc, mx, my, right, my + mh, pal.border);
                    int fw = (int)(mw * ln.pct / 100.0 + 0.5);
                    /* quase cheio: vermelho, como a barra de espaço do Explorer */
                    if (fw > 0)
                        fill_round(dc, mx, my, mx + max(fw, mh), my + mh,
                                   ln.pct >= 90 ? alert_color() : D->accent);
                }
                if (paint) {
                    SetTextColor(dc, pal.dim);
                    TextOutW(dc, pad, y, ln.lab, ln.nlab);
                    SetTextColor(dc, pal.fg);
                    TextOutW(dc, x, y, ln.val, ln.nval);
                }
                y += lh;
            } else {
                GetTextExtentPoint32W(dc, ln.lab, ln.nlab, &sz);
                w = max(w, sz.cx);
                if (paint && ln.nlab) { SetTextColor(dc, pal.dim); TextOutW(dc, pad, y, ln.lab, ln.nlab); }
                y += lh;
            }
            first = 0;
        }

        /* barras (ex.: uso por núcleo) */
        if (g_st.nbars > 0) {
            y += SC(10);
            int bw = SC(16), gap = SC(8), bh = SC(48);
            if (g_st.barsLabel[0]) {
                /* mesmo estilo do título de uma seção (MON_SECTION) */
                SelectObject(dc, ftitle);
                GetTextExtentPoint32W(dc, g_st.barsLabel, (int)wcslen(g_st.barsLabel), &sz);
                if (paint) { SetTextColor(dc, pal.fg); TextOutW(dc, pad, y, g_st.barsLabel, (int)wcslen(g_st.barsLabel)); }
                w = max(w, sz.cx);
                y += sz.cy + SC(6);
            }
            SelectObject(dc, fsmall);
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
    const wchar_t *foot = L"Clique direito: opções";
    GetTextExtentPoint32W(dc, foot, (int)wcslen(foot), &sz);
    y += SC(4);
    if (paint) { SetTextColor(dc, pal.dim); TextOutW(dc, pad, y, foot, (int)wcslen(foot)); }
    w = max(w, sz.cx);
    y += sz.cy + pad;

    SelectObject(dc, of);
    DeleteObject(ftitle);
    DeleteObject(fbody);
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

    RECT ir;
    POINT cp; GetCursorPos(&cp);
    if (g_mode == 2 && g_strip && IsWindowVisible(g_strip)) {
        GetWindowRect(g_strip, &ir);
    } else {
        NOTIFYICONIDENTIFIER id = { sizeof id };
        id.hWnd = g_wnd; id.uID = 1;
        if (FAILED(Shell_NotifyIconGetRect(&id, &ir))) SetRect(&ir, cp.x, cp.y, cp.x, cp.y);
    }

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
    HMENU m  = CreatePopupMenu();
    HMENU mi = CreatePopupMenu();
    HMENU mm = CreatePopupMenu();
    HMENU mo = CreatePopupMenu();
    HMENU ms = CreatePopupMenu();
    static const DWORD ivals[] = { 1, 2, 3, 5, 10 };
    for (int i = 0; i < 5; i++) {
        wchar_t t[16];
        _snwprintf_s(t, 16, _TRUNCATE, L"%u s", ivals[i]);
        AppendMenuW(mi, MF_STRING | (g_interval == ivals[i] ? MF_CHECKED : 0),
                    CMD_IVAL_BASE + ivals[i], t);
    }
    static const struct { DWORD mode; const wchar_t *name; } modes[] = {
        { 2, L"Faixa na barra" }, { 0, L"Cilindro (bandeja)" }, { 1, L"Percentual (bandeja)" }
    };
    for (int i = 0; i < 3; i++) {
        UINT fl = MF_STRING | (g_mode == modes[i].mode ? MF_CHECKED : 0);
        AppendMenuW(mm, fl, CMD_MODE_CYL + modes[i].mode, modes[i].name);
        AppendMenuW(mo, fl, CMD_ONE_CYL + modes[i].mode, modes[i].name);
    }
    AppendMenuW(mm, MF_SEPARATOR, 0, NULL);
    AppendMenuW(mm, MF_POPUP, (UINT_PTR)mo, L"Só neste monitor");

    AppendMenuW(ms, MF_STRING | (g_stripSide == 0 ? MF_CHECKED : 0), CMD_SIDE_LEFT,  L"Esquerda");
    AppendMenuW(ms, MF_STRING | (g_stripSide == 1 ? MF_CHECKED : 0), CMD_SIDE_RIGHT, L"Direita (junto à bandeja)");

    AppendMenuW(m, MF_STRING, CMD_DETAILS, L"Detalhes");
    AppendMenuW(m, MF_STRING, CMD_TASKMGR, L"Gerenciador de Tarefas");
    AppendMenuW(m, MF_SEPARATOR, 0, NULL);
    AppendMenuW(m, MF_POPUP, (UINT_PTR)mi, L"Atualização");
    AppendMenuW(m, MF_POPUP, (UINT_PTR)mm, L"Exibição");
    AppendMenuW(m, MF_POPUP, (UINT_PTR)ms, L"Posição na barra");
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
    else if (cmd == CMD_MODE_CYL || cmd == CMD_MODE_PCT || cmd == CMD_MODE_STRIP) {
        /* vale para os cinco: na área oculta, trocar um por um fazia parecer
         * que os outros não voltavam para a barra */
        g_mode = cmd - CMD_MODE_CYL;
        mode_put_all(g_mode);
        tray_update(0);
        strip_notify_peers();
    } else if (cmd == CMD_ONE_CYL || cmd == CMD_ONE_PCT || cmd == CMD_ONE_STRIP) {
        g_mode = cmd - CMD_ONE_CYL;
        reg_put(L"IconMode", g_mode);
        tray_update(0);
    } else if (cmd == CMD_SIDE_LEFT || cmd == CMD_SIDE_RIGHT) {
        g_stripSide = cmd - CMD_SIDE_LEFT;
        shared_reg_put(L"StripSide", g_stripSide);
        if (g_mode == 2) strip_update(1);
        strip_notify_peers();
    } else if (cmd > CMD_IVAL_BASE && cmd <= CMD_IVAL_BASE + 10) {
        g_interval = cmd - CMD_IVAL_BASE;
        reg_put(L"UpdateInterval", g_interval);
        if (g_ready) SetTimer(g_wnd, TIMER_SAMPLE, g_interval * 1000, NULL);
    }
}

/* ------------------------------------------------- faixa na barra de tarefas */

static const wchar_t * const STRIP_ORDER[] = {
    L"cpu-monitor", L"gpu-monitor", L"ram-monitor", L"disk-monitor", L"net-monitor"
};
#define STRIP_COUNT ((int)(sizeof STRIP_ORDER / sizeof STRIP_ORDER[0]))

static HDC      g_sdc, g_tdc;
static HBITMAP  g_sbm, g_tbm;
static HGDIOBJ  g_sbmOrig, g_tbmOrig;
static void    *g_sbits, *g_tbits;
static int      g_sW, g_sH, g_tW, g_tH;
static HFONT    g_sfont;
static UINT     g_sfontDpi;
static int      g_sTextW, g_sDigitW;
static int      g_stripHover;
static int      g_stripCurX, g_stripCurY, g_stripCurW, g_stripCurH;
static int      g_syncPending;
static struct { int w, h, light, hover, val; UINT dpi; } g_skey;

static int strip_my_index(void)
{
    for (int i = 0; i < STRIP_COUNT; i++)
        if (wcscmp(D->appId, STRIP_ORDER[i]) == 0) return i;
    return STRIP_COUNT;
}

static void strip_peer_class(const wchar_t *appId, wchar_t *out, size_t cap)
{
    _snwprintf_s(out, cap, _TRUNCATE, L"1155dosilicon.%s.strip", appId);
}

static void strip_notify_peers(void)
{
    if (!g_msgStripSync) return;
    for (int i = 0; i < STRIP_COUNT; i++) {
        if (wcscmp(D->appId, STRIP_ORDER[i]) == 0) continue;
        wchar_t cls[96];
        strip_peer_class(STRIP_ORDER[i], cls, 96);
        HWND hw = FindWindowW(cls, NULL);
        if (hw) PostMessageW(hw, g_msgStripSync, 0, 0);
    }
}

/* Grava o modo de exibição dos cinco monitores; quem está aberto o relê no
 * strip_notify_peers(), e quem está fechado, ao abrir. */
static void mode_put_all(DWORD mode)
{
    for (int i = 0; i < STRIP_COUNT; i++) {
        wchar_t k[128];
        _snwprintf_s(k, 128, _TRUNCATE, SHARED_KEY L"\\%s", STRIP_ORDER[i]);
        RegSetKeyValueW(HKEY_CURRENT_USER, k, L"IconMode", REG_DWORD, &mode, sizeof mode);
    }
}

/* Aviso de outro monitor: a faixa dele apareceu, sumiu ou mudou de largura, ou
 * uma preferência que vale para todos (exibição, posição) mudou. */
static void peers_sync(void)
{
    g_stripSide = shared_reg_get(L"StripSide", 1, 0, 1);
    DWORD mode = reg_get(L"IconMode", 2, 0, 2);
    int changed = mode != g_mode;
    g_mode = mode;
    if (changed || g_mode == 2) tray_update(g_mode == 2);
}

static void strip_free(void)
{
    if (g_sdc && g_sbmOrig) { SelectObject(g_sdc, g_sbmOrig); g_sbmOrig = NULL; }
    if (g_sbm)   { DeleteObject(g_sbm);   g_sbm = NULL;   g_sbits = NULL; }
    if (g_sdc)   { DeleteDC(g_sdc);       g_sdc = NULL; }
    if (g_tdc && g_tbmOrig) { SelectObject(g_tdc, g_tbmOrig); g_tbmOrig = NULL; }
    if (g_tbm)   { DeleteObject(g_tbm);   g_tbm = NULL;   g_tbits = NULL; }
    if (g_tdc)   { DeleteDC(g_tdc);       g_tdc = NULL; }
    if (g_sfont) { DeleteObject(g_sfont); g_sfont = NULL; g_sfontDpi = 0; }
    g_sW = g_sH = g_tW = g_tH = 0;
    memset(&g_skey, 0, sizeof g_skey);
}

static void strip_hide(void)
{
    if (!g_strip || !IsWindowVisible(g_strip)) return;
    g_stripHover = 0;
    ShowWindow(g_strip, SW_HIDE);
    strip_notify_peers();
}

static int strip_ensure_font(UINT dpi)
{
    if (g_sfont && g_sfontDpi == dpi) return 1;
    if (g_sfont) { DeleteObject(g_sfont); g_sfont = NULL; }
    g_sfont = CreateFontW(-MulDiv(10, (int)dpi, 72), 0, 0, 0, FW_NORMAL, 0, 0, 0,
                          DEFAULT_CHARSET, OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS,
                          ANTIALIASED_QUALITY, DEFAULT_PITCH, ui_face(UI_TEXT));
    if (!g_sfont) return 0;
    g_sfontDpi = dpi;
    HDC dc = GetDC(NULL);
    HGDIOBJ of = SelectObject(dc, g_sfont);
    SIZE sz = { 0, 0 };
    g_sDigitW = 0;
    for (wchar_t c = L'0'; c <= L'9'; c++) {
        GetTextExtentPoint32W(dc, &c, 1, &sz);
        g_sDigitW = max(g_sDigitW, (int)sz.cx);
    }
    GetTextExtentPoint32W(dc, L"%", 1, &sz);
    SelectObject(dc, of);
    ReleaseDC(NULL, dc);
    g_sTextW = 3 * g_sDigitW + sz.cx + SC(2);   /* "100%" */
    return 1;
}

static int strip_ensure_dib(HDC *dc, HBITMAP *bm, HGDIOBJ *orig, void **bits, int *cw, int *ch, int w, int h)
{
    if (*bm && *cw == w && *ch == h) return 1;
    if (*dc && *orig) { SelectObject(*dc, *orig); *orig = NULL; }
    if (*bm) { DeleteObject(*bm); *bm = NULL; *bits = NULL; }
    if (!*dc) *dc = CreateCompatibleDC(NULL);
    if (!*dc) return 0;
    BITMAPINFO bi = { 0 };
    bi.bmiHeader.biSize        = sizeof bi.bmiHeader;
    bi.bmiHeader.biWidth       = w;
    bi.bmiHeader.biHeight      = -h;
    bi.bmiHeader.biPlanes      = 1;
    bi.bmiHeader.biBitCount    = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    *bm = CreateDIBSection(*dc, &bi, DIB_RGB_COLORS, bits, NULL, 0);
    if (!*bm) return 0;
    *orig = SelectObject(*dc, *bm);
    *cw = w; *ch = h;
    return 1;
}

static int strip_render(UINT dpi, int w, int h, int padX, int gap, int iw, int ih, const POINT *ptDst)
{
    int val = -1;
    if (g_ready && g_st.usage >= 0) {
        int r = (int)floor(g_st.usage + 0.5);
        if (r < 0) r = 0;
        if (r > 100) r = 100;
        val = r;
    }
    if (g_skey.w == w && g_skey.h == h && g_skey.dpi == dpi &&
        g_skey.light == g_lightBar && g_skey.hover == g_stripHover && g_skey.val == val)
        return 0;

    if (!strip_ensure_font(dpi)) return 0;
    if (!strip_ensure_dib(&g_sdc, &g_sbm, &g_sbmOrig, &g_sbits, &g_sW, &g_sH, w, h)) return 0;
    if (!strip_ensure_dib(&g_tdc, &g_tbm, &g_tbmOrig, &g_tbits, &g_tW, &g_tH, g_sTextW, h)) return 0;

    DWORD *px = (DWORD *)g_sbits;
    memset(px, 0, (size_t)w * h * sizeof *px);

    /* Fundo da pílula: alpha 1/255 (invisível) para capturar clique/hover em toda
     * a área, ou destaque suave ao passar o mouse (estilo botão da barra do Win11). */
    double rad = SC(5);
    if (g_stripHover) {
        double br = g_lightBar ? 0.0 : 1.0;
        double ba = g_lightBar ? 0.07 : 0.10;
        enum { SS = 4 };
        for (int y = 0; y < h; y++) {
            for (int x = 0; x < w; x++) {
                int hit = 0;
                for (int sy = 0; sy < SS; sy++)
                    for (int sx = 0; sx < SS; sx++)
                        if (sym_rrect(x + (sx + 0.5) / SS, y + (sy + 0.5) / SS, 0.5, 0.5, w - 0.5, h - 0.5, rad))
                            hit++;
                if (!hit) continue;
                double a = ba * hit / (SS * SS);
                DWORD c = (DWORD)(br * a * 255.0 + 0.5);
                DWORD A = (DWORD)(a * 255.0 + 0.5);
                if (A < 1) A = 1;
                if (c > A) c = A;
                px[y * w + x] = (A << 24) | (c << 16) | (c << 8) | c;
            }
        }
    } else {
        for (int y = 0; y < h; y++)
            for (int x = 0; x < w; x++)
                if (sym_rrect(x + 0.5, y + 0.5, 0.5, 0.5, w - 0.5, h - 0.5, rad))
                    px[y * w + x] = 0x01000000;
    }

    /* Símbolo vetorial do monitor */
    draw_symbol_over(px, w, h, padX, (h - ih) / 2, iw, ih, D->icon, D->accent, g_lightBar);

    /* Texto do percentual (renderizado em branco sobre preto para extrair alpha limpo) */
    memset(g_tbits, 0, (size_t)g_sTextW * h * 4);
    HGDIOBJ of = SelectObject(g_tdc, g_sfont);
    SetBkMode(g_tdc, TRANSPARENT);
    SetTextColor(g_tdc, RGB(255, 255, 255));
    wchar_t txt[16];
    if (val >= 0) _snwprintf_s(txt, 16, _TRUNCATE, L"%d%%", val);
    else          wcscpy_s(txt, 16, L"\x2014");
    /* Encostado no símbolo, para o número não parecer do monitor vizinho. Os
     * algarismos da Segoe UI têm larguras diferentes: cada um ocupa uma célula
     * fixa, e o "%" só anda quando muda a quantidade de algarismos. */
    RECT tr = { 0, 0, g_sTextW, h };
    for (const wchar_t *c = txt; *c; c++) {
        int digit = *c >= L'0' && *c <= L'9';
        tr.right = digit ? tr.left + g_sDigitW : g_sTextW;
        DrawTextW(g_tdc, c, 1, &tr, (digit ? DT_CENTER : DT_LEFT) | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP);
        tr.left = tr.right;
    }
    GdiFlush();
    SelectObject(g_tdc, of);

    RGBf fg = rgbf(g_lightBar ? RGB(24, 24, 24) : RGB(245, 245, 245));
    const BYTE *tp = (const BYTE *)g_tbits;
    int tx0 = padX + iw + gap;
    for (int y = 0; y < h; y++) {
        for (int x = 0; x < g_sTextW; x++) {
            int dx = tx0 + x;
            if (dx < 0 || dx >= w) continue;
            BYTE cov = tp[(y * g_sTextW + x) * 4 + 1];
            if (!cov) continue;
            double sa = cov / 255.0;
            double sr = fg.r * sa, sg = fg.g * sa, sb = fg.b * sa;
            DWORD dp = px[y * w + dx];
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
            px[y * w + dx] = ((DWORD)(oa * 255.0 + 0.5) << 24) |
                             ((DWORD)(or_ * 255.0 + 0.5) << 16) |
                             ((DWORD)(og_ * 255.0 + 0.5) << 8) |
                             (DWORD)(ob_ * 255.0 + 0.5);
        }
    }

    POINT ptSrc = { 0, 0 };
    SIZE sz = { w, h };
    BLENDFUNCTION bf = { AC_SRC_OVER, 0, 255, AC_SRC_ALPHA };
    HDC hdcScr = GetDC(NULL);
    UpdateLayeredWindow(g_strip, hdcScr, (POINT *)ptDst, &sz, g_sdc, &ptSrc, 0, &bf, ULW_ALPHA);
    ReleaseDC(NULL, hdcScr);

    g_skey.w = w; g_skey.h = h; g_skey.dpi = dpi;
    g_skey.light = g_lightBar; g_skey.hover = g_stripHover; g_skey.val = val;
    return 1;
}

static int strip_is_fullscreen(HWND tb, const RECT *monRect)
{
    /* Não usar QUNS_BUSY: no Windows 11 ele dispara em situações normais (Focus Assist,
     * apps UWP, outro monitor). Confiar só em D3D exclusivo ou janela ativa cobrindo o monitor. */
    QUERY_USER_NOTIFICATION_STATE quns;
    if (SUCCEEDED(SHQueryUserNotificationState(&quns)) &&
        quns == QUNS_RUNNING_D3D_FULL_SCREEN)
        return 1;

    HWND fg = GetForegroundWindow();
    if (!fg || fg == tb || fg == g_strip || fg == g_popup || !IsWindowVisible(fg) || IsIconic(fg))
        return 0;

    if (GetWindowLongPtrW(fg, GWL_EXSTYLE) & WS_EX_TOOLWINDOW)
        return 0;

    wchar_t cls[64] = { 0 };
    GetClassNameW(fg, cls, 64);
    if (wcscmp(cls, L"Shell_TrayWnd") == 0 ||
        wcscmp(cls, L"Shell_SecondaryTrayWnd") == 0 ||
        wcscmp(cls, L"Progman") == 0 ||
        wcscmp(cls, L"WorkerW") == 0 ||
        wcscmp(cls, L"Windows.UI.Core.CoreWindow") == 0 ||
        wcscmp(cls, L"XamlExplorerHostIslandWindow") == 0 ||
        wcsncmp(cls, L"1155dosilicon.", 14) == 0)
        return 0;

    RECT fr;
    if (FAILED(DwmGetWindowAttribute(fg, DWMWA_EXTENDED_FRAME_BOUNDS, &fr, sizeof fr))) {
        if (!GetWindowRect(fg, &fr)) return 0;
    }
    if (fr.left <= monRect->left && fr.top <= monRect->top &&
        fr.right >= monRect->right && fr.bottom >= monRect->bottom)
        return 1;
    return 0;
}

static void strip_ensure_above(HWND tb)
{
    for (HWND hw = GetWindow(g_strip, GW_HWNDPREV); hw; hw = GetWindow(hw, GW_HWNDPREV)) {
        if (hw == tb) {
            SetWindowPos(g_strip, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOACTIVATE | SWP_NOMOVE | SWP_NOSIZE);
            return;
        }
    }
}

static void strip_update(int forcePos)
{
    if (g_mode != 2 || !g_strip) return;
    theme_refresh();

    HWND tb = FindWindowW(L"Shell_TrayWnd", NULL);
    if (!tb || !IsWindowVisible(tb)) { strip_hide(); return; }
    RECT tr;
    if (!GetWindowRect(tb, &tr)) { strip_hide(); return; }

    HMONITOR mon = MonitorFromWindow(tb, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi = { sizeof mi };
    if (!GetMonitorInfoW(mon, &mi)) { strip_hide(); return; }

    int tbW = tr.right - tr.left, tbH = tr.bottom - tr.top;
    if (tbW < 100 || tbH < 20 ||
        tr.top >= mi.rcMonitor.bottom - 4 || tr.bottom <= mi.rcMonitor.top + 4) {
        strip_hide();
        return;
    }
    if (strip_is_fullscreen(tb, &mi.rcMonitor)) {
        strip_hide();
        return;
    }

    UINT dpi = GetDpiForWindow(tb);
    if (!dpi) dpi = GetDpiForSystem();
    if (!strip_ensure_font(dpi)) return;

    int bw, bh;
    symbol_base_size(D->icon, &bw, &bh);
    int iw = SC(bw), ih = SC(bh);
    int padX = SC(6), gap = SC(5);
    int w = padX + iw + gap + g_sTextW + padX;
    int h = tbH - SC(8);
    if (h < SC(26)) h = SC(26);
    if (h > SC(40)) h = SC(40);

    int y = tr.top + (tbH - h) / 2;
    int pgap = SC(2);
    int myIdx = strip_my_index();
    int x;

    if (g_stripSide == 0) {
        /* Esquerda da barra (espaço livre na barra centralizada do Win11) */
        int x0 = tr.left + SC(10);
        DWORD widgets = 0, sz = sizeof widgets;
        if (RegGetValueW(HKEY_CURRENT_USER, ADV_KEY, L"TaskbarDa",
                         RRF_RT_REG_DWORD, NULL, &widgets, &sz) == ERROR_SUCCESS && widgets == 1)
            x0 += SC(156);
        for (int k = 0; k < myIdx; k++) {
            wchar_t cls[96];
            strip_peer_class(STRIP_ORDER[k], cls, 96);
            HWND hw = FindWindowW(cls, NULL);
            if (hw && IsWindowVisible(hw)) {
                RECT r;
                if (GetWindowRect(hw, &r) && r.right > r.left)
                    x0 += (r.right - r.left) + pgap;
            }
        }
        x = x0;
    } else {
        /* Direita da barra, logo à esquerda da área da bandeja/relógio */
        int right = tr.right - SC(220);
        HWND tn = FindWindowExW(tb, NULL, L"TrayNotifyWnd", NULL);
        if (tn && IsWindowVisible(tn)) {
            RECT tnr;
            if (GetWindowRect(tn, &tnr) && tnr.left > tr.left + SC(100) && tnr.left < tr.right)
                right = tnr.left - SC(8);
        }
        for (int k = STRIP_COUNT - 1; k > myIdx; k--) {
            wchar_t cls[96];
            strip_peer_class(STRIP_ORDER[k], cls, 96);
            HWND hw = FindWindowW(cls, NULL);
            if (hw && IsWindowVisible(hw)) {
                RECT r;
                if (GetWindowRect(hw, &r) && r.right > r.left)
                    right -= (r.right - r.left) + pgap;
            }
        }
        x = right - w;
    }
    if (x < tr.left + SC(4)) x = tr.left + SC(4);
    if (x + w > tr.right - SC(4)) x = tr.right - w - SC(4);

    int wasVis = IsWindowVisible(g_strip);
    int oldW = g_stripCurW;
    POINT pt = { x, y };
    strip_render(dpi, w, h, padX, gap, iw, ih, &pt);

    if (!wasVis) {
        SetWindowPos(g_strip, HWND_TOPMOST, x, y, w, h, SWP_NOACTIVATE | SWP_SHOWWINDOW);
        g_stripCurX = x; g_stripCurY = y; g_stripCurW = w; g_stripCurH = h;
        strip_notify_peers();
    } else if (forcePos || x != g_stripCurX || y != g_stripCurY || w != g_stripCurW || h != g_stripCurH) {
        SetWindowPos(g_strip, HWND_TOPMOST, x, y, w, h, SWP_NOACTIVATE);
        g_stripCurX = x; g_stripCurY = y; g_stripCurW = w; g_stripCurH = h;
        if (w != oldW) strip_notify_peers();
    } else {
        strip_ensure_above(tb);
    }
}

static void CALLBACK fg_win_event(HWINEVENTHOOK hook, DWORD ev, HWND hwnd,
                                  LONG obj, LONG child, DWORD tid, DWORD time)
{
    (void)hook; (void)ev; (void)hwnd; (void)obj; (void)child; (void)tid; (void)time;
    if (g_mode == 2 && g_wnd && !g_syncPending) {
        g_syncPending = 1;
        PostMessageW(g_wnd, WM_STRIP_SYNC, 0, 0);
    }
}

static LRESULT CALLBACK strip_proc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    if (msg == g_msgStripSync && msg) {
        peers_sync();
        return 0;
    }
    switch (msg) {
    case WM_MOUSEMOVE:
        if (!g_stripHover) {
            g_stripHover = 1;
            TRACKMOUSEEVENT tme = { sizeof tme, TME_LEAVE, h, 0 };
            TrackMouseEvent(&tme);
            strip_update(0);
        }
        return 0;
    case WM_MOUSELEAVE:
        if (g_stripHover) {
            g_stripHover = 0;
            strip_update(0);
        }
        return 0;
    case WM_LBUTTONUP:
        popup_toggle();
        return 0;
    case WM_RBUTTONUP: {
        POINT pt;
        GetCursorPos(&pt);
        show_menu(pt.x, pt.y);
        return 0;
    }
    case WM_MOUSEACTIVATE:
        return MA_NOACTIVATE;
    }
    return DefWindowProcW(h, msg, wp, lp);
}

static LRESULT CALLBACK main_proc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    if (msg == g_msgTaskbarCreated && msg) {   /* Explorer reiniciou */
        tray_update(1);
        return 0;
    }
    if (msg == g_msgStripSync && msg) {
        peers_sync();
        return 0;
    }
    switch (msg) {
    case WM_TIMER:
        if (wp == TIMER_SAMPLE) do_sample();
        else if (wp == TIMER_RETRY) try_init();
        return 0;
    case WM_STRIP_SYNC:
        g_syncPending = 0;
        if (g_mode == 2) strip_update(0);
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
        if (g_trayAdded) { Shell_NotifyIconW(NIM_DELETE, &g_nid); g_trayAdded = 0; }
        strip_hide();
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
            /* seção vira "## Título  Detalhe"; barra vira "Rótulo  [42%]  Texto" */
            static wchar_t txt[8192];
            txt[0] = 0;
            PopLine ln;
            for (const wchar_t *p = st.lines; *p; ) {
                p = popline_next(p, &ln);
                appendf(txt, 8192, L"%s%.*s", ln.section ? L"## " : L"", ln.nlab, ln.lab);
                if (ln.tab) {
                    if (ln.meter) appendf(txt, 8192, L"  [%.0f%%]", ln.pct);
                    appendf(txt, 8192, L"  %.*s", ln.nval, ln.val);
                }
                appendf(txt, 8192, L"\n");
            }
            out_w(txt);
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
    QueryPerformanceFrequency(&g_qpf);
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

    if (cmdline && wcsstr(cmdline, L"--dump")) return run_dump();

    wchar_t mx[96];
    _snwprintf_s(mx, 96, _TRUNCATE, L"Local\\1155dosilicon.%s", d->appId);
    HANDLE mutex = CreateMutexW(NULL, TRUE, mx);
    if (GetLastError() == ERROR_ALREADY_EXISTS) return 0;   /* já está rodando */

    g_interval  = reg_get(L"UpdateInterval", 1, 1, 10);
    g_mode      = reg_get(L"IconMode", 2, 0, 2);
    g_stripSide = shared_reg_get(L"StripSide", 1, 0, 1);
    theme_init();

    wchar_t wcls[96], pcls[96], scls[96];
    _snwprintf_s(wcls, 96, _TRUNCATE, L"1155dosilicon.%s", d->appId);
    _snwprintf_s(pcls, 96, _TRUNCATE, L"1155dosilicon.%s.popup", d->appId);
    strip_peer_class(d->appId, scls, 96);
    HICON appBig = (HICON)LoadImageW(hi, MAKEINTRESOURCEW(1), IMAGE_ICON,
                                     GetSystemMetrics(SM_CXICON), GetSystemMetrics(SM_CYICON), LR_SHARED);
    HICON appSm  = (HICON)LoadImageW(hi, MAKEINTRESOURCEW(1), IMAGE_ICON,
                                     GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), LR_SHARED);

    WNDCLASSEXW wc = { sizeof wc };
    wc.lpfnWndProc = main_proc;
    wc.hInstance = hi;
    wc.hIcon = appBig;
    wc.hIconSm = appSm;
    wc.lpszClassName = wcls;
    RegisterClassExW(&wc);

    WNDCLASSEXW pc = { sizeof pc };
    pc.lpfnWndProc = popup_proc;
    pc.hInstance = hi;
    pc.hIcon = appBig;
    pc.hIconSm = appSm;
    pc.hCursor = LoadCursorW(NULL, IDC_ARROW);
    pc.lpszClassName = pcls;
    pc.style = CS_DROPSHADOW;
    RegisterClassExW(&pc);

    WNDCLASSEXW sc = { sizeof sc };
    sc.lpfnWndProc = strip_proc;
    sc.hInstance = hi;
    sc.hIcon = appBig;
    sc.hIconSm = appSm;
    sc.hCursor = LoadCursorW(NULL, IDC_HAND);
    sc.lpszClassName = scls;
    RegisterClassExW(&sc);

    g_msgTaskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");
    g_msgStripSync      = RegisterWindowMessageW(L"1155dosilicon.StripSync");
    g_wnd = CreateWindowExW(0, wc.lpszClassName, d->appId, 0, 0, 0, 0, 0, NULL, NULL, hi, NULL);
    g_popup = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_TOPMOST, pc.lpszClassName, d->label,
                              WS_POPUP | WS_BORDER, 0, 0, 300, 200, NULL, NULL, hi, NULL);
    g_strip = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_NOACTIVATE | WS_EX_LAYERED,
                              sc.lpszClassName, d->label, WS_POPUP,
                              0, 0, 1, 1, NULL, NULL, hi, NULL);
    DWORD corner = 2; /* DWMWCP_ROUND */
    DwmSetWindowAttribute(g_popup, 33 /* DWMWA_WINDOW_CORNER_PREFERENCE */, &corner, sizeof corner);
    BOOL dark = !light_theme(L"AppsUseLightTheme");
    DwmSetWindowAttribute(g_popup, 20 /* DWMWA_USE_IMMERSIVE_DARK_MODE */, &dark, sizeof dark);
    /* se rodar elevado, o Explorer e os outros monitores (sem elevação) precisam falar conosco */
    ChangeWindowMessageFilterEx(g_wnd, g_msgTaskbarCreated, MSGFLT_ALLOW, NULL);
    ChangeWindowMessageFilterEx(g_wnd, WM_TRAY, MSGFLT_ALLOW, NULL);
    ChangeWindowMessageFilterEx(g_wnd, g_msgStripSync, MSGFLT_ALLOW, NULL);
    ChangeWindowMessageFilterEx(g_strip, g_msgStripSync, MSGFLT_ALLOW, NULL);

    g_fgHook = SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND, NULL,
                               fg_win_event, 0, 0, WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);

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
    if (g_fgHook) { UnhookWinEvent(g_fgHook); g_fgHook = NULL; }
    if (g_strip) { DestroyWindow(g_strip); g_strip = NULL; }
    strip_free();
    if (D->shutdown) D->shutdown();
    if (g_icon) DestroyIcon(g_icon);
    icon_bitmaps_free();
    if (g_themeEv) CloseHandle(g_themeEv);
    if (g_themeKey) RegCloseKey(g_themeKey);
    if (mutex) { ReleaseMutex(mutex); CloseHandle(mutex); }
    return 0;
}
