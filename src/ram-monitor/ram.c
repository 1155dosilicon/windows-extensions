/* RAM Monitor para a bandeja do Windows 11.
 *
 * Uso: GlobalMemoryStatusEx dá o total físico visível ao Windows e o
 * disponível (lista em espera + livre). Uso = (total - disponível) / total.
 *
 * Composição (PDH, contadores "Memory"): em espera (as três prioridades do
 * standby), modificada e livre. Confirmada, pools e cache vêm de
 * GetPerformanceInfo. Paginação: "Pages Input/sec" e "Pages Output/sec", que o
 * PDH calcula como Δpáginas / Δt entre duas coletas (uma por amostra).
 *
 * Hardware (tipo, velocidade, slots): tabelas SMBIOS tipo 17 (Memory Device),
 * lidas com GetSystemFirmwareTable('RSMB'), sem administrador. */
#include "../common/mon.h"
#include <pdh.h>
#include <pdhmsg.h>
#include <psapi.h>
#include <stdio.h>
#include <stdlib.h>
#include <wchar.h>

#define MAX_MODULES 32

typedef struct {
    wchar_t locator[32];
    double  bytes;
    int     speed;              /* MT/s configurado (ou máximo do módulo) */
} Module;

static struct {
    double installed;           /* GetPhysicallyInstalledSystemMemory (bytes) */
    /* SMBIOS */
    int    slots, nmod, speed, maxSpeed;
    wchar_t type[16], form[16];
    Module mod[MAX_MODULES];

    PDH_HQUERY   q;
    PDH_HCOUNTER cStandby[3], cModified, cFree, cPgIn, cPgOut;

    double total;
    Field used, avail, standby, modified, freeb, commit, commitLimit, commitPeak;
    Field paged, nonpaged, cache, pgIn, pgOut;
} R;

/* -------------------------------------------------------------- SMBIOS */

typedef struct {
    BYTE  Used20CallingMethod, MajorVersion, MinorVersion, DmiRevision;
    DWORD Length;
    BYTE  Data[1];
} RawSMBIOS;

/* n-ésima string (1..) da área de strings de uma estrutura SMBIOS */
static void smb_str(const BYTE *s, const BYTE *end, BYTE n, wchar_t *out, size_t cap)
{
    out[0] = 0;
    if (!n) return;
    for (BYTE i = 1; s < end && *s; i++) {
        const BYTE *e = s;
        while (e < end && *e) e++;
        if (i == n) {
            char tmp[64];
            size_t len = (size_t)(e - s) < sizeof tmp - 1 ? (size_t)(e - s) : sizeof tmp - 1;
            memcpy(tmp, s, len);
            tmp[len] = 0;
            MultiByteToWideChar(CP_ACP, 0, tmp, -1, out, (int)cap);
            /* tira espaços nas pontas */
            size_t k = wcslen(out);
            while (k && out[k - 1] == L' ') out[--k] = 0;
            size_t b = 0;
            while (out[b] == L' ') b++;
            if (b) memmove(out, out + b, (k - b + 1) * sizeof(wchar_t));
            return;
        }
        s = e + 1;
    }
}

static WORD  rd16(const BYTE *p) { return (WORD)(p[0] | (p[1] << 8)); }
static DWORD rd32(const BYTE *p) { return (DWORD)p[0] | ((DWORD)p[1] << 8) | ((DWORD)p[2] << 16) | ((DWORD)p[3] << 24); }

static const wchar_t *mem_type(BYTE t)
{
    switch (t) {
    case 0x0F: return L"SDRAM";
    case 0x12: return L"DDR";
    case 0x13: case 0x14: return L"DDR2";
    case 0x18: return L"DDR3";
    case 0x1A: return L"DDR4";
    case 0x1B: return L"LPDDR";
    case 0x1C: return L"LPDDR2";
    case 0x1D: return L"LPDDR3";
    case 0x1E: return L"LPDDR4";
    case 0x20: return L"HBM";
    case 0x21: return L"HBM2";
    case 0x22: return L"DDR5";
    case 0x23: return L"LPDDR5";
    case 0x24: return L"HBM3";
    }
    return NULL;
}

static const wchar_t *form_factor(BYTE f)
{
    switch (f) {
    case 0x09: return L"DIMM";
    case 0x0D: return L"SODIMM";
    case 0x0F: return L"FB-DIMM";
    case 0x0B: return L"soldada";
    case 0x10: return L"soldada";
    }
    return NULL;
}

