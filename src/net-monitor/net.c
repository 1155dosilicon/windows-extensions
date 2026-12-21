/* Net Monitor para a bandeja do Windows 11.
 *
 * GetIfEntry2 dá, para cada adaptador, os octetos recebidos e enviados
 * (contadores acumulados de 64 bits) e a velocidade do link em bits/s.
 *
 *   recebendo   Δoctetos recebidos / Δt
 *   enviando    Δoctetos enviados / Δt
 *   uso         maior de recebendo/link e enviando/link, no adaptador mais ocupado
 *
 * Só entram adaptadores de hardware (Ethernet, Wi-Fi...). Interfaces de
 * filtro, virtuais (VPN, Hyper-V) e loopback ficam de fora, para o tráfego não
 * ser contado duas vezes. Exato no intervalo, sem filtro.
 *
 * A lista de adaptadores (GetIfTable2Ex sem estatísticas) e o IPv4 só são
 * relidos quando o Windows avisa que algo mudou: a tabela com estatísticas
 * consultava o driver de dezenas de interfaces (filtros, WAN Miniport...) a
 * cada amostra para usar só as físicas. */
#include "../common/mon.h"
#include <winsock2.h>
#include <ws2ipdef.h>
#include <iphlpapi.h>
#include <stdio.h>
#include <stdlib.h>
#include <wchar.h>

#define MAX_IF 32

typedef struct {
    int      used, seen, up;
    NET_LUID luid;
    wchar_t  alias[64], desc[128];
    ULONG64  rxLink, txLink;    /* bits/s */
    ULONG64  inOct, outOct, prevIn, prevOut;
    int      prevOk;
    Field    rx, tx;            /* bytes/s */
    double   use;               /* % do link na amostra (o maior entre recebendo e enviando) */
    int      useOk;             /* 0: link desconhecido */
    wchar_t  ipv4[64];
} Iface;

static struct {
    Iface i[MAX_IF];
    Field usage;
    int   busiest;
    double rxSum, txSum;
} N;

/* Avisos do Windows (chegam numa thread do sistema; aqui só marcam o que reler). */
static volatile LONG g_ifDirty = 1, g_ipDirty = 1;   /* lista de adaptadores / IPv4 */
static HANDLE g_ifNote, g_ipNote;                    /* NULL: sem aviso, relê sempre */

static VOID NETIOAPI_API_ on_if_change(PVOID ctx, PMIB_IPINTERFACE_ROW row, MIB_NOTIFICATION_TYPE type)
{
    (void)ctx; (void)row; (void)type;
    InterlockedExchange(&g_ifDirty, 1);
    InterlockedExchange(&g_ipDirty, 1);
}

static VOID NETIOAPI_API_ on_ip_change(PVOID ctx, PMIB_UNICASTIPADDRESS_ROW row, MIB_NOTIFICATION_TYPE type)
{
    (void)ctx; (void)row; (void)type;
    InterlockedExchange(&g_ipDirty, 1);
}

static Iface *slot(NET_LUID luid)
{
    Iface *freeSlot = NULL;
    for (int k = 0; k < MAX_IF; k++) {
        if (N.i[k].used && N.i[k].luid.Value == luid.Value) return &N.i[k];
        if (!N.i[k].used && !freeSlot) freeSlot = &N.i[k];
    }
    if (freeSlot) {
        memset(freeSlot, 0, sizeof *freeSlot);
        freeSlot->used = 1;
        freeSlot->luid = luid;
        InterlockedExchange(&g_ipDirty, 1);   /* adaptador novo: falta o IPv4 dele */
    }
    return freeSlot;
}

