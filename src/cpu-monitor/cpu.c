/* CPU Monitor para a bandeja do Windows 11.
 *
 * Uso: o kernel mantém, por processador lógico, os tempos acumulados ocioso,
 * kernel e usuário (NtQuerySystemInformation, SystemProcessorPerformanceInformation,
 * em 100 ns). Uso = 1 - Δocioso / (Δkernel + Δusuário). Exato no intervalo, sem filtro.
 *
 * Com o PawnIO instalado (driver aberto) lê os MSRs da Intel:
 *   temperatura   IA32_THERM_STATUS / IA32_PACKAGE_THERM_STATUS + Tjmax
 *   energia       RAPL (PKG/PP0_ENERGY_STATUS), Δjoules / Δt
 *   frequência    APERF/MPERF (média efetiva no intervalo, só tempo ativo)
 *   tensão        IA32_PERF_STATUS (VID) */
#include "../common/mon.h"
#include <winternl.h>
#include <pdh.h>
#include <pdhmsg.h>
#include <powerbase.h>
#include <shellapi.h>
#include <psapi.h>
#include <stdio.h>
#include <stdlib.h>
#include <wchar.h>
#include "msr.h"

#define MAXCPU MON_MAX_BARS

#define MSR_PLATFORM_INFO          0x0CE
#define MSR_MPERF                  0x0E7
#define MSR_APERF                  0x0E8
#define MSR_PERF_STATUS            0x198
#define MSR_THERM_STATUS           0x19C
#define MSR_TEMPERATURE_TARGET     0x1A2
#define MSR_PACKAGE_THERM_STATUS   0x1B1
#define MSR_RAPL_POWER_UNIT        0x606
#define MSR_PKG_ENERGY_STATUS      0x611
#define MSR_PP0_ENERGY_STATUS      0x639

typedef struct {
    LARGE_INTEGER IdleTime, KernelTime, UserTime, DpcTime, InterruptTime;
    ULONG InterruptCount;
} SPPI;

typedef struct {
    ULONG Number, MaxMhz, CurrentMhz, MhzLimit, MaxIdleState, CurrentIdleState;
} PPI;

typedef NTSTATUS (NTAPI *NtQSI_t)(ULONG, PVOID, ULONG, PULONG);

static struct {
    wchar_t name[128];
    int     ncpu, ncore;
    int     coreCpu[MAXCPU];          /* 1º processador lógico de cada núcleo físico */
    double  baseMhz;
    NtQSI_t ntqsi;
    SPPI    prev[MAXCPU];
    int     prevOk;

    PDH_HQUERY   q;
    PDH_HCOUNTER cPerf, cUtil;

    MsrStatus msr;
    double  tjmax, energyUnit, msrBaseMhz;
    ULONG64 prevPkgE, prevPp0E, prevAperf[MAXCPU], prevMperf[MAXCPU];
    int     prevPkgOk, prevPp0Ok, prevApOk[MAXCPU];

    Field usage, cpu[MAXCPU], perf, util, freq, pkgTemp, coreTemp[MAXCPU];
    Field pkgW, pp0W, vid, coreFreq[MAXCPU];
} C;

/* -------------------------------------------------------------- topologia */

static void read_name(void)
{
    DWORD n = sizeof C.name;
    if (RegGetValueW(HKEY_LOCAL_MACHINE, L"HARDWARE\\DESCRIPTION\\System\\CentralProcessor\\0",
                     L"ProcessorNameString", RRF_RT_REG_SZ, NULL, C.name, &n) != ERROR_SUCCESS)
        wcscpy_s(C.name, 128, L"CPU");
    /* tira espaços repetidos e "(R)"/"(TM)" */
    wchar_t out[128]; int j = 0;
    for (int i = 0; C.name[i] && j < 127; i++) {
        if (!wcsncmp(C.name + i, L"(R)", 3)) { i += 2; continue; }
        if (!wcsncmp(C.name + i, L"(TM)", 4)) { i += 3; continue; }
        if (C.name[i] == L' ' && (j == 0 || out[j - 1] == L' ')) continue;
        out[j++] = C.name[i];
    }
    while (j && out[j - 1] == L' ') j--;
    out[j] = 0;
    wcscpy_s(C.name, 128, out);
}