static void read_smbios(void)
{
    UINT sz = GetSystemFirmwareTable('RSMB', 0, NULL, 0);
    if (!sz) return;
    RawSMBIOS *t = malloc(sz);
    if (!t) return;
    if (GetSystemFirmwareTable('RSMB', 0, t, sz) != sz || t->Length > sz - offsetof(RawSMBIOS, Data)) {
        free(t);
        return;
    }
    const BYTE *p = t->Data, *end = t->Data + t->Length;
    while (p + 4 <= end) {
        BYTE type = p[0], len = p[1];
        if (len < 4 || p + len > end) break;
        /* fim da área de strings: dois zeros seguidos */
        const BYTE *s = p + len, *n = s;
        while (n + 1 < end && (n[0] || n[1])) n++;
        n += 2;

        if (type == 17 && len >= 0x15) {
            R.slots++;
            WORD size = rd16(p + 0x0C);
            double bytes = 0;
            if (size == 0x7FFF && len >= 0x20) bytes = (double)(rd32(p + 0x1C) & 0x7FFFFFFF) * 1048576.0;
            else if (size != 0 && size != 0xFFFF)
                bytes = (size & 0x8000) ? (double)(size & 0x7FFF) * 1024.0 : (double)size * 1048576.0;

            if (bytes > 0 && R.nmod < MAX_MODULES) {
                Module *m = &R.mod[R.nmod++];
                m->bytes = bytes;
                smb_str(s, end, p[0x10], m->locator, 32);
                int speed = 0, cfg = 0;
                if (len >= 0x17) speed = rd16(p + 0x15);
                if (speed == 0xFFFF && len >= 0x58) speed = (int)rd32(p + 0x54);
                if (len >= 0x22) cfg = rd16(p + 0x20);
                if (cfg == 0xFFFF && len >= 0x5C) cfg = (int)rd32(p + 0x58);
                m->speed = cfg > 0 ? cfg : speed;
                if (speed > R.maxSpeed) R.maxSpeed = speed;
                if (m->speed > 0 && (R.speed == 0 || m->speed < R.speed)) R.speed = m->speed;
                const wchar_t *mt = mem_type(p[0x12]);
                if (mt && !R.type[0]) wcscpy_s(R.type, 16, mt);
                const wchar_t *ff = form_factor(p[0x0E]);
                if (ff && !R.form[0]) wcscpy_s(R.form, 16, ff);
            }
        }
        if (type == 127) break;   /* fim da tabela */
        p = n;
    }
    free(t);
}

/* ---------------------------------------------------------- ciclo de vida */

static void ram_shutdown(void)
{
    if (R.q) PdhCloseQuery(R.q);
    R.q = NULL;
}

static PDH_HCOUNTER add(const wchar_t *path)
{
    PDH_HCOUNTER c;
    return PdhAddEnglishCounterW(R.q, path, 0, &c) == ERROR_SUCCESS ? c : NULL;
}

static int ram_init(void)
{
    ram_shutdown();
    memset(&R, 0, sizeof R);
    ULONGLONG kb = 0;
    if (GetPhysicallyInstalledSystemMemory(&kb)) R.installed = (double)kb * 1024.0;
    read_smbios();
    if (PdhOpenQueryW(NULL, 0, &R.q) == ERROR_SUCCESS) {
        R.cStandby[0] = add(L"\\Memory\\Standby Cache Core Bytes");
        R.cStandby[1] = add(L"\\Memory\\Standby Cache Normal Priority Bytes");
        R.cStandby[2] = add(L"\\Memory\\Standby Cache Reserve Bytes");
        R.cModified   = add(L"\\Memory\\Modified Page List Bytes");
        R.cFree       = add(L"\\Memory\\Free & Zero Page List Bytes");
        R.cPgIn       = add(L"\\Memory\\Pages Input/sec");
        R.cPgOut      = add(L"\\Memory\\Pages Output/sec");
        PdhCollectQueryData(R.q);
    } else {
        R.q = NULL;
    }
    MEMORYSTATUSEX ms = { sizeof ms };
    return GlobalMemoryStatusEx(&ms);
}

static int pdh_value(PDH_HCOUNTER c, double *v)
{
    PDH_FMT_COUNTERVALUE fv;
    if (!c || PdhGetFormattedCounterValue(c, PDH_FMT_DOUBLE | PDH_FMT_NOCAP100, NULL, &fv) != ERROR_SUCCESS)
        return 0;
    if (fv.CStatus != PDH_CSTATUS_VALID_DATA && fv.CStatus != PDH_CSTATUS_NEW_DATA) return 0;
    *v = fv.doubleValue;
    return 1;
}