static void read_ipv4(void)
{
    if (g_ipNote && !InterlockedExchange(&g_ipDirty, 0)) return;   /* nada mudou */
    for (int k = 0; k < MAX_IF; k++) N.i[k].ipv4[0] = 0;
    MIB_UNICASTIPADDRESS_TABLE *t = NULL;
    if (GetUnicastIpAddressTable(AF_INET, &t) != NO_ERROR) {
        InterlockedExchange(&g_ipDirty, 1);   /* tenta de novo na próxima amostra */
        return;
    }
    for (ULONG r = 0; r < t->NumEntries; r++) {
        MIB_UNICASTIPADDRESS_ROW *a = &t->Table[r];
        for (int k = 0; k < MAX_IF; k++) {
            Iface *f = &N.i[k];
            if (!f->used || f->luid.Value != a->InterfaceLuid.Value) continue;
            const BYTE *b = (const BYTE *)&a->Address.Ipv4.sin_addr;
            appendf(f->ipv4, 64, L"%s%u.%u.%u.%u/%u", f->ipv4[0] ? L"  " : L"",
                    b[0], b[1], b[2], b[3], a->OnLinkPrefixLength);
        }
    }
    FreeMibTable(t);
}

/* Relê a lista de adaptadores físicos. O nível sem estatísticas (Windows 10
 * 1703+) não consulta o driver de cada interface; os contadores vêm depois,
 * só dos físicos, pelo GetIfEntry2. O valor 2 é MibIfTableNormalWithoutStatistics
 * do Windows SDK, que os headers do mingw-w64 (Clang do Anvil) não têm. */
#define IF_TABLE_NO_STATS ((MIB_IF_TABLE_LEVEL)2)
static int enumerate(void)
{
    MIB_IF_TABLE2 *t = NULL;
    if (GetIfTable2Ex(IF_TABLE_NO_STATS, &t) != NO_ERROR) {
        t = NULL;
        if (GetIfTable2(&t) != NO_ERROR) return 0;
    }
    for (int k = 0; k < MAX_IF; k++) N.i[k].seen = 0;
    for (ULONG r = 0; r < t->NumEntries; r++) {
        MIB_IF_ROW2 *row = &t->Table[r];
        if (!row->InterfaceAndOperStatusFlags.HardwareInterface ||
            row->InterfaceAndOperStatusFlags.FilterInterface ||
            row->Type == IF_TYPE_SOFTWARE_LOOPBACK)
            continue;
        Iface *f = slot(row->InterfaceLuid);
        if (f) f->seen = 1;
    }
    FreeMibTable(t);
    for (int k = 0; k < MAX_IF; k++) if (N.i[k].used && !N.i[k].seen) N.i[k].used = 0;   /* removido */
    return 1;
}

/* dt <= 0: só guarda a referência (init) */
static int scan(double dt)
{
    if (!g_ifNote || InterlockedExchange(&g_ifDirty, 0)) {
        if (!enumerate()) { InterlockedExchange(&g_ifDirty, 1); return 0; }
    }
    for (int k = 0; k < MAX_IF; k++) {
        Iface *f = &N.i[k];
        if (!f->used) continue;
        MIB_IF_ROW2 row;
        memset(&row, 0, sizeof row);
        row.InterfaceLuid = f->luid;
        if (GetIfEntry2(&row) != NO_ERROR) {
            /* saiu entre a lista e a leitura: a lista é refeita na próxima amostra */
            f->used = 0;
            InterlockedExchange(&g_ifDirty, 1);
            continue;
        }
        f->up = row.OperStatus == IfOperStatusUp;
        wcsncpy_s(f->alias, 64, row.Alias, _TRUNCATE);
        wcsncpy_s(f->desc, 128, row.Description, _TRUNCATE);
        f->rxLink = row.ReceiveLinkSpeed;
        f->txLink = row.TransmitLinkSpeed;
        f->inOct = row.InOctets;
        f->outOct = row.OutOctets;

        if (dt > 0) {
            /* contadores de 64 bits: só voltam se o adaptador reiniciar */
            int ok = f->prevOk && f->inOct >= f->prevIn && f->outOct >= f->prevOut;
            field_set(&f->rx, ok, ok ? (double)(f->inOct - f->prevIn) / dt : 0);
            field_set(&f->tx, ok, ok ? (double)(f->outOct - f->prevOut) / dt : 0);
        }
        f->prevIn = f->inOct;
        f->prevOut = f->outOct;
        f->prevOk = 1;
    }

    if (dt > 0) {
        double best = -1;
        N.busiest = -1;
        N.rxSum = N.txSum = 0;
        int any = 0;
        for (int k = 0; k < MAX_IF; k++) {
            Iface *f = &N.i[k];
            if (!f->used || !f->up) continue;
            any = 1;
            double rx = field_ok(&f->rx) ? f->rx.v : 0, tx = field_ok(&f->tx) ? f->tx.v : 0;
            N.rxSum += rx;
            N.txSum += tx;
            double u = 0;
            /* link desconhecido vem como 0 ou como o máximo de 64 bits */
            int rxKnown = f->rxLink > 0 && f->rxLink != ~0ULL, txKnown = f->txLink > 0 && f->txLink != ~0ULL;
            if (rxKnown) u = rx * 8.0 / (double)f->rxLink;
            if (txKnown && tx * 8.0 / (double)f->txLink > u) u = tx * 8.0 / (double)f->txLink;
            u *= 100.0;
            if (u > 100) u = 100;
            f->use = u;
            f->useOk = (rxKnown || txKnown) && field_ok(&f->rx) && field_ok(&f->tx);
            if (u > best) { best = u; N.busiest = k; }
        }
        /* sem adaptador conectado o uso é 0, não desconhecido */
        field_set(&N.usage, 1, any && best > 0 ? best : 0);
    }
    return 1;
}

