/* GPU Monitor (AMD e NVIDIA) para a bandeja do Windows 11.
 *
 * Uso da GPU: o kernel gráfico do Windows (dxgkrnl) mantém, para cada motor
 * (node) da placa, o tempo acumulado em que ele executou trabalho, em unidades
 * de 100 ns (D3DKMTQueryStatistics, QUERYSTATISTICS_NODE -> RunningTime).
 * A cada intervalo, Δrunning / Δt (relógio monotônico) dá a fração exata do
 * intervalo em que o motor trabalhou. É o mesmo princípio do drm-engine-* do
 * fdinfo no Linux, só que já somado para todos os processos. Sem média móvel.
 *
 * Uso, VRAM e detecção (DXGI, D3DKMT, PDH) servem para qualquer marca. Os
 * sensores (temperatura, clocks, ventoinha...) vêm do backend do fabricante da
 * placa: adl.c (AMD) ou nv.c (NVIDIA), pela interface de sensors.h. */
#define COBJMACROS
#include "../common/mon.h"
#include <winternl.h>
#include <d3dkmthk.h>
#include <dxgi.h>
#include <pdh.h>
#include <pdhmsg.h>
#include <stdio.h>
#include <wchar.h>
#include "adl.h"
#include "nv.h"

#define MAX_NODES 64

/* Fabricantes suportados. A placa usada é a primeira do DXGI que tenha backend. */
static const GpuSensors *const BACKENDS[] = { &adl_sensors, &nv_sensors };

static struct {
    GpuId    id;
    const GpuSensors *sens;     /* backend do fabricante da placa */
    wchar_t  name[128];
    double   vramTotal, sharedTotal;
    D3DKMT_HANDLE hAdapter;
    UINT     nodes;
    int      engType[MAX_NODES];
    wchar_t  engName[MAX_NODES][32];
    LONGLONG prevRun[MAX_NODES];
    int      prevOk[MAX_NODES];
    PDH_HQUERY   q;
    PDH_HCOUNTER cDed, cShared;
    int      sensOk;            /* o backend achou a placa na biblioteca do fabricante */
    int      failStreak;        /* amostras seguidas em que nenhum motor respondeu */

    Field usage, ded, shared, temp, core, mem, fanRpm, fanPct, power, act, lanes, maxLanes, pstate;
    Field node[MAX_NODES];
} G;

/* ------------------------------------------------------------ adaptador */

static int find_adapter(void)
{
    IDXGIFactory1 *f = NULL;
    if (FAILED(CreateDXGIFactory1(&IID_IDXGIFactory1, (void **)&f))) return 0;
    int found = 0;
    IDXGIAdapter1 *a;
    for (UINT i = 0; !found && IDXGIFactory1_EnumAdapters1(f, i, &a) != DXGI_ERROR_NOT_FOUND; i++) {
        DXGI_ADAPTER_DESC1 d;
        if (SUCCEEDED(IDXGIAdapter1_GetDesc1(a, &d)) && !(d.Flags & DXGI_ADAPTER_FLAG_SOFTWARE)) {
            for (size_t b = 0; b < _countof(BACKENDS) && !found; b++) {
                if (d.VendorId != BACKENDS[b]->vendorId) continue;
                G.sens = BACKENDS[b];
                G.id.luid = d.AdapterLuid;
                G.id.vendor = d.VendorId;
                G.id.device = d.DeviceId;
                G.id.subsys = d.SubSysId;
                G.id.revision = d.Revision;
                G.vramTotal = (double)d.DedicatedVideoMemory;
                G.sharedTotal = (double)d.SharedSystemMemory;
                wcsncpy_s(G.name, 128, d.Description, _TRUNCATE);
                found = 1;
            }
        }
        IDXGIAdapter1_Release(a);
    }
    IDXGIFactory1_Release(f);
    return found;
}

