/* Sensores da GPU NVIDIA.
 *
 * NVML (nvml.dll) é a biblioteca do nvidia-smi e a fonte principal. Em GeForce
 * antigas (Fermi, como a GTX 550 Ti) ela só informa temperatura, ventoinha em %
 * e memória: clocks, uso, energia e PCIe vêm como "Not Supported".
 * NVAPI (nvapi64.dll) é a API do painel de controle e informa clocks, RPM da
 * ventoinha, largura do PCIe e utilização também nessas placas. Cada leitura
 * tenta o NVML e cai para o NVAPI, como o adl.c faz com ODN -> OD5.
 *
 * O nvml.dll fica em System32 nos drivers atuais e em
 * Program Files\NVIDIA Corporation\NVSMI nos antigos (série 3xx e anteriores).
 * As estruturas seguem o nvml.h e o nvapi.h dos SDKs públicos da NVIDIA; as
 * funções do NVAPI vêm de nvapi_QueryInterface com os IDs do nvapi_interface.h. */
#ifndef UNICODE
#define UNICODE
#endif
#include "nv.h"
#include <stdio.h>
#include <string.h>
#include <wchar.h>

/* ================================================================ NVML */

typedef void *nvmlDevice_t;
typedef int   nvmlReturn_t;             /* 0 = NVML_SUCCESS */

typedef struct {
    char         busIdLegacy[16];
    unsigned int domain, bus, device;
    unsigned int pciDeviceId;           /* (device << 16) | vendor */
    unsigned int pciSubSystemId;
    char         busId[32];             /* só no _v3; o _v2 não chega até aqui */
} nvmlPciInfo_t;

typedef struct { unsigned int gpu, memory; } nvmlUtilization_t;

#define NVML_TEMPERATURE_GPU 0
#define NVML_CLOCK_GRAPHICS  0
#define NVML_CLOCK_MEM       2

typedef nvmlReturn_t (*NvmlVoid_t)(void);
typedef nvmlReturn_t (*NvmlCount_t)(unsigned int *);
typedef nvmlReturn_t (*NvmlHandle_t)(unsigned int, nvmlDevice_t *);
typedef nvmlReturn_t (*NvmlPci_t)(nvmlDevice_t, nvmlPciInfo_t *);
typedef nvmlReturn_t (*NvmlName_t)(nvmlDevice_t, char *, unsigned int);
typedef nvmlReturn_t (*NvmlTemp_t)(nvmlDevice_t, int, unsigned int *);
typedef nvmlReturn_t (*NvmlUint_t)(nvmlDevice_t, unsigned int *);
typedef nvmlReturn_t (*NvmlClock_t)(nvmlDevice_t, int, unsigned int *);
typedef nvmlReturn_t (*NvmlUtil_t)(nvmlDevice_t, nvmlUtilization_t *);
typedef nvmlReturn_t (*NvmlPstate_t)(nvmlDevice_t, int *);

static HMODULE        g_nvml;
static int            g_nvmlOn;         /* nvmlInit feito (precisa de nvmlShutdown) */
static nvmlDevice_t   g_dev;
static nvmlPciInfo_t  g_pci;
static char           g_nvmlName[96];
static const wchar_t *g_nvmlErr = L"não iniciado";
static wchar_t        g_nvmlPath[MAX_PATH];
static NvmlVoid_t     pNvmlShutdown;
static NvmlName_t     pNvmlName;
static NvmlTemp_t     pNvmlTemp;
static NvmlUint_t     pNvmlFan, pNvmlPower, pNvmlLinkW, pNvmlMaxLinkW, pNvmlLinkGen;
static NvmlClock_t    pNvmlClock;
static NvmlUtil_t     pNvmlUtil;
static NvmlPstate_t   pNvmlPstate;

/* ================================================================ NVAPI */

typedef int   NvAPI_Status;             /* 0 = NVAPI_OK */
typedef void *NvPhysicalGpuHandle;
typedef NvAPI_Status (*NvFn)(void);
typedef NvFn (*NvQuery_t)(unsigned int);

#define NV_MAX_GPUS 64
#define NV_VER(type, v) ((unsigned)(sizeof(type) | ((unsigned)(v) << 16)))

typedef struct {                        /* NV_GPU_THERMAL_SETTINGS_V1/V2 (mesmo tamanho) */
    unsigned version, count;
    struct { int controller, defaultMinTemp, defaultMaxTemp, currentTemp, target; } sensor[3];
} NvThermal;