static void read_topology(void)
{
    C.ncpu = (int)GetActiveProcessorCount(ALL_PROCESSOR_GROUPS);
    if (C.ncpu > MAXCPU) C.ncpu = MAXCPU;
    C.ncore = 0;
    DWORD len = 0;
    GetLogicalProcessorInformationEx(RelationProcessorCore, NULL, &len);
    BYTE *buf = malloc(len);
    if (buf && GetLogicalProcessorInformationEx(RelationProcessorCore, (void *)buf, &len)) {
        for (DWORD off = 0; off < len && C.ncore < MAXCPU;) {
            SYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX *e = (void *)(buf + off);
            GROUP_AFFINITY *g = &e->Processor.GroupMask[0];
            unsigned long bit;
            if (_BitScanForward64(&bit, g->Mask)) C.coreCpu[C.ncore++] = g->Group * 64 + (int)bit;
            off += e->Size;
        }
    }
    free(buf);
    if (C.ncore == 0) for (int i = 0; i < C.ncpu; i++) C.coreCpu[C.ncore++] = i;

    PPI ppi[MAXCPU];
    if (CallNtPowerInformation(ProcessorInformation, NULL, 0, ppi, sizeof(PPI) * C.ncpu) == 0)
        C.baseMhz = ppi[0].MaxMhz;
}

static int read_times(SPPI *t)
{
    ULONG got = 0;
    if (!C.ntqsi) return 0;
    NTSTATUS s = C.ntqsi(8 /* SystemProcessorPerformanceInformation */, t, sizeof(SPPI) * C.ncpu, &got);
    return s == 0 && got >= sizeof(SPPI) * (ULONG)C.ncpu;
}

/* ------------------------------------------------------------------- MSR */

static void msr_setup(void)
{
    C.msr = msr_open();
    if (C.msr != MSR_OK) return;
    ULONG64 v;
    if (msr_read(0, MSR_TEMPERATURE_TARGET, &v)) C.tjmax = (double)((v >> 16) & 0xFF);
    if (C.tjmax < 50 || C.tjmax > 130) C.tjmax = 100;
    if (msr_read(0, MSR_RAPL_POWER_UNIT, &v)) C.energyUnit = 1.0 / (double)(1ULL << ((v >> 8) & 0x1F));
    if (msr_read(0, MSR_PLATFORM_INFO, &v)) C.msrBaseMhz = (double)((v >> 8) & 0xFF) * 100.0;
    C.prevPkgOk = msr_read(0, MSR_PKG_ENERGY_STATUS, &C.prevPkgE);
    C.prevPp0Ok = msr_read(0, MSR_PP0_ENERGY_STATUS, &C.prevPp0E);
    for (int k = 0; k < C.ncore; k++) {
        int c = C.coreCpu[k];
        C.prevApOk[k] = msr_read(c, MSR_APERF, &C.prevAperf[k]) && msr_read(c, MSR_MPERF, &C.prevMperf[k]);
    }
}

/* Δ de um contador RAPL de 32 bits (dá a volta) */
static double rapl_delta(ULONG64 now, ULONG64 prev)
{
    ULONG32 a = (ULONG32)now, b = (ULONG32)prev;
    return (double)(ULONG32)(a - b);
}

/* MSRs de cada amostra: os 3 primeiros em todo núcleo; os do pacote, no processador 0. */
enum { R_THERM, R_APERF, R_MPERF, R_PKG_THERM, R_PKG_E, R_PP0_E, R_PERF, R_N };
static const DWORD SAMPLE_MSRS[R_N] = {
    MSR_THERM_STATUS, MSR_APERF, MSR_MPERF,
    MSR_PACKAGE_THERM_STATUS, MSR_PKG_ENERGY_STATUS, MSR_PP0_ENERGY_STATUS, MSR_PERF_STATUS,
};