static int query_nodes(void)
{
    D3DKMT_OPENADAPTERFROMLUID oa = { 0 };
    oa.AdapterLuid = G.id.luid;
    if (D3DKMTOpenAdapterFromLuid(&oa) != 0) return 0;
    G.hAdapter = oa.hAdapter;

    D3DKMT_QUERYSTATISTICS q;
    memset(&q, 0, sizeof q);
    q.Type = D3DKMT_QUERYSTATISTICS_ADAPTER;
    q.AdapterLuid = G.id.luid;
    if (D3DKMTQueryStatistics(&q) != 0) return 0;
    G.nodes = q.QueryResult.AdapterInformation.NodeCount;
    if (G.nodes > MAX_NODES) G.nodes = MAX_NODES;

    for (UINT n = 0; n < G.nodes; n++) {
        D3DKMT_NODEMETADATA md;
        memset(&md, 0, sizeof md);
        md.NodeOrdinalAndAdapterIndex = n;   /* nó n do adaptador 0 deste LUID */
        D3DKMT_QUERYADAPTERINFO qi = { 0 };
        qi.hAdapter = G.hAdapter;
        qi.Type = KMTQAITYPE_NODEMETADATA;
        qi.pPrivateDriverData = &md;
        qi.PrivateDriverDataSize = sizeof md;
        if (D3DKMTQueryAdapterInfo(&qi) == 0) {
            static const wchar_t *byType[] = { L"Outro", L"3D", L"Video Decode", L"Video Encode",
                                               L"Video Processing", L"Scene Assembly", L"Copy",
                                               L"Overlay", L"Crypto" };
            G.engType[n] = md.NodeData.EngineType;
            wcsncpy_s(G.engName[n], 32, md.NodeData.FriendlyName, _TRUNCATE);
            /* motores padrão vêm sem nome: usa o tipo */
            if (!G.engName[n][0] && G.engType[n] >= 0 && G.engType[n] < (int)_countof(byType))
                wcsncpy_s(G.engName[n], 32, byType[G.engType[n]], _TRUNCATE);
        } else {
            G.engType[n] = -1;
            _snwprintf_s(G.engName[n], 32, _TRUNCATE, L"Nó %u", n);
        }
    }
    return G.nodes > 0;
}

static int read_node(UINT n, LONGLONG *run)
{
    D3DKMT_QUERYSTATISTICS q;
    memset(&q, 0, sizeof q);
    q.Type = D3DKMT_QUERYSTATISTICS_NODE;
    q.AdapterLuid = G.id.luid;
    q.QueryNode.NodeId = n;
    if (D3DKMTQueryStatistics(&q) != 0) return 0;
    *run = q.QueryResult.NodeInformation.GlobalInformation.RunningTime.QuadPart;
    return 1;
}