/* bits/s em unidades SI, como o Gerenciador de Tarefas e a velocidade do link */
static void fmt_bits(wchar_t *out, size_t cap, double bps)
{
    static const wchar_t *u[] = { L"bit/s", L"kbit/s", L"Mbit/s", L"Gbit/s", L"Tbit/s" };
    int i = 0;
    while (bps >= 1000.0 && i < 4) { bps /= 1000.0; i++; }
    if (i == 0 || bps >= 100 || bps == (double)(long long)bps)
        _snwprintf_s(out, cap, _TRUNCATE, L"%.0f %s", bps, u[i]);
    else
        _snwprintf_s(out, cap, _TRUNCATE, L"%.1f %s", bps, u[i]);
    fmt_comma(out);
}

/* "12 Mbit/s · 1,5 MiB/s" */
static void fmt_rate(wchar_t *out, size_t cap, const Field *f)
{
    if (!field_ok(f)) { wcsncpy_s(out, cap, field_missing(f), _TRUNCATE); return; }
    wchar_t b[32];
    fmt_bits(out, cap, f->v * 8.0);
    fmt_bytes(b, 32, f->v);
    appendf(out, cap, L" \x00B7 %s/s", b);
}

/* --------------------------------------------------------- ciclo de vida */

static void net_shutdown(void)
{
    if (g_ifNote) CancelMibChangeNotify2(g_ifNote);
    if (g_ipNote) CancelMibChangeNotify2(g_ipNote);
    g_ifNote = g_ipNote = NULL;
}

static int net_init(void)
{
    memset(&N, 0, sizeof N);
    N.busiest = -1;
    InterlockedExchange(&g_ifDirty, 1);
    InterlockedExchange(&g_ipDirty, 1);
    /* registrados antes da 1ª leitura, para não perder uma mudança no meio */
    if (!g_ifNote && NotifyIpInterfaceChange(AF_UNSPEC, on_if_change, NULL, FALSE, &g_ifNote) != NO_ERROR)
        g_ifNote = NULL;
    if (!g_ipNote && NotifyUnicastIpAddressChange(AF_INET, on_ip_change, NULL, FALSE, &g_ipNote) != NO_ERROR)
        g_ipNote = NULL;
    return scan(0);
}

