/* Sensores da GPU AMD via ADL (atiadlxx.dll).
 * Polaris (RX 4xx/5xx, E9173 "Lexa") usa Overdrive N (versão 7); placas mais
 * antigas usam Overdrive 5. Cada leitura tenta ODN primeiro e cai para OD5. */
#ifndef UNICODE
#define UNICODE
#endif
#include "adl.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#define ADL_MAX_PATH 256
#define ADL_OK(r) ((r) >= 0)

typedef void *ADL_CTX;
typedef void *(__stdcall *ADL_MALLOC)(int);

/* --- estruturas do ADL SDK (adl_structures.h), layout Windows --- */
typedef struct {
    int  iSize;
    int  iAdapterIndex;
    char strUDID[ADL_MAX_PATH];
    int  iBusNumber;
    int  iDeviceNumber;
    int  iFunctionNumber;
    int  iVendorID;
    char strAdapterName[ADL_MAX_PATH];
    char strDisplayName[ADL_MAX_PATH];
    int  iPresent;
    int  iExist;
    char strDriverPath[ADL_MAX_PATH];
    char strDriverPathExt[ADL_MAX_PATH];
    char strPNPString[ADL_MAX_PATH];
    int  iOSDisplayIndex;
} AdapterInfo;

typedef struct {
    int iCoreClock, iMemoryClock, iDCEFClock, iGFXClock, iUVDClock, iVCEClock;
    int iGPUActivityPercent;
    int iCurrentCorePerformanceLevel, iCurrentMemoryPerformanceLevel;
    int iCurrentDCEFPerformanceLevel, iCurrentGFXPerformanceLevel;
    int iUVDPerformanceLevel, iVCEPerformanceLevel;
    int iCurrentBusSpeed, iCurrentBusLanes, iMaximumBusLanes;
    int iVDDC, iVDDCI;
    int pad[16];                 /* folga caso o driver escreva campos a mais */
} ODNPerf;

typedef struct {
    int iMode, iFanControlMode, iCurrentFanSpeedMode, iCurrentFanSpeed;
    int iTargetFanSpeed, iTargetTemperature, iMinPerformanceClock, iMinFanLimit;
    int pad[16];
} ODNFan;

typedef struct { int iSize, iTemperature; } OD5Temp;
typedef struct {
    int iSize, iEngineClock, iMemoryClock, iVddc, iActivityPercent;
    int iCurrentPerformanceLevel, iCurrentBusSpeed, iCurrentBusLanes, iMaximumBusLanes, iReserved;
} OD5Activity;
typedef struct { int iSize, iSpeedType, iFanSpeed, iFlags; } OD5Fan;

#define FAN_PERCENT 1
#define FAN_RPM     2

/* --- funções --- */
typedef int (*Create_t)(ADL_MALLOC, int, ADL_CTX *);
typedef int (*Destroy_t)(ADL_CTX);
typedef int (*NumAdapters_t)(ADL_CTX, int *);
typedef int (*AdapterInfo_t)(ADL_CTX, AdapterInfo *, int);
typedef int (*OdCaps_t)(ADL_CTX, int, int *, int *, int *);
typedef int (*OdnTemp_t)(ADL_CTX, int, int, int *);
typedef int (*OdnPerf_t)(ADL_CTX, int, ODNPerf *);
typedef int (*OdnFan_t)(ADL_CTX, int, ODNFan *);
typedef int (*Od6Power_t)(ADL_CTX, int, int, int *);
typedef int (*Od5Temp_t)(ADL_CTX, int, int, OD5Temp *);
typedef int (*Od5Act_t)(ADL_CTX, int, OD5Activity *);
typedef int (*Od5Fan_t)(ADL_CTX, int, int, OD5Fan *);

static HMODULE   g_dll;
static ADL_CTX   g_ctx;
static int       g_idx = -1, g_odv;
static wchar_t   g_name[ADL_MAX_PATH];
static const wchar_t *g_err = L"não iniciado";
static Destroy_t pDestroy;
static OdCaps_t  pOdCaps;
static OdnTemp_t pOdnTemp;
static OdnPerf_t pOdnPerf;
static OdnFan_t  pOdnFan;
static Od6Power_t pOd6Power;
static Od5Temp_t pOd5Temp;
static Od5Act_t  pOd5Act;
static Od5Fan_t  pOd5Fan;

static void *__stdcall adl_malloc(int n) { return malloc((size_t)n); }