static void ram_sample(double dt, MonState *st)
{
    (void)dt;   /* as taxas (paginação) são Δ/Δt calculados pelo PDH entre as coletas */

    MEMORYSTATUSEX ms = { sizeof ms };
    int ok = GlobalMemoryStatusEx(&ms) && ms.ullTotalPhys > 0;
    if (ok) R.total = (double)ms.ullTotalPhys;
    field_set(&R.used, ok, (double)(ms.ullTotalPhys - ms.ullAvailPhys));
    field_set(&R.avail, ok, (double)ms.ullAvailPhys);

    PERFORMANCE_INFORMATION pi = { sizeof pi };
    ok = GetPerformanceInfo(&pi, sizeof pi);
    double pg = (double)pi.PageSize;
    field_set(&R.commit, ok, (double)pi.CommitTotal * pg);
    field_set(&R.commitLimit, ok, (double)pi.CommitLimit * pg);
    field_set(&R.commitPeak, ok, (double)pi.CommitPeak * pg);
    field_set(&R.paged, ok, (double)pi.KernelPaged * pg);
    field_set(&R.nonpaged, ok, (double)pi.KernelNonpaged * pg);
    field_set(&R.cache, ok, (double)pi.SystemCache * pg);

    /* leitura antes do field_set: a ordem de avaliação dos argumentos não é definida */
    double sb = 0, v = 0, md = 0, fr = 0, in = 0, out = 0;
    int okSb = 0, okMd = 0, okFr = 0, okIn = 0, okOut = 0;
    if (R.q && PdhCollectQueryData(R.q) == ERROR_SUCCESS) {
        okSb = 1;
        for (int i = 0; i < 3; i++) {
            if (pdh_value(R.cStandby[i], &v)) sb += v;
            else okSb = 0;
        }
        okMd = pdh_value(R.cModified, &md);
        okFr = pdh_value(R.cFree, &fr);
        okIn = pdh_value(R.cPgIn, &in);
        okOut = pdh_value(R.cPgOut, &out);
    }
    field_set(&R.standby, okSb, sb);
    field_set(&R.modified, okMd, md);
    field_set(&R.freeb, okFr, fr);
    field_set(&R.pgIn, okIn, in);
    field_set(&R.pgOut, okOut, out);

    /* --- texto --- */
    wchar_t s1[64], s2[64], s3[64];
    wchar_t *L = st->lines;
    const size_t K = _countof(st->lines);

    double pct = field_ok(&R.used) && R.total > 0 ? R.used.v * 100.0 / R.total : -1;
    st->usage = pct;

    fmt_bytes(s2, 64, R.installed > 0 ? R.installed : R.total);
    if (R.type[0]) _snwprintf_s(st->title, 128, _TRUNCATE, L"Memória %s %s", s2, R.type);
    else           _snwprintf_s(st->title, 128, _TRUNCATE, L"Memória %s", s2);

    /* uso */
    appendf(L, K, MON_SECTION L"Uso\n");
    fmt_bytes(s2, 64, R.total);
    if (field_ok(&R.used)) {
        fmt_bytes(s1, 64, R.used.v);
        appendf(L, K, L"Em uso\t" MON_METER L"%.1f" MON_METER L"%s de %s\n", pct, s1, s2);
    } else appendf(L, K, L"Em uso\t%s de %s\n", field_missing(&R.used), s2);
    if (field_ok(&R.avail)) fmt_bytes(s1, 64, R.avail.v); else wcscpy_s(s1, 64, field_missing(&R.avail));
    appendf(L, K, L"Disponível\t%s\n", s1);
    if (field_ok(&R.standby)) fmt_bytes(s1, 64, R.standby.v); else wcscpy_s(s1, 64, field_missing(&R.standby));
    appendf(L, K, L"Em espera (cache)\t%s\n", s1);
    if (field_ok(&R.freeb)) fmt_bytes(s1, 64, R.freeb.v); else wcscpy_s(s1, 64, field_missing(&R.freeb));
    appendf(L, K, L"Livre\t%s\n", s1);
    if (field_ok(&R.modified)) fmt_bytes(s1, 64, R.modified.v); else wcscpy_s(s1, 64, field_missing(&R.modified));
    appendf(L, K, L"Modificada\t%s\n", s1);

    /* sistema: memória virtual, cache e paginação */
    appendf(L, K, MON_SECTION L"Sistema\n");
    if (field_ok(&R.commit)) {
        fmt_bytes(s1, 64, R.commit.v);
        fmt_bytes(s2, 64, R.commitLimit.v);
        fmt_bytes(s3, 64, R.commitPeak.v);
        if (R.commitLimit.v > 0)
            appendf(L, K, L"Confirmada\t" MON_METER L"%.1f" MON_METER L"%s de %s \x00B7 pico %s\n",
                    R.commit.v * 100.0 / R.commitLimit.v, s1, s2, s3);
        else
            appendf(L, K, L"Confirmada\t%s de %s \x00B7 pico %s\n", s1, s2, s3);
        fmt_bytes(s1, 64, R.cache.v);
        appendf(L, K, L"Cache do sistema\t%s\n", s1);
        fmt_bytes(s1, 64, R.paged.v);
        fmt_bytes(s2, 64, R.nonpaged.v);
        appendf(L, K, L"Pool\tpaginado %s \x00B7 não paginado %s\n", s1, s2);
    } else {
        appendf(L, K, L"Confirmada\t%s\n", field_missing(&R.commit));
    }
    fmt_field(s1, 64, &R.pgIn, L"%.0f");
    fmt_field(s2, 64, &R.pgOut, L"%.0f");
    appendf(L, K, L"Paginação\t%s entrando \x00B7 %s saindo (páginas/s)\n", s1, s2);

    /* hardware (SMBIOS) */
    s1[0] = 0;
    if (R.type[0]) appendf(s1, 64, L"%s", R.type);
    if (R.speed > 0) appendf(s1, 64, L"%s%d MT/s", s1[0] ? L" \x00B7 " : L"", R.speed);
    if (R.maxSpeed > R.speed) appendf(s1, 64, L" (máx %d)", R.maxSpeed);
    appendf(L, K, MON_SECTION L"Hardware\t%s\n", R.nmod > 0 ? s1 : L"");
    if (R.nmod > 0) {
        appendf(L, K, L"Slots usados\t%d de %d%s%s\n", R.nmod, R.slots, R.form[0] ? L" \x00B7 " : L"", R.form);
        for (int i = 0; i < R.nmod; i++) {
            fmt_bytes(s1, 64, R.mod[i].bytes);
            if (R.mod[i].speed > 0) appendf(L, K, L"%s\t%s \x00B7 %d MT/s\n", R.mod[i].locator[0] ? R.mod[i].locator : L"?", s1, R.mod[i].speed);
            else                    appendf(L, K, L"%s\t%s\n", R.mod[i].locator[0] ? R.mod[i].locator : L"?", s1);
        }
    } else {
        appendf(L, K, L"Módulos\tN/A\n");
    }
    if (R.installed > R.total && R.total > 0) {
        fmt_bytes(s1, 64, R.installed - R.total);
        appendf(L, K, L"Reservada (hardware)\t%s\n", s1);
    }
    size_t len = wcslen(L);
    if (len && L[len - 1] == L'\n') L[len - 1] = 0;

    /* tooltip */
    if (pct >= 0) _snwprintf_s(s1, 64, _TRUNCATE, L"%.0f%%", pct); else wcscpy_s(s1, 64, field_missing(&R.used));
    wchar_t u[32] = L"\x2014", t[32], a[32] = L"\x2014";
    if (field_ok(&R.used)) fmt_bytes(u, 32, R.used.v);
    fmt_bytes(t, 32, R.total);
    if (field_ok(&R.avail)) fmt_bytes(a, 32, R.avail.v);
    _snwprintf_s(st->tip, 128, _TRUNCATE, L"RAM  %s\nEm uso  %s / %s\nDisponível  %s", s1, u, t, a);
}