static void net_sample(double dt, MonState *st)
{
    if (!scan(dt)) {
        field_set(&N.usage, 0, 0);
        for (int k = 0; k < MAX_IF; k++) { field_set(&N.i[k].rx, 0, 0); field_set(&N.i[k].tx, 0, 0); }
    }
    read_ipv4();

    wchar_t s1[96], s2[64];
    wchar_t *L = st->lines;
    const size_t C = _countof(st->lines);
    int nup = 0, only = -1;
    for (int k = 0; k < MAX_IF; k++) if (N.i[k].used && N.i[k].up) { nup++; only = k; }

    st->usage = field_ok(&N.usage) ? N.usage.v : -1;
    if (nup == 1)      wcsncpy_s(st->title, 128, N.i[only].desc, _TRUNCATE);
    else if (nup == 0) wcscpy_s(st->title, 128, L"Rede  (sem conexão)");
    else               wcscpy_s(st->title, 128, L"Rede");

    /* um bloco por adaptador conectado */
    int ndown = 0;
    for (int k = 0; k < MAX_IF; k++) {
        Iface *f = &N.i[k];
        if (!f->used) continue;
        if (!f->up) { ndown++; continue; }
        /* com um adaptador só, a descrição já é o título */
        appendf(L, C, MON_SECTION L"%s\t%s\n", f->alias, nup > 1 ? f->desc : L"");
        if (f->useOk) appendf(L, C, L"Uso do link\t" MON_METER L"%.1f" MON_METER L"%.0f%%\n", f->use, f->use);
        else          appendf(L, C, L"Uso do link\tN/A\n");
        fmt_rate(s1, 96, &f->rx);
        appendf(L, C, L"Recebendo\t\x2193 %s\n", s1);
        fmt_rate(s1, 96, &f->tx);
        appendf(L, C, L"Enviando\t\x2191 %s\n", s1);
        if (f->rxLink > 0 && f->rxLink != ~0ULL) {
            fmt_bits(s1, 96, (double)f->rxLink);
            if (f->txLink != f->rxLink && f->txLink > 0 && f->txLink != ~0ULL) {
                fmt_bits(s2, 64, (double)f->txLink);
                appendf(L, C, L"Link\t%s \x00B7 envio %s\n", s1, s2);
            } else {
                appendf(L, C, L"Link\t%s\n", s1);
            }
        } else {
            appendf(L, C, L"Link\tN/A\n");
        }
        appendf(L, C, L"IPv4\t%s\n", f->ipv4[0] ? f->ipv4 : L"N/A");
        fmt_bytes(s1, 96, (double)f->inOct);
        fmt_bytes(s2, 64, (double)f->outOct);
        /* contadores do adaptador: zeram quando ele é desligado ou o PC reinicia */
        appendf(L, C, L"Desde que ligou\t\x2193 %s \x00B7 \x2191 %s\n", s1, s2);
    }
    if (ndown) {
        appendf(L, C, MON_SECTION L"Desconectados\n");
        for (int k = 0; k < MAX_IF; k++)
            if (N.i[k].used && !N.i[k].up) appendf(L, C, L"%s\t%s\n", N.i[k].alias, N.i[k].desc);
    }
    size_t len = wcslen(L);
    if (len && L[len - 1] == L'\n') L[len - 1] = 0;

    fmt_field(s1, 96, &N.usage, L"%.0f%%");
    wchar_t r[32], w[32];
    fmt_bits(r, 32, N.rxSum * 8.0);
    fmt_bits(w, 32, N.txSum * 8.0);
    _snwprintf_s(st->tip, 128, _TRUNCATE, L"Rede  %s\n\x2193 %s\n\x2191 %s", s1, r, w);
}

static void net_dump(void (*out)(const wchar_t *))
{
    wchar_t b[512];
    for (int k = 0; k < MAX_IF; k++) {
        Iface *f = &N.i[k];
        if (!f->used) continue;
        _snwprintf_s(b, 512, _TRUNCATE,
                     L"\"%s\" \"%s\" luid=%016llX up=%d link rx=%llu tx=%llu in=%llu out=%llu ipv4=%s\n",
                     f->alias, f->desc, f->luid.Value, f->up, f->rxLink, f->txLink, f->inOct, f->outOct, f->ipv4);
        out(b);
    }
}

static const MonDesc DESC = {
    L"net-monitor", L"Rede", RGB(225, 242, 7), MON_ICON_NET,
    L"Rede: falha ao ler as interfaces \x2014 nova tentativa em 10 s",
    net_init, net_sample, net_shutdown, net_dump,
};

int WINAPI wWinMain(HINSTANCE hi, HINSTANCE prev, LPWSTR cmd, int show)
{
    (void)prev; (void)show;
    return mon_run(&DESC, hi, cmd);
}