#define LOAD(var, type, name) var = (type)GetProcAddress(g_dll, name)

static int adl_init(UINT pciDeviceId)
{
    if (g_idx >= 0) return 1;
    if (!g_dll) g_dll = LoadLibraryExW(L"atiadlxx.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!g_dll) { g_err = L"atiadlxx.dll não carregou"; return 0; }

    Create_t      pCreate;
    NumAdapters_t pNum;
    AdapterInfo_t pInfo;
    LOAD(pCreate, Create_t, "ADL2_Main_Control_Create");
    LOAD(pDestroy, Destroy_t, "ADL2_Main_Control_Destroy");
    LOAD(pNum, NumAdapters_t, "ADL2_Adapter_NumberOfAdapters_Get");
    LOAD(pInfo, AdapterInfo_t, "ADL2_Adapter_AdapterInfo_Get");
    LOAD(pOdCaps, OdCaps_t, "ADL2_Overdrive_Caps");
    LOAD(pOdnTemp, OdnTemp_t, "ADL2_OverdriveN_Temperature_Get");
    LOAD(pOdnPerf, OdnPerf_t, "ADL2_OverdriveN_PerformanceStatus_Get");
    LOAD(pOdnFan, OdnFan_t, "ADL2_OverdriveN_FanControl_Get");
    LOAD(pOd6Power, Od6Power_t, "ADL2_Overdrive6_CurrentPower_Get");
    LOAD(pOd5Temp, Od5Temp_t, "ADL2_Overdrive5_Temperature_Get");
    LOAD(pOd5Act, Od5Act_t, "ADL2_Overdrive5_CurrentActivity_Get");
    LOAD(pOd5Fan, Od5Fan_t, "ADL2_Overdrive5_FanSpeed_Get");
    if (!pCreate || !pNum || !pInfo) { g_err = L"funções ausentes"; return 0; }

    if (!g_ctx && !ADL_OK(pCreate(adl_malloc, 1, &g_ctx))) { g_ctx = NULL; g_err = L"Main_Control_Create falhou"; return 0; }

    int n = 0;
    if (!ADL_OK(pNum(g_ctx, &n)) || n <= 0) { g_err = L"nenhum adaptador"; return 0; }
    AdapterInfo *ai = calloc((size_t)n, sizeof *ai);
    if (!ai) return 0;
    for (int i = 0; i < n; i++) ai[i].iSize = sizeof *ai;
    int ri = pInfo(g_ctx, ai, n * (int)sizeof *ai);
    if (!ADL_OK(ri)) { free(ai); g_err = L"AdapterInfo_Get falhou"; return 0; }

    /* Várias entradas por placa (uma por saída de vídeo): pega a primeira AMD
     * cujo PNP bate com o DEV_xxxx do DXGI e que tenha Overdrive. */
    char dev[16];
    snprintf(dev, sizeof dev, "DEV_%04X", pciDeviceId);
    for (int pass = 0; pass < 2 && g_idx < 0; pass++)
        for (int i = 0; i < n; i++) {
            /* o ADL guarda o vendor como o número decimal 1002, não 0x1002 */
            if (ai[i].iVendorID != 1002 && ai[i].iVendorID != 0x1002) continue;
            if (pass == 0 && pciDeviceId && !strstr(ai[i].strPNPString, dev)) continue;
            int sup = 0, en = 0, ver = 0;
            if (pOdCaps && ADL_OK(pOdCaps(g_ctx, ai[i].iAdapterIndex, &sup, &en, &ver)) && sup) {
                g_idx = ai[i].iAdapterIndex;
                g_odv = ver;
            } else if (pass == 1) {
                g_idx = ai[i].iAdapterIndex;
            }
            if (g_idx >= 0) {
                MultiByteToWideChar(CP_ACP, 0, ai[i].strAdapterName, -1, g_name, ADL_MAX_PATH);
                break;
            }
        }
    if (g_idx < 0) g_err = L"nenhuma entrada AMD com Overdrive";
    free(ai);
    return g_idx >= 0;
}

/* Desempenho lido uma vez por amostra (adl_refresh): clocks, atividade e PCIe
 * saem da mesma estrutura, e cada chamada ao ADL custa centenas de µs de CPU
 * no driver. O OD5 só é lido quando alguma dessas leituras vai precisar dele. */
static ODNPerf     g_odn;
static OD5Activity g_od5;
static int         g_odnOk, g_od5Ok;

static void adl_shutdown(void)
{
    if (g_ctx && pDestroy) pDestroy(g_ctx);
    g_ctx = NULL;
    g_idx = -1;
    g_odnOk = g_od5Ok = 0;
}

static void adl_refresh(void)
{
    g_odnOk = g_od5Ok = 0;
    if (g_idx < 0) return;
    memset(&g_odn, 0, sizeof g_odn);
    g_odnOk = pOdnPerf && ADL_OK(pOdnPerf(g_ctx, g_idx, &g_odn));
    /* cada leitura cai para o OD5 se o ODN falhar ou não informar o valor dela */
    if (!g_odnOk || !(g_odn.iCoreClock || g_odn.iMemoryClock) || g_odn.iCurrentBusLanes <= 0) {
        memset(&g_od5, 0, sizeof g_od5);
        g_od5.iSize = sizeof g_od5;
        g_od5Ok = pOd5Act && ADL_OK(pOd5Act(g_ctx, g_idx, &g_od5));
    }
}

static int adl_temp(double *c)
{
    if (g_idx < 0) return 0;
    int t = 0;
    /* ODN: tipo 1 = núcleo (edge), em milésimos de °C */
    if (pOdnTemp && ADL_OK(pOdnTemp(g_ctx, g_idx, 1, &t)) && t > 0) {
        *c = t >= 1000 ? t / 1000.0 : t;
        return 1;
    }
    OD5Temp o = { sizeof o, 0 };
    if (pOd5Temp && ADL_OK(pOd5Temp(g_ctx, g_idx, 0, &o)) && o.iTemperature > 0) {
        *c = o.iTemperature / 1000.0;
        return 1;
    }
    return 0;
}

/* clocks do ADL vêm em unidades de 10 kHz */
static int adl_clocks(double *core, double *mem)
{
    if (g_idx < 0) return 0;
    if (g_odnOk && (g_odn.iCoreClock || g_odn.iMemoryClock)) {
        *core = g_odn.iCoreClock / 100.0;
        *mem  = g_odn.iMemoryClock / 100.0;
        return 1;
    }
    if (g_od5Ok && (g_od5.iEngineClock || g_od5.iMemoryClock)) {
        *core = g_od5.iEngineClock / 100.0;
        *mem  = g_od5.iMemoryClock / 100.0;
        return 1;
    }
    return 0;
}

static int adl_activity(double *pct)
{
    if (g_idx < 0) return 0;
    if (g_odnOk) { *pct = g_odn.iGPUActivityPercent; return 1; }
    if (g_od5Ok) { *pct = g_od5.iActivityPercent; return 1; }
    return 0;
}

static int adl_pcie(int *gen, int *lanes, int *maxLanes)
{
    if (g_idx < 0) return 0;
    if (g_odnOk && g_odn.iCurrentBusLanes > 0) {
        *gen = g_odn.iCurrentBusSpeed; *lanes = g_odn.iCurrentBusLanes; *maxLanes = g_odn.iMaximumBusLanes;
        return 1;
    }
    if (g_od5Ok && g_od5.iCurrentBusLanes > 0) {
        *gen = g_od5.iCurrentBusSpeed; *lanes = g_od5.iCurrentBusLanes; *maxLanes = g_od5.iMaximumBusLanes;
        return 1;
    }
    return 0;
}

/* rpm/pct < 0 = não informado */
static int adl_fan(double *rpm, double *pct)
{
    if (g_idx < 0) return 0;
    *rpm = -1; *pct = -1;
    OD5Fan f = { sizeof f, FAN_RPM, 0, 0 };
    if (pOd5Fan && ADL_OK(pOd5Fan(g_ctx, g_idx, 0, &f))) *rpm = f.iFanSpeed;
    OD5Fan g = { sizeof g, FAN_PERCENT, 0, 0 };
    if (pOd5Fan && ADL_OK(pOd5Fan(g_ctx, g_idx, 0, &g))) *pct = g.iFanSpeed;
    if (*rpm < 0 && pOdnFan) {
        ODNFan o; memset(&o, 0, sizeof o);
        if (ADL_OK(pOdnFan(g_ctx, g_idx, &o))) {
            if (o.iCurrentFanSpeedMode == FAN_PERCENT) *pct = o.iCurrentFanSpeed;
            else                                       *rpm = o.iCurrentFanSpeed;
        }
    }
    return *rpm >= 0 || *pct >= 0;
}

/* OD6 CurrentPower: tipo 0 = total, ponto fixo 8.8 em watts */
static int adl_power(double *w)
{
    if (g_idx < 0 || !pOd6Power) return 0;
    int v = 0;
    if (!ADL_OK(pOd6Power(g_ctx, g_idx, 0, &v)) || v <= 0) return 0;
    *w = v / 256.0;
    return 1;
}

static void adl_dump(void (*out)(const wchar_t *))
{
    wchar_t b[512];
    if (g_idx < 0) {
        _snwprintf_s(b, 512, _TRUNCATE, L"ADL: nenhuma placa (%s)\n", g_err);
        out(b);
        return;
    }
    _snwprintf_s(b, 512, _TRUNCATE, L"ADL: índice %d  \"%s\"  Overdrive v%d\n", g_idx, g_name, g_odv);
    out(b);
    int t = 0, r;
    if (pOdnTemp) {
        for (int ty = 1; ty <= 3; ty++) {
            t = 0; r = pOdnTemp(g_ctx, g_idx, ty, &t);
            _snwprintf_s(b, 512, _TRUNCATE, L"ODN temp tipo %d: r=%d v=%d\n", ty, r, t); out(b);
        }
    }
    if (pOdnPerf) {
        ODNPerf p; memset(&p, 0, sizeof p);
        r = pOdnPerf(g_ctx, g_idx, &p);
        _snwprintf_s(b, 512, _TRUNCATE,
            L"ODN perf: r=%d core=%d mem=%d dcef=%d gfx=%d act=%d%% lvl=%d/%d bus=%d lanes=%d/%d vddc=%d\n",
            r, p.iCoreClock, p.iMemoryClock, p.iDCEFClock, p.iGFXClock, p.iGPUActivityPercent,
            p.iCurrentCorePerformanceLevel, p.iCurrentMemoryPerformanceLevel,
            p.iCurrentBusSpeed, p.iCurrentBusLanes, p.iMaximumBusLanes, p.iVDDC);
        out(b);
    }
    if (pOdnFan) {
        ODNFan o; memset(&o, 0, sizeof o);
        r = pOdnFan(g_ctx, g_idx, &o);
        _snwprintf_s(b, 512, _TRUNCATE, L"ODN fan: r=%d mode=%d ctl=%d curMode=%d cur=%d target=%d\n",
                     r, o.iMode, o.iFanControlMode, o.iCurrentFanSpeedMode, o.iCurrentFanSpeed, o.iTargetFanSpeed);
        out(b);
    }
    if (pOd6Power) {
        int v = 0; r = pOd6Power(g_ctx, g_idx, 0, &v);
        _snwprintf_s(b, 512, _TRUNCATE, L"OD6 power: r=%d raw=%d (%.2f W)\n", r, v, v / 256.0); out(b);
    }
    if (pOd5Temp) {
        OD5Temp o = { sizeof o, 0 }; r = pOd5Temp(g_ctx, g_idx, 0, &o);
        _snwprintf_s(b, 512, _TRUNCATE, L"OD5 temp: r=%d v=%d\n", r, o.iTemperature); out(b);
    }
    if (pOd5Act) {
        OD5Activity a = { sizeof a }; r = pOd5Act(g_ctx, g_idx, &a);
        _snwprintf_s(b, 512, _TRUNCATE, L"OD5 act: r=%d eng=%d mem=%d act=%d%% lanes=%d/%d\n",
                     r, a.iEngineClock, a.iMemoryClock, a.iActivityPercent, a.iCurrentBusLanes, a.iMaximumBusLanes);
        out(b);
    }
    if (pOd5Fan) {
        for (int ty = 1; ty <= 2; ty++) {
            OD5Fan f = { sizeof f, ty, 0, 0 }; r = pOd5Fan(g_ctx, g_idx, 0, &f);
            _snwprintf_s(b, 512, _TRUNCATE, L"OD5 fan tipo %d: r=%d v=%d\n", ty, r, f.iFanSpeed); out(b);
        }
    }
}

static int adl_init_id(const GpuId *id) { return adl_init(id->device); }

const GpuSensors adl_sensors = {
    L"AMD", 0x1002,
    adl_init_id, adl_shutdown, adl_refresh,
    adl_temp, adl_clocks, adl_fan, adl_power, adl_activity, adl_pcie,
    NULL,
    adl_dump,
};