typedef struct {                        /* NV_GPU_CLOCK_FREQUENCIES_V1/V2 */
    unsigned version;
    unsigned clockType;                 /* bits 0-3: 0 = atual (V1: reservado) */
    struct { unsigned present, frequency; } domain[32];   /* bit 0 de present; kHz */
} NvClocks;

typedef struct {                        /* NV_GPU_DYNAMIC_PSTATES_INFO_EX */
    unsigned version, flags;
    struct { unsigned present, percentage; } util[8];     /* bit 0 de present */
} NvDynPstates;

#define NV_THERMAL_TARGET_GPU 1
#define NV_THERMAL_TARGET_ALL 15
#define NV_CLOCK_GRAPHICS     0
#define NV_CLOCK_MEMORY       4
#define NV_UTIL_GPU           0

typedef NvAPI_Status (*NvEnum_t)(NvPhysicalGpuHandle *, unsigned *);
typedef NvAPI_Status (*NvName_t)(NvPhysicalGpuHandle, char *);
typedef NvAPI_Status (*NvPciIds_t)(NvPhysicalGpuHandle, unsigned *, unsigned *, unsigned *, unsigned *);
typedef NvAPI_Status (*NvU32_t)(NvPhysicalGpuHandle, unsigned *);
typedef NvAPI_Status (*NvLuid_t)(NvPhysicalGpuHandle, LUID *);
typedef NvAPI_Status (*NvThermal_t)(NvPhysicalGpuHandle, unsigned, NvThermal *);
typedef NvAPI_Status (*NvClocks_t)(NvPhysicalGpuHandle, NvClocks *);
typedef NvAPI_Status (*NvDyn_t)(NvPhysicalGpuHandle, NvDynPstates *);
typedef NvAPI_Status (*NvPstate_t)(NvPhysicalGpuHandle, int *);

static HMODULE             g_nvapi;
static NvPhysicalGpuHandle g_gpu;
static char                g_nvapiName[64];
static unsigned            g_bus = ~0u;
static const wchar_t      *g_nvapiErr = L"não iniciado";
static int                 g_thermVer, g_clkVer;   /* versão da struct aceita pelo driver */
static NvThermal_t         pThermal;
static NvClocks_t          pClocks;
static NvU32_t             pTach, pPcieWidth;
static NvDyn_t             pDyn;
static NvPstate_t          pPstate;

static int g_ready;

/* --------------------------------------------------------------- NVAPI */