static void pdh_open(void)
{
    if (PdhOpenQueryW(NULL, 0, &G.q) != ERROR_SUCCESS) { G.q = NULL; return; }
    wchar_t inst[64], path[160];
    /* o PDH identifica a placa pelo LUID: luid_0x<High>_0x<Low>_phys_0 */
    _snwprintf_s(inst, 64, _TRUNCATE, L"luid_0x%08X_0x%08X_phys_0",
                 (unsigned)G.id.luid.HighPart, (unsigned)G.id.luid.LowPart);
    _snwprintf_s(path, 160, _TRUNCATE, L"\\GPU Adapter Memory(%s)\\Dedicated Usage", inst);
    if (PdhAddEnglishCounterW(G.q, path, 0, &G.cDed) != ERROR_SUCCESS) G.cDed = NULL;
    _snwprintf_s(path, 160, _TRUNCATE, L"\\GPU Adapter Memory(%s)\\Shared Usage", inst);
    if (PdhAddEnglishCounterW(G.q, path, 0, &G.cShared) != ERROR_SUCCESS) G.cShared = NULL;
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

/* --------------------------------------------------------- ciclo de vida */

static int gpu_init(void);

static void gpu_shutdown(void)
{
    if (G.q) PdhCloseQuery(G.q);
    if (G.hAdapter) {
        D3DKMT_CLOSEADAPTER ca = { G.hAdapter };
        D3DKMTCloseAdapter(&ca);
    }
    if (G.sens) G.sens->shutdown();
    memset(&G, 0, sizeof G);
}

static int gpu_init(void)
{
    gpu_shutdown();
    if (!find_adapter() || !query_nodes()) { gpu_shutdown(); return 0; }
    for (UINT n = 0; n < G.nodes; n++) G.prevOk[n] = read_node(n, &G.prevRun[n]);
    pdh_open();
    if (G.q) PdhCollectQueryData(G.q);
    G.sensOk = G.sens->init(&G.id);
    return 1;
}

/* "Compute_1" -> "Compute", "Video Encode 2" -> "Video Encode" */
static void group_name(const wchar_t *in, wchar_t *out, size_t cap)
{
    wcsncpy_s(out, cap, in, _TRUNCATE);
    size_t n = wcslen(out);
    while (n && iswdigit(out[n - 1])) n--;
    while (n && (out[n - 1] == L'_' || out[n - 1] == L' ')) n--;
    if (n) out[n] = 0;
}

/* "VRAM  1,2 GiB de 4,0 GiB  [barra]" */
static void add_mem(wchar_t *L, size_t C, const wchar_t *label, const Field *f, double total)
{
    wchar_t used[32], tot[32];
    fmt_bytes(tot, 32, total);
    if (!field_ok(f)) { appendf(L, C, L"%s\t%s de %s\n", label, field_missing(f), tot); return; }
    fmt_bytes(used, 32, f->v);
    if (total > 0) appendf(L, C, L"%s\t" MON_METER L"%.1f" MON_METER L"%s de %s\n", label, f->v * 100 / total, used, tot);
    else           appendf(L, C, L"%s\t%s de %s\n", label, used, tot);
}

static void gpu_sample(double dt, MonState *st)
{
    /* --- uso por motor --- */
    double usage = -1;
    int anyOk = 0;
    for (UINT n = 0; n < G.nodes; n++) {
        LONGLONG run = 0;
        int ok = read_node(n, &run);
        if (ok) anyOk = 1;
        if (ok && G.prevOk[n]) {
            double u = (double)(run - G.prevRun[n]) * 1e-7 / dt * 100.0;
            if (u < 0) u = 0;
            if (u > 100) u = 100;
            field_set(&G.node[n], 1, u);
            /* Uso da GPU = motor mais ocupado, qualquer que seja o tipo (critério
             * do Gerenciador de Tarefas). Nesta placa os motores Compute e High
             * Priority vêm como tipo "Outro": olhando só o tipo 3D, uma carga de
             * OpenCL/compute a 100% apareceria como 0%. */
            if (u > usage) usage = u;
        } else {
            field_set(&G.node[n], 0, 0);
        }
        G.prevRun[n] = run;
        G.prevOk[n] = ok;
    }
    field_set(&G.usage, usage >= 0, usage);

    /* Nenhum motor responde há 3 amostras: o driver foi reinstalado/reiniciado e
     * o LUID mudou. Refaz a detecção (se a placa não voltar, tenta de novo). */
    if (anyOk) G.failStreak = 0;
    else if (++G.failStreak >= 3) gpu_init();

    /* --- memória (PDH) --- */
    /* Atenção: a leitura vem antes do field_set em uma instrução separada,
     * porque a ordem de avaliação dos argumentos em C não é definida. */
    double v = 0, w = 0;
    int ok1 = 0, ok2 = 0;
    if (G.q && PdhCollectQueryData(G.q) == ERROR_SUCCESS) {
        ok1 = pdh_value(G.cDed, &v);
        ok2 = pdh_value(G.cShared, &w);
    }
    field_set(&G.ded, ok1, v);
    field_set(&G.shared, ok2, w);

    /* --- sensores (backend do fabricante) --- */
    /* Sem backend pronto (biblioteca ausente ou placa não achada), todo ok = 0 e
     * os campos ficam N/A; a cada amostra tenta iniciar de novo. */
    const GpuSensors *S = G.sens;
    if (S && !G.sensOk) G.sensOk = S->init(&G.id);
    if (!G.sensOk) S = NULL;
    if (S && S->refresh) S->refresh();
    double a = 0, b = 0;
    int ok;
    ok = S && S->temp(&a);
    field_set(&G.temp, ok, a);
    ok = S && S->clocks(&a, &b);
    field_set(&G.core, ok && a > 0, a);
    field_set(&G.mem, ok && b > 0, b);
    ok = S && S->fan(&a, &b);
    field_set(&G.fanRpm, ok && a >= 0, a);
    field_set(&G.fanPct, ok && b >= 0, b);
    ok = S && S->power(&a);
    field_set(&G.power, ok, a);
    ok = S && S->activity(&a);
    field_set(&G.act, ok, a);
    int gen = 0, ln = 0, mx = 0;
    int okp = S && S->pcie(&gen, &ln, &mx);
    field_set(&G.lanes, okp, ln);
    field_set(&G.maxLanes, okp && mx > 0, mx);
    int ps = 0;
    ok = S && S->pstate && S->pstate(&ps);
    field_set(&G.pstate, ok, ps);

    /* --- texto --- */
    wchar_t s1[64], s2[64], s3[64], s4[64];
    st->usage = field_ok(&G.usage) ? G.usage.v : -1;
    wcsncpy_s(st->title, 128, G.name[0] ? G.name : L"GPU (procurando a placa\x2026)", _TRUNCATE);

    wchar_t *L = st->lines;
    const size_t C = _countof(st->lines);
    /* uso: total e por motor */
    appendf(L, C, MON_SECTION L"Uso\n");
    if (field_ok(&G.usage)) appendf(L, C, L"Total\t" MON_METER L"%.1f" MON_METER L"%.0f%%\n", G.usage.v, G.usage.v);
    else                    appendf(L, C, L"Total\t%s\n", field_missing(&G.usage));

    /* motores agrupados por nome, mostrando o mais ocupado de cada grupo */
    wchar_t seen[MAX_NODES][32];
    int ns = 0;
    for (UINT n = 0; n < G.nodes; n++) {
        wchar_t g[32];
        group_name(G.engName[n], g, 32);
        /* motores internos: só entram no popup quando estão trabalhando, para
         * o "Uso GPU" nunca mostrar um valor que nenhuma linha explica */
        int internal = !_wcsnicmp(g, L"Timer", 5) || !_wcsnicmp(g, L"True Audio", 10) ||
                       !_wcsnicmp(g, L"Security", 8) || !_wcsnicmp(g, L"High Priority", 13);
        int dup = 0;
        for (int k = 0; k < ns; k++) if (!wcscmp(seen[k], g)) dup = 1;
        if (dup) continue;
        wcsncpy_s(seen[ns++], 32, g, _TRUNCATE);
        double mxv = -1;
        int any = 0, everOk = 0;
        for (UINT m = n; m < G.nodes; m++) {
            wchar_t h[32];
            group_name(G.engName[m], h, 32);
            if (wcscmp(h, g)) continue;
            if (G.node[m].seen_ok) everOk = 1;
            if (field_ok(&G.node[m])) { any = 1; if (G.node[m].v > mxv) mxv = G.node[m].v; }
        }
        if (internal && !(any && mxv >= 0.5)) continue;
        if (any) appendf(L, C, L"%s\t" MON_METER L"%.1f" MON_METER L"%.0f%%\n", g, mxv, mxv);
        else     appendf(L, C, L"%s\t%s\n", g, everOk ? L"\x2014" : L"N/A");
    }

    /* memória de vídeo */
    appendf(L, C, MON_SECTION L"Memória\n");
    add_mem(L, C, L"VRAM", &G.ded, G.vramTotal);
    add_mem(L, C, L"Compartilhada", &G.shared, G.sharedTotal);

    /* sensores do fabricante */
    appendf(L, C, MON_SECTION L"Sensores\n");
    fmt_field(s1, 64, &G.temp, L"%.0f \x00B0" L"C");
    appendf(L, C, L"Temperatura\t%s\n", s1);
    fmt_field(s1, 64, &G.core, L"%.0f MHz");
    fmt_field(s2, 64, &G.mem, L"%.0f MHz");
    appendf(L, C, L"Clocks\tnúcleo %s \x00B7 memória %s\n", s1, s2);
    if (G.sens && G.sens->pstate) {
        fmt_field(s1, 64, &G.pstate, L"P%.0f");
        appendf(L, C, L"Estado de desempenho\t%s\n", s1);
    }
    fmt_field(s1, 64, &G.fanRpm, L"%.0f RPM");
    fmt_field(s3, 64, &G.fanPct, L"%.0f%%");
    if (field_ok(&G.fanRpm) || !field_ok(&G.fanPct)) appendf(L, C, L"Ventoinha\t%s \x00B7 %s\n", s1, s3);
    else                                             appendf(L, C, L"Ventoinha\t%s\n", s3);
    fmt_field(s1, 64, &G.power, L"%.1f W");
    appendf(L, C, L"Energia\t%s\n", s1);
    fmt_field(s1, 64, &G.lanes, L"x%.0f");
    fmt_field(s4, 64, &G.maxLanes, L"x%.0f");
    if (G.maxLanes.seen_ok || !G.lanes.seen_ok) appendf(L, C, L"PCIe\t%s \x00B7 máx %s\n", s1, s4);
    else                                        appendf(L, C, L"PCIe\t%s\n", s1);   /* NVAPI: só a atual */
    fmt_field(s1, 64, &G.act, L"%.0f%%");
    appendf(L, C, L"Atividade (driver)\t%s", s1);

    /* tooltip (máx. 127 caracteres) */
    fmt_field(s1, 64, &G.usage, L"%.0f%%");
    fmt_field(s3, 64, &G.temp, L"%.0f \x00B0" L"C");
    if (field_ok(&G.ded)) fmt_bytes(s2, 64, G.ded.v); else wcsncpy_s(s2, 64, field_missing(&G.ded), _TRUNCATE);
    fmt_bytes(s4, 64, G.vramTotal);
    _snwprintf_s(st->tip, 128, _TRUNCATE, L"GPU  %s\nTemp  %s\nVRAM  %s / %s", s1, s3, s2, s4);
}

static void gpu_dump(void (*out)(const wchar_t *))
{
    wchar_t b[256];
    _snwprintf_s(b, 256, _TRUNCATE,
                 L"DXGI: \"%s\" ven=%04X dev=%04X sub=%08X rev=%02X LUID=%08X:%08X VRAM=%.0f Shared=%.0f\n",
                 G.name, G.id.vendor, G.id.device, G.id.subsys, G.id.revision,
                 (unsigned)G.id.luid.HighPart, (unsigned)G.id.luid.LowPart, G.vramTotal, G.sharedTotal);
    out(b);
    _snwprintf_s(b, 256, _TRUNCATE, L"Sensores: backend %s, %s\n",
                 G.sens ? G.sens->vendorName : L"nenhum", G.sensOk ? L"pronto" : L"não iniciado");
    out(b);
    for (UINT n = 0; n < G.nodes; n++) {
        _snwprintf_s(b, 256, _TRUNCATE, L"nó %2u tipo %d \"%s\" run=%lld\n",
                     n, G.engType[n], G.engName[n], G.prevRun[n]);
        out(b);
    }
    if (G.sens) G.sens->dump(out);
}

static const MonDesc DESC = {
    L"gpu-monitor", L"GPU", RGB(255, 3, 3), MON_ICON_GPU,
    L"Nenhuma GPU AMD ou NVIDIA encontrada \x2014 nova tentativa em 10 s",
    gpu_init, gpu_sample, gpu_shutdown, gpu_dump,
};

int WINAPI wWinMain(HINSTANCE hi, HINSTANCE prev, LPWSTR cmd, int show)
{
    (void)prev; (void)show;
    return mon_run(&DESC, hi, cmd);
}