/* Devolve 1 se conseguiu medir a frequência por APERF/MPERF. */
static int msr_sample(double dt)
{
    if (C.msr != MSR_OK) return 0;

    /* Uma ida a cada núcleo, que lê tudo dele de uma vez (no processador 0,
     * também os registradores do pacote). Trocar a afinidade a cada MSR custava
     * duas chamadas ao kernel por leitura, e o APERF e o MPERF saem mais juntos. */
    ULONG64 pkg[R_N] = { 0 };
    int pkgOk[R_N] = { 0 }, pkgRead = 0;
    double fsum = 0; int fn = 0;
    for (int k = 0; k < C.ncore; k++) {
        int c = C.coreCpu[k];
        ULONG64 v[R_N];
        int ok[R_N];
        msr_read_n(c, SAMPLE_MSRS, c == 0 ? R_N : R_PKG_THERM, v, ok);
        if (c == 0) {
            memcpy(pkg, v, sizeof pkg);
            memcpy(pkgOk, ok, sizeof pkgOk);
            pkgRead = 1;
        }

        int t = ok[R_THERM] && (v[R_THERM] & (1ULL << 31));
        field_set(&C.coreTemp[k], t, C.tjmax - (double)((v[R_THERM] >> 16) & 0x7F));

        ULONG64 ap = v[R_APERF], mp = v[R_MPERF];
        int okf = ok[R_APERF] && ok[R_MPERF];
        if (okf && C.prevApOk[k] && mp > C.prevMperf[k] && C.msrBaseMhz > 0) {
            double f = C.msrBaseMhz * (double)(ap - C.prevAperf[k]) / (double)(mp - C.prevMperf[k]);
            field_set(&C.coreFreq[k], 1, f);
            fsum += f; fn++;
        } else {
            field_set(&C.coreFreq[k], 0, 0);
        }
        C.prevAperf[k] = ap; C.prevMperf[k] = mp; C.prevApOk[k] = okf;
    }
    if (fn) field_set(&C.freq, 1, fsum / fn);
    if (!pkgRead)   /* nenhum núcleo começa no processador 0 */
        msr_read_n(0, SAMPLE_MSRS + R_PKG_THERM, R_N - R_PKG_THERM, pkg + R_PKG_THERM, pkgOk + R_PKG_THERM);

    int ok = pkgOk[R_PKG_THERM] && (pkg[R_PKG_THERM] & (1ULL << 31));
    field_set(&C.pkgTemp, ok, C.tjmax - (double)((pkg[R_PKG_THERM] >> 16) & 0x7F));

    ok = pkgOk[R_PKG_E];
    field_set(&C.pkgW, ok && C.prevPkgOk && C.energyUnit > 0, rapl_delta(pkg[R_PKG_E], C.prevPkgE) * C.energyUnit / dt);
    C.prevPkgE = pkg[R_PKG_E]; C.prevPkgOk = ok;
    ok = pkgOk[R_PP0_E];
    field_set(&C.pp0W, ok && C.prevPp0Ok && C.energyUnit > 0, rapl_delta(pkg[R_PP0_E], C.prevPp0E) * C.energyUnit / dt);
    C.prevPp0E = pkg[R_PP0_E]; C.prevPp0Ok = ok;

    /* VID (Sandy/Ivy Bridge): bits 47:32, em 1/8192 V */
    ok = pkgOk[R_PERF] && ((pkg[R_PERF] >> 32) & 0xFFFF);
    field_set(&C.vid, ok, (double)((pkg[R_PERF] >> 32) & 0xFFFF) / 8192.0);
    return fn > 0;
}

/* --------------------------------------------------------- ciclo de vida */

static void cpu_shutdown(void)
{
    if (C.q) PdhCloseQuery(C.q);
    C.q = NULL;
    msr_close();
}