static void nvapi_open(const GpuId *id)
{
    if (!g_nvapi) g_nvapi = LoadLibraryExW(L"nvapi64.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!g_nvapi) { g_nvapiErr = L"nvapi64.dll não carregou"; return; }
    NvQuery_t q = (NvQuery_t)GetProcAddress(g_nvapi, "nvapi_QueryInterface");
    if (!q) { g_nvapiErr = L"nvapi_QueryInterface ausente"; return; }

    NvFn        pInit   = q(0x0150E828);
    NvEnum_t    pEnum   = (NvEnum_t)q(0xE5AC921F);
    NvName_t    pName   = (NvName_t)q(0xCEEE8E9F);
    NvPciIds_t  pPciIds = (NvPciIds_t)q(0x2DDFB66E);
    NvU32_t     pBusId  = (NvU32_t)q(0x1BE0B8E5);
    NvLuid_t    pLuid   = (NvLuid_t)q(0x0FF07FDE);   /* GetAdapterIdFromPhysicalGpu */
    pThermal   = (NvThermal_t)q(0xE3640A56);
    pClocks    = (NvClocks_t)q(0xDCB616C3);
    pTach      = (NvU32_t)q(0x5F608315);
    pPcieWidth = (NvU32_t)q(0xD048C3B1);
    pDyn       = (NvDyn_t)q(0x60DED2ED);
    pPstate    = (NvPstate_t)q(0x927DA4F6);
    if (!pInit || !pEnum) { g_nvapiErr = L"funções ausentes"; return; }
    if (pInit() != 0) { g_nvapiErr = L"NvAPI_Initialize falhou"; return; }

    NvPhysicalGpuHandle h[NV_MAX_GPUS];
    unsigned n = 0;
    if (pEnum(h, &n) != 0 || !n) { g_nvapiErr = L"nenhuma GPU física"; return; }
    if (n > NV_MAX_GPUS) n = NV_MAX_GPUS;

    /* Pelo LUID quando o driver informa (é o mesmo do DXGI); senão pelos IDs PCI. */
    for (unsigned i = 0; i < n && !g_gpu; i++) {
        LUID l;
        if (pLuid && pLuid(h[i], &l) == 0) {
            if (l.LowPart == id->luid.LowPart && l.HighPart == id->luid.HighPart) g_gpu = h[i];
            continue;
        }
        unsigned dev = 0, sub = 0, rev = 0, ext = 0;
        if (pPciIds && pPciIds(h[i], &dev, &sub, &rev, &ext) == 0 &&
            (dev >> 16) == id->device && (!id->subsys || sub == id->subsys))
            g_gpu = h[i];
    }
    if (!g_gpu) { g_nvapiErr = L"nenhuma GPU bate com o DXGI"; return; }
    if (pBusId && pBusId(g_gpu, &g_bus) != 0) g_bus = ~0u;
    if (pName && pName(g_gpu, g_nvapiName) != 0) g_nvapiName[0] = 0;
    g_nvapiName[sizeof g_nvapiName - 1] = 0;
    g_nvapiErr = NULL;
}

static int nvapi_temp(int *c)
{
    if (!g_gpu || !pThermal) return 0;
    for (int ver = g_thermVer ? g_thermVer : 2; ver >= 1; ver--) {
        NvThermal t;
        memset(&t, 0, sizeof t);
        t.version = NV_VER(NvThermal, ver);
        if (pThermal(g_gpu, NV_THERMAL_TARGET_ALL, &t) != 0) {
            if (g_thermVer) return 0;
            continue;
        }
        g_thermVer = ver;
        for (unsigned i = 0; i < t.count && i < 3; i++)
            if (t.sensor[i].target == NV_THERMAL_TARGET_GPU) { *c = t.sensor[i].currentTemp; return 1; }
        return 0;
    }
    return 0;
}

static int nvapi_clocks(NvClocks *c)
{
    if (!g_gpu || !pClocks) return 0;
    for (int ver = g_clkVer ? g_clkVer : 3; ver >= 1; ver--) {
        memset(c, 0, sizeof *c);
        c->version = NV_VER(NvClocks, ver);     /* clockType 0 = atual */
        if (pClocks(g_gpu, c) == 0) { g_clkVer = ver; return 1; }
        if (g_clkVer) return 0;
    }
    return 0;
}

static int nvapi_util(NvDynPstates *d)
{
    if (!g_gpu || !pDyn) return 0;
    memset(d, 0, sizeof *d);
    d->version = NV_VER(NvDynPstates, 1);
    return pDyn(g_gpu, d) == 0;
}

/* ---------------------------------------------------------------- NVML */

#define NVML_LOAD(var, type, name) var = (type)GetProcAddress(g_nvml, name)

static void nvml_open(const GpuId *id)
{
    if (!g_nvml) {
        g_nvml = LoadLibraryExW(L"nvml.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (g_nvml) wcscpy_s(g_nvmlPath, MAX_PATH, L"System32");
    }
    if (!g_nvml) {
        DWORD k = ExpandEnvironmentStringsW(L"%ProgramW6432%\\NVIDIA Corporation\\NVSMI\\nvml.dll",
                                            g_nvmlPath, MAX_PATH);
        if (k && k <= MAX_PATH) g_nvml = LoadLibraryExW(g_nvmlPath, NULL, LOAD_WITH_ALTERED_SEARCH_PATH);
    }
    if (!g_nvml) { g_nvmlErr = L"nvml.dll não carregou"; return; }

    NvmlVoid_t   pInit;
    NvmlCount_t  pCount;
    NvmlHandle_t pHandle;
    NvmlPci_t    pPci;
    NVML_LOAD(pInit, NvmlVoid_t, "nvmlInit_v2");
    if (!pInit) NVML_LOAD(pInit, NvmlVoid_t, "nvmlInit");
    NVML_LOAD(pCount, NvmlCount_t, "nvmlDeviceGetCount_v2");
    if (!pCount) NVML_LOAD(pCount, NvmlCount_t, "nvmlDeviceGetCount");
    NVML_LOAD(pHandle, NvmlHandle_t, "nvmlDeviceGetHandleByIndex_v2");
    if (!pHandle) NVML_LOAD(pHandle, NvmlHandle_t, "nvmlDeviceGetHandleByIndex");
    NVML_LOAD(pPci, NvmlPci_t, "nvmlDeviceGetPciInfo_v3");
    if (!pPci) NVML_LOAD(pPci, NvmlPci_t, "nvmlDeviceGetPciInfo_v2");
    NVML_LOAD(pNvmlShutdown, NvmlVoid_t, "nvmlShutdown");
    NVML_LOAD(pNvmlName, NvmlName_t, "nvmlDeviceGetName");
    NVML_LOAD(pNvmlTemp, NvmlTemp_t, "nvmlDeviceGetTemperature");
    NVML_LOAD(pNvmlFan, NvmlUint_t, "nvmlDeviceGetFanSpeed");
    NVML_LOAD(pNvmlPower, NvmlUint_t, "nvmlDeviceGetPowerUsage");
    NVML_LOAD(pNvmlLinkW, NvmlUint_t, "nvmlDeviceGetCurrPcieLinkWidth");
    NVML_LOAD(pNvmlMaxLinkW, NvmlUint_t, "nvmlDeviceGetMaxPcieLinkWidth");
    NVML_LOAD(pNvmlLinkGen, NvmlUint_t, "nvmlDeviceGetCurrPcieLinkGeneration");
    NVML_LOAD(pNvmlClock, NvmlClock_t, "nvmlDeviceGetClockInfo");
    NVML_LOAD(pNvmlUtil, NvmlUtil_t, "nvmlDeviceGetUtilizationRates");
    NVML_LOAD(pNvmlPstate, NvmlPstate_t, "nvmlDeviceGetPerformanceState");
    if (!pInit || !pCount || !pHandle || !pPci || !pNvmlShutdown) { g_nvmlErr = L"funções ausentes"; return; }
    if (pInit() != 0) { g_nvmlErr = L"nvmlInit falhou"; return; }
    g_nvmlOn = 1;

    unsigned n = 0;
    if (pCount(&n) != 0 || !n) { g_nvmlErr = L"nenhum dispositivo"; return; }
    /* Pelo barramento PCI que o NVAPI informou; sem ele, pelos IDs PCI. */
    for (unsigned i = 0; i < n && !g_dev; i++) {
        nvmlDevice_t d;
        nvmlPciInfo_t p;
        memset(&p, 0, sizeof p);
        if (pHandle(i, &d) != 0 || pPci(d, &p) != 0) continue;
        if ((p.pciDeviceId >> 16) != id->device) continue;
        if (g_bus != ~0u ? p.bus == g_bus : (!p.pciSubSystemId || p.pciSubSystemId == id->subsys)) {
            g_dev = d;
            g_pci = p;
        }
    }
    if (!g_dev) { g_nvmlErr = L"nenhum dispositivo bate com o DXGI"; return; }
    if (pNvmlName && pNvmlName(g_dev, g_nvmlName, sizeof g_nvmlName) != 0) g_nvmlName[0] = 0;
    g_nvmlErr = NULL;
}

/* -------------------------------------------------------- ciclo de vida */

static void nv_shutdown(void)
{
    if (g_nvmlOn && pNvmlShutdown) pNvmlShutdown();
    g_nvmlOn = 0;
    g_dev = NULL;
    g_gpu = NULL;
    g_bus = ~0u;
    g_thermVer = g_clkVer = 0;
    g_ready = 0;
}

static int nv_init(const GpuId *id)
{
    if (g_ready) return 1;
    nv_shutdown();
    nvapi_open(id);             /* primeiro: dá o barramento para casar o NVML */
    nvml_open(id);
    g_ready = g_gpu || g_dev;
    return g_ready;
}

/* ------------------------------------------------------------- leituras */

static int nv_temp(double *c)
{
    unsigned t = 0;
    if (g_dev && pNvmlTemp && pNvmlTemp(g_dev, NVML_TEMPERATURE_GPU, &t) == 0) { *c = t; return 1; }
    int v = 0;
    if (nvapi_temp(&v) && v > 0) { *c = v; return 1; }
    return 0;
}

static int nv_clocks(double *core, double *mem)
{
    unsigned g = 0, m = 0;
    if (g_dev && pNvmlClock && pNvmlClock(g_dev, NVML_CLOCK_GRAPHICS, &g) == 0 &&
        pNvmlClock(g_dev, NVML_CLOCK_MEM, &m) == 0) {
        *core = g;
        *mem  = m;
        return 1;
    }
    NvClocks c;
    if (!nvapi_clocks(&c)) return 0;
    int okG = c.domain[NV_CLOCK_GRAPHICS].present & 1, okM = c.domain[NV_CLOCK_MEMORY].present & 1;
    if (!okG && !okM) return 0;
    *core = okG ? c.domain[NV_CLOCK_GRAPHICS].frequency / 1000.0 : 0;
    *mem  = okM ? c.domain[NV_CLOCK_MEMORY].frequency / 1000.0 : 0;
    return 1;
}

/* NVML: % que o driver pede à ventoinha. NVAPI: RPM medido no tacômetro. */
static int nv_fan(double *rpm, double *pct)
{
    unsigned v = 0;
    *rpm = -1; *pct = -1;
    if (g_dev && pNvmlFan && pNvmlFan(g_dev, &v) == 0) *pct = v;
    if (g_gpu && pTach && pTach(g_gpu, &v) == 0) *rpm = v;
    return *rpm >= 0 || *pct >= 0;
}

/* NVML: miliwatts da placa inteira. O NVAPI público não tem leitura de energia. */
static int nv_power(double *w)
{
    unsigned mw = 0;
    if (!g_dev || !pNvmlPower || pNvmlPower(g_dev, &mw) != 0) return 0;
    *w = mw / 1000.0;
    return 1;
}

static int nv_activity(double *pct)
{
    nvmlUtilization_t u;
    if (g_dev && pNvmlUtil && pNvmlUtil(g_dev, &u) == 0) { *pct = u.gpu; return 1; }
    NvDynPstates d;
    if (nvapi_util(&d) && (d.util[NV_UTIL_GPU].present & 1)) { *pct = d.util[NV_UTIL_GPU].percentage; return 1; }
    return 0;
}

static int nv_pcie(int *gen, int *lanes, int *maxLanes)
{
    unsigned w = 0, mx = 0, g = 0;
    *gen = 0; *maxLanes = 0;
    if (g_dev && pNvmlLinkW && pNvmlLinkW(g_dev, &w) == 0 && w) {
        *lanes = (int)w;
        if (pNvmlMaxLinkW && pNvmlMaxLinkW(g_dev, &mx) == 0) *maxLanes = (int)mx;
        if (pNvmlLinkGen && pNvmlLinkGen(g_dev, &g) == 0) *gen = (int)g;
        return 1;
    }
    if (g_gpu && pPcieWidth && pPcieWidth(g_gpu, &w) == 0 && w) { *lanes = (int)w; return 1; }
    return 0;
}

static int nv_pstate(int *p)
{
    int v = -1;
    if (g_dev && pNvmlPstate && pNvmlPstate(g_dev, &v) == 0 && v >= 0 && v <= 15) { *p = v; return 1; }
    if (g_gpu && pPstate && pPstate(g_gpu, &v) == 0 && v >= 0 && v <= 15) { *p = v; return 1; }
    return 0;
}

/* ----------------------------------------------------------------- dump */

static void nv_dump(void (*out)(const wchar_t *))
{
    wchar_t b[512];
    int r;
    unsigned v;

    if (!g_dev) {
        _snwprintf_s(b, 512, _TRUNCATE, L"NVML: sem dispositivo (%s)\n", g_nvmlErr);
        out(b);
    } else {
        _snwprintf_s(b, 512, _TRUNCATE, L"NVML (%s): \"%S\" pci=%08X sub=%08X bus=%u\n",
                     g_nvmlPath, g_nvmlName, g_pci.pciDeviceId, g_pci.pciSubSystemId, g_pci.bus);
        out(b);
        unsigned t = 0, g = 0, m = 0;
        int ps = -1;
        nvmlUtilization_t u = { 0, 0 };
        r = pNvmlTemp ? pNvmlTemp(g_dev, NVML_TEMPERATURE_GPU, &t) : -1;
        _snwprintf_s(b, 512, _TRUNCATE, L"  temp: r=%d v=%u\n", r, t); out(b);
        r = pNvmlClock ? pNvmlClock(g_dev, NVML_CLOCK_GRAPHICS, &g) : -1;
        int r2 = pNvmlClock ? pNvmlClock(g_dev, NVML_CLOCK_MEM, &m) : -1;
        _snwprintf_s(b, 512, _TRUNCATE, L"  clocks: r=%d/%d gfx=%u mem=%u MHz\n", r, r2, g, m); out(b);
        v = 0; r = pNvmlFan ? pNvmlFan(g_dev, &v) : -1;
        _snwprintf_s(b, 512, _TRUNCATE, L"  fan: r=%d v=%u%%\n", r, v); out(b);
        v = 0; r = pNvmlPower ? pNvmlPower(g_dev, &v) : -1;
        _snwprintf_s(b, 512, _TRUNCATE, L"  power: r=%d v=%u mW\n", r, v); out(b);
        r = pNvmlUtil ? pNvmlUtil(g_dev, &u) : -1;
        _snwprintf_s(b, 512, _TRUNCATE, L"  util: r=%d gpu=%u%% mem=%u%%\n", r, u.gpu, u.memory); out(b);
        unsigned w = 0, mx = 0, gen = 0;
        r = pNvmlLinkW ? pNvmlLinkW(g_dev, &w) : -1;
        r2 = pNvmlMaxLinkW ? pNvmlMaxLinkW(g_dev, &mx) : -1;
        int r3 = pNvmlLinkGen ? pNvmlLinkGen(g_dev, &gen) : -1;
        _snwprintf_s(b, 512, _TRUNCATE, L"  pcie: r=%d/%d/%d x%u (máx x%u) gen %u\n", r, r2, r3, w, mx, gen); out(b);
        r = pNvmlPstate ? pNvmlPstate(g_dev, &ps) : -1;
        _snwprintf_s(b, 512, _TRUNCATE, L"  pstate: r=%d v=%d\n", r, ps); out(b);
    }

    if (!g_gpu) {
        _snwprintf_s(b, 512, _TRUNCATE, L"NVAPI: sem GPU (%s)\n", g_nvapiErr);
        out(b);
        return;
    }
    _snwprintf_s(b, 512, _TRUNCATE, L"NVAPI: \"%S\" bus=%u\n", g_nvapiName, g_bus);
    out(b);
    int t = 0;
    r = nvapi_temp(&t);
    _snwprintf_s(b, 512, _TRUNCATE, L"  thermal: ok=%d v%d temp=%d\n", r, g_thermVer, t); out(b);
    NvClocks c;
    r = nvapi_clocks(&c);
    _snwprintf_s(b, 512, _TRUNCATE, L"  clocks: ok=%d v%d", r, g_clkVer); out(b);
    if (r)
        for (int i = 0; i < 32; i++)
            if (c.domain[i].present & 1) {
                _snwprintf_s(b, 512, _TRUNCATE, L"  [%d]=%u kHz", i, c.domain[i].frequency);
                out(b);
            }
    out(L"\n");
    v = 0; r = pTach ? pTach(g_gpu, &v) : -1;
    _snwprintf_s(b, 512, _TRUNCATE, L"  tach: r=%d v=%u RPM\n", r, v); out(b);
    v = 0; r = pPcieWidth ? pPcieWidth(g_gpu, &v) : -1;
    _snwprintf_s(b, 512, _TRUNCATE, L"  pcie: r=%d x%u\n", r, v); out(b);
    int ps = -1;
    r = pPstate ? pPstate(g_gpu, &ps) : -1;
    _snwprintf_s(b, 512, _TRUNCATE, L"  pstate: r=%d v=%d\n", r, ps); out(b);
    NvDynPstates d;
    memset(&d, 0, sizeof d);
    r = nvapi_util(&d);
    _snwprintf_s(b, 512, _TRUNCATE, L"  dynpstates: ok=%d flags=%X gpu=%u%%(%u) fb=%u%%(%u) vid=%u%%(%u) bus=%u%%(%u)\n",
                 r, d.flags, d.util[0].percentage, d.util[0].present & 1, d.util[1].percentage, d.util[1].present & 1,
                 d.util[2].percentage, d.util[2].present & 1, d.util[3].percentage, d.util[3].present & 1);
    out(b);
}

const GpuSensors nv_sensors = {
    L"NVIDIA", 0x10DE,
    nv_init, nv_shutdown, NULL,
    nv_temp, nv_clocks, nv_fan, nv_power, nv_activity, nv_pcie,
    nv_pstate,
    nv_dump,
};