static void ram_dump(void (*out)(const wchar_t *))
{
    wchar_t b[256];
    _snwprintf_s(b, 256, _TRUNCATE, L"instalada=%.0f visível=%.0f\n", R.installed, R.total);
    out(b);
    _snwprintf_s(b, 256, _TRUNCATE, L"SMBIOS: %d slots, %d módulos, tipo \"%s\", forma \"%s\", %d MT/s (máx %d)\n",
                 R.slots, R.nmod, R.type, R.form, R.speed, R.maxSpeed);
    out(b);
    for (int i = 0; i < R.nmod; i++) {
        _snwprintf_s(b, 256, _TRUNCATE, L"  \"%s\" %.0f bytes %d MT/s\n", R.mod[i].locator, R.mod[i].bytes, R.mod[i].speed);
        out(b);
    }
    _snwprintf_s(b, 256, _TRUNCATE,
                 L"standby=%.0f modificada=%.0f livre=%.0f páginas/s in=%.1f out=%.1f\n",
                 R.standby.v, R.modified.v, R.freeb.v, R.pgIn.v, R.pgOut.v);
    out(b);
}

static const MonDesc DESC = {
    L"ram-monitor", L"RAM", RGB(169, 0, 255), MON_ICON_RAM,
    L"RAM: falha ao ler a memória \x2014 nova tentativa em 10 s",
    ram_init, ram_sample, ram_shutdown, ram_dump,
};

int WINAPI wWinMain(HINSTANCE hi, HINSTANCE prev, LPWSTR cmd, int show)
{
    (void)prev; (void)show;
    return mon_run(&DESC, hi, cmd);
}