static int cpu_init(void)
{
    cpu_shutdown();
    memset(&C, 0, sizeof C);
    C.ntqsi = (NtQSI_t)GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtQuerySystemInformation");
    read_name();
    read_topology();
    C.prevOk = read_times(C.prev);
    if (PdhOpenQueryW(NULL, 0, &C.q) == ERROR_SUCCESS) {
        if (PdhAddEnglishCounterW(C.q, L"\\Processor Information(_Total)\\% Processor Performance", 0, &C.cPerf))
            C.cPerf = NULL;
        if (PdhAddEnglishCounterW(C.q, L"\\Processor Information(_Total)\\% Processor Utility", 0, &C.cUtil))
            C.cUtil = NULL;
        PdhCollectQueryData(C.q);
    } else {
        C.q = NULL;
    }
    msr_setup();
    return C.prevOk;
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

static void cpu_sample(double dt, MonState *st)
{
    /* --- uso (tempos do kernel) --- */
    SPPI now[MAXCPU];
    int ok = read_times(now);
    if (ok && C.prevOk) {
        double busyAll = 0, totAll = 0;
        for (int i = 0; i < C.ncpu; i++) {
            double idle = (double)(now[i].IdleTime.QuadPart - C.prev[i].IdleTime.QuadPart);
            double tot  = (double)(now[i].KernelTime.QuadPart - C.prev[i].KernelTime.QuadPart) +
                          (double)(now[i].UserTime.QuadPart - C.prev[i].UserTime.QuadPart);
            double u = tot > 0 ? (1.0 - idle / tot) * 100.0 : 0;
            if (u < 0) u = 0;
            if (u > 100) u = 100;
            field_set(&C.cpu[i], tot > 0, u);
            busyAll += tot - idle; totAll += tot;
        }
        double u = totAll > 0 ? busyAll / totAll * 100.0 : 0;
        field_set(&C.usage, totAll > 0, u < 0 ? 0 : (u > 100 ? 100 : u));
    } else {
        field_set(&C.usage, 0, 0);
        for (int i = 0; i < C.ncpu; i++) field_set(&C.cpu[i], 0, 0);
    }
    if (ok) memcpy(C.prev, now, sizeof(SPPI) * C.ncpu);
    C.prevOk = ok;

    /* --- PDH: desempenho e utilidade (o número do Gerenciador de Tarefas) --- */
    /* leitura antes do field_set: a ordem de avaliação dos argumentos não é definida */
    double perf = 0, util = 0;
    int okPerf = 0, okUtil = 0;
    if (C.q && PdhCollectQueryData(C.q) == ERROR_SUCCESS) {
        okPerf = pdh_value(C.cPerf, &perf);
        okUtil = pdh_value(C.cUtil, &util);
    }
    field_set(&C.perf, okPerf, perf);
    field_set(&C.util, okUtil, util > 100 ? 100 : util);

    /* --- MSRs --- */
    /* Se o APERF/MPERF não der leitura (sem PawnIO, ou MSR recusado), a
     * frequência cai para o contador do Windows em vez de ficar sem valor. */
    if (!msr_sample(dt))
        field_set(&C.freq, okPerf && C.baseMhz > 0, perf * C.baseMhz / 100.0);

    /* --- texto --- */
    wchar_t s1[64], s2[64], s3[256];
    wchar_t *L = st->lines;
    const size_t K = _countof(st->lines);
    st->usage = field_ok(&C.usage) ? C.usage.v : -1;
    wcsncpy_s(st->title, 128, C.name, _TRUNCATE);

    /* processador: uso e clocks */
    appendf(L, K, MON_SECTION L"Processador\t%d núcleos \x00B7 %d threads\n", C.ncore, C.ncpu);
    if (field_ok(&C.usage)) appendf(L, K, L"Uso\t" MON_METER L"%.1f" MON_METER L"%.0f%%\n", C.usage.v, C.usage.v);
    else                    appendf(L, K, L"Uso\t%s\n", field_missing(&C.usage));
    /* o número do Gerenciador de Tarefas, que conta o turbo e passa do "Uso" */
    fmt_field(s1, 64, &C.util, L"%.0f%%");
    appendf(L, K, L"Utilidade\t%s\n", s1);
    fmt_field(s1, 64, &C.freq, L"%.0f MHz");
    appendf(L, K, L"Frequência\t%s \x00B7 base %.0f MHz\n", s1, C.msrBaseMhz > 0 ? C.msrBaseMhz : C.baseMhz);
    if (C.msr == MSR_OK) {
        s3[0] = 0;
        for (int k = 0; k < C.ncore; k++) {
            fmt_field(s1, 64, &C.coreFreq[k], L"%.0f");
            appendf(s3, 256, L"%s%s", k ? L" \x00B7 " : L"", s1);
        }
        appendf(L, K, L"Por núcleo\t%s MHz\n", s3);
    }

    /* temperatura e energia: só com os MSRs (PawnIO) */
    appendf(L, K, MON_SECTION L"Temperatura e energia\n");
    if (C.msr == MSR_OK) {
        fmt_field(s1, 64, &C.pkgTemp, L"%.0f \x00B0" L"C");
        /* a barra vai até o Tjmax, onde a CPU começa a se proteger */
        if (field_ok(&C.pkgTemp) && C.tjmax > 0)
            appendf(L, K, L"Pacote\t" MON_METER L"%.1f" MON_METER L"%s \x00B7 Tjmax %.0f \x00B0" L"C\n",
                    C.pkgTemp.v * 100.0 / C.tjmax, s1, C.tjmax);
        else
            appendf(L, K, L"Pacote\t%s\n", s1);
        s3[0] = 0;
        for (int k = 0; k < C.ncore; k++) {
            fmt_field(s1, 64, &C.coreTemp[k], L"%.0f");
            appendf(s3, 256, L"%s%s", k ? L" \x00B7 " : L"", s1);
        }
        appendf(L, K, L"Por núcleo\t%s \x00B0" L"C\n", s3);
        fmt_field(s1, 64, &C.pkgW, L"%.1f W");
        fmt_field(s2, 64, &C.pp0W, L"%.1f W");
        appendf(L, K, L"Energia\t%s \x00B7 núcleos %s\n", s1, s2);
        fmt_field(s1, 64, &C.vid, L"%.3f V");
        appendf(L, K, L"Tensão (VID)\t%s\n", s1);
    }
    appendf(L, K, L"Sensores\t%s\n", msr_status_text(C.msr));   /* sem MSR: diz o que falta */

    /* sistema */
    appendf(L, K, MON_SECTION L"Sistema\n");
    MEMORYSTATUSEX ms = { sizeof ms };
    int msOk = GlobalMemoryStatusEx(&ms);   /* serve ao popup e ao tooltip */
    if (msOk) {
        fmt_bytes(s1, 64, (double)(ms.ullTotalPhys - ms.ullAvailPhys));
        fmt_bytes(s2, 64, (double)ms.ullTotalPhys);
        appendf(L, K, L"Memória\t" MON_METER L"%lu" MON_METER L"%s de %s\n", ms.dwMemoryLoad, s1, s2);
    }
    PERFORMANCE_INFORMATION pi = { sizeof pi };
    if (GetPerformanceInfo(&pi, sizeof pi)) {
        fmt_bytes(s1, 64, (double)pi.CommitTotal * pi.PageSize);
        fmt_bytes(s2, 64, (double)pi.CommitLimit * pi.PageSize);
        appendf(L, K, L"Confirmada\t%s de %s\n", s1, s2);
        appendf(L, K, L"Processos\t%lu \x00B7 %lu threads \x00B7 %lu handles\n",
                pi.ProcessCount, pi.ThreadCount, pi.HandleCount);
    }
    ULONGLONG up = GetTickCount64() / 1000;
    if (up >= 86400) appendf(L, K, L"Ligado há\t%llu d %llu h %02llu min", up / 86400, (up / 3600) % 24, (up / 60) % 60);
    else             appendf(L, K, L"Ligado há\t%llu h %02llu min", (up / 3600) % 24, (up / 60) % 60);

    st->nbars = C.ncpu;
    for (int i = 0; i < C.ncpu; i++) st->bars[i] = field_ok(&C.cpu[i]) ? C.cpu[i].v : 0;
    wcscpy_s(st->barsLabel, 32, L"Uso por processador lógico");

    fmt_field(s1, 64, &C.usage, L"%.0f%%");
    fmt_field(s2, 64, &C.freq, L"%.0f MHz");
    fmt_field(s3, 256, &C.pkgTemp, L"%.0f \x00B0" L"C");
    wchar_t r1[32] = L"\x2014", r2[32] = L"";
    if (msOk) {
        fmt_bytes(r1, 32, (double)(ms.ullTotalPhys - ms.ullAvailPhys));
        fmt_bytes(r2, 32, (double)ms.ullTotalPhys);
    }
    _snwprintf_s(st->tip, 128, _TRUNCATE, L"CPU  %s  %s\nTemp  %s\nRAM  %s / %s",
                 s1, s2, C.msr == MSR_OK ? s3 : L"N/A", r1, r2);
}

static void cpu_dump(void (*out)(const wchar_t *))
{
    wchar_t b[256];
    _snwprintf_s(b, 256, _TRUNCATE, L"%d lógicos, %d núcleos, base %.0f MHz, MSR: %s\n",
                 C.ncpu, C.ncore, C.baseMhz, msr_status_text(C.msr));
    out(b);
    for (int k = 0; k < C.ncore; k++) {
        _snwprintf_s(b, 256, _TRUNCATE, L"núcleo %d -> lógico %d\n", k, C.coreCpu[k]);
        out(b);
    }
    if (C.msr == MSR_OK) {
        static const DWORD regs[] = { MSR_PLATFORM_INFO, MSR_TEMPERATURE_TARGET, MSR_THERM_STATUS,
                                      MSR_PACKAGE_THERM_STATUS, MSR_RAPL_POWER_UNIT,
                                      MSR_PKG_ENERGY_STATUS, MSR_PP0_ENERGY_STATUS, MSR_PERF_STATUS };
        for (int i = 0; i < (int)_countof(regs); i++) {
            ULONG64 v = 0;
            int ok = msr_read(0, regs[i], &v);
            _snwprintf_s(b, 256, _TRUNCATE, L"MSR 0x%03lX: %s 0x%016llX\n", regs[i], ok ? L"ok" : L"falhou", v);
            out(b);
        }
    }
}

static const MonDesc DESC = {
    L"cpu-monitor", L"CPU", RGB(0, 64, 255), MON_ICON_CPU,
    L"CPU: falha ao ler os tempos do kernel \x2014 nova tentativa em 10 s",
    cpu_init, cpu_sample, cpu_shutdown, cpu_dump,
};

static int is_elevated(void)
{
    HANDLE t;
    TOKEN_ELEVATION e = { 0 };
    DWORD n;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &t)) return 0;
    GetTokenInformation(t, TokenElevation, &e, sizeof e, &n);
    CloseHandle(t);
    return e.TokenIsElevated != 0;
}

int WINAPI wWinMain(HINSTANCE hi, HINSTANCE prev, LPWSTR cmd, int show)
{
    (void)prev; (void)show;
    /* O PawnIO 2.x abre os MSRs sem administrador. Se o PawnIO recusar por
     * falta de administrador (versões antigas), reabre elevado; se o usuário
     * recusar, segue sem os MSRs. */
    if (!wcsstr(cmd, L"--no-elevate") && !wcsstr(cmd, L"--dump") && !is_elevated() &&
        msr_open() == MSR_NO_ADMIN) {
        wchar_t exe[MAX_PATH];
        GetModuleFileNameW(NULL, exe, MAX_PATH);
        if ((INT_PTR)ShellExecuteW(NULL, L"runas", exe, L"--no-elevate", NULL, SW_HIDE) > 32) return 0;
    }
    msr_close();
    return mon_run(&DESC, hi, cmd);
}
