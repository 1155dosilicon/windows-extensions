/* Disk Monitor para a bandeja do Windows 11.
 *
 * O gerenciador de partições (partmgr) mantém, para cada disco físico,
 * contadores acumulados: bytes lidos/gravados, número de leituras/gravações,
 * tempo gasto nelas e tempo ocioso, mais o instante da consulta (todos os
 * tempos em 100 ns). IOCTL_DISK_PERFORMANCE os lê sem administrador. São os
 * mesmos contadores por trás do "PhysicalDisk" do PDH e do Gerenciador de
 * Tarefas.
 *
 *   tempo ativo   1 - Δocioso / Δinstante (o relógio do próprio contador)
 *   leitura       Δbytes lidos / Δt
 *   resposta      Δ(tempo de leitura + gravação) / Δ(nº de operações)
 *
 * Exato no intervalo, sem filtro. O cilindro é o disco mais ocupado. */
#include "../common/mon.h"
#include <winioctl.h>
#include <stdio.h>
#include <stdlib.h>
#include <wchar.h>

#define MAX_DISKS 32

typedef struct {
    int     present;
    wchar_t model[64];
    wchar_t kind[48];           /* "SSD, NVMe, 476.9GiB" */
    DISK_PERFORMANCE prev;
    int     prevOk;
    Field   active, rd, wr, resp;
} Disk;

typedef struct {
    wchar_t letter;
    int     disk;               /* nº do disco físico; -1 = desconhecido */
    double  freeB, total;
    int     ok;
} Volume;

static struct {
    Disk   d[MAX_DISKS];
    Volume v[26];
    int    nvol;
    Field  busiest;
    int    busiestDisk;
    double rdSum, wrSum;
} K;

/* ----------------------------------------------------------- dispositivo */

static HANDLE open_dev(const wchar_t *path)
{
    /* acesso 0: só consultas (IOCTLs FILE_ANY_ACCESS), não precisa de admin
     * e não impede a remoção segura de discos USB */
    return CreateFileW(path, 0, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
}

static void trim_ascii(const char *in, wchar_t *out, size_t cap)
{
    while (*in == ' ') in++;
    MultiByteToWideChar(CP_ACP, 0, in, -1, out, (int)cap);
    size_t n = wcslen(out);
    while (n && out[n - 1] == L' ') out[--n] = 0;
}

static const wchar_t *bus_name(STORAGE_BUS_TYPE b)
{
    switch (b) {
    case BusTypeSata:  return L"SATA";
    case BusTypeNvme:  return L"NVMe";
    case BusTypeUsb:   return L"USB";
    case BusTypeAta:   return L"ATA";
    case BusTypeScsi:  return L"SCSI";
    case BusTypeSas:   return L"SAS";
    case BusTypeRAID:  return L"RAID";
    case BusTypeSd:    return L"SD";
    case BusTypeMmc:   return L"MMC";
    case BusType1394:  return L"FireWire";
    case BusTypeiScsi: return L"iSCSI";
    case BusTypeVirtual:
    case BusTypeFileBackedVirtual: return L"virtual";
    case BusTypeSpaces: return L"Espaços de Armazenamento";
    default: return NULL;
    }
}

/* nome, tipo (SSD/HD), barramento e tamanho: lidos uma vez, quando o disco aparece */
static void describe(HANDLE h, int n, Disk *d)
{
    BYTE buf[1024];
    DWORD got = 0;
    STORAGE_PROPERTY_QUERY q = { StorageDeviceProperty, PropertyStandardQuery };
    const wchar_t *bus = NULL;
    _snwprintf_s(d->model, 64, _TRUNCATE, L"Disco %d", n);
    if (DeviceIoControl(h, IOCTL_STORAGE_QUERY_PROPERTY, &q, sizeof q, buf, sizeof buf - 1, &got, NULL) &&
        got >= sizeof(STORAGE_DEVICE_DESCRIPTOR)) {
        buf[got] = 0;
        STORAGE_DEVICE_DESCRIPTOR *sd = (void *)buf;
        wchar_t ven[32] = L"", prod[48] = L"";
        if (sd->VendorIdOffset && sd->VendorIdOffset < got) trim_ascii((char *)buf + sd->VendorIdOffset, ven, 32);
        if (sd->ProductIdOffset && sd->ProductIdOffset < got) trim_ascii((char *)buf + sd->ProductIdOffset, prod, 48);
        /* "ATA" e "NVMe" no fabricante são o protocolo, não a marca */
        if (!_wcsicmp(ven, L"ATA") || !_wcsicmp(ven, L"NVMe")) ven[0] = 0;
        if (prod[0]) {
            if (ven[0] && _wcsnicmp(prod, ven, wcslen(ven)))
                _snwprintf_s(d->model, 64, _TRUNCATE, L"%s %s", ven, prod);
            else
                wcsncpy_s(d->model, 64, prod, _TRUNCATE);
        }
        bus = bus_name(sd->BusType);
    }

    const wchar_t *media = NULL;
    q.PropertyId = StorageDeviceSeekPenaltyProperty;
    DEVICE_SEEK_PENALTY_DESCRIPTOR sp = { 0 };
    if (DeviceIoControl(h, IOCTL_STORAGE_QUERY_PROPERTY, &q, sizeof q, &sp, sizeof sp, &got, NULL) &&
        got >= sizeof sp)
        media = sp.IncursSeekPenalty ? L"HD" : L"SSD";

    d->kind[0] = 0;
    if (media) appendf(d->kind, 48, L"%s", media);
    if (bus) appendf(d->kind, 48, L"%s%s", d->kind[0] ? L", " : L"", bus);
    union { DISK_GEOMETRY_EX g; BYTE raw[256]; } ge;
    if (DeviceIoControl(h, IOCTL_DISK_GET_DRIVE_GEOMETRY_EX, NULL, 0, &ge, sizeof ge, &got, NULL)) {
        wchar_t s[32];
        fmt_bytes(s, 32, (double)ge.g.DiskSize.QuadPart);
        appendf(d->kind, 48, L"%s%s", d->kind[0] ? L", " : L"", s);
    }
}

/* Lê todos os discos. dt <= 0: só guarda a referência (init). Os discos são
 * abertos e fechados a cada amostra: discos USB podem entrar e sair. */
static int scan(double dt)
{
    int found = 0;
    double busiest = -1;
    K.busiestDisk = -1;
    K.rdSum = K.wrSum = 0;
    for (int n = 0; n < MAX_DISKS; n++) {
        Disk *d = &K.d[n];
        wchar_t path[32];
        _snwprintf_s(path, 32, _TRUNCATE, L"\\\\.\\PhysicalDrive%d", n);
        HANDLE h = open_dev(path);
        if (h == INVALID_HANDLE_VALUE) {
            if (d->present) memset(d, 0, sizeof *d);   /* removido */
            continue;
        }
        found++;
        if (!d->present) { memset(d, 0, sizeof *d); describe(h, n, d); d->present = 1; }
        DISK_PERFORMANCE p;
        DWORD got = 0;
        int ok = DeviceIoControl(h, IOCTL_DISK_PERFORMANCE, NULL, 0, &p, sizeof p, &got, NULL) &&
                 got >= sizeof p;
        CloseHandle(h);

        if (dt > 0) {
            int both = ok && d->prevOk;
            double dq = both ? (double)(p.QueryTime.QuadPart - d->prev.QueryTime.QuadPart) : 0;
            double di = both ? (double)(p.IdleTime.QuadPart - d->prev.IdleTime.QuadPart) : 0;
            double a = dq > 0 ? (1.0 - di / dq) * 100.0 : 0;
            if (a < 0) a = 0;
            if (a > 100) a = 100;
            field_set(&d->active, both && dq > 0, a);
            double r = both ? (double)(p.BytesRead.QuadPart - d->prev.BytesRead.QuadPart) / dt : 0;
            double w = both ? (double)(p.BytesWritten.QuadPart - d->prev.BytesWritten.QuadPart) / dt : 0;
            field_set(&d->rd, both && r >= 0, r);
            field_set(&d->wr, both && w >= 0, w);
            double ops = both ? (double)(p.ReadCount - d->prev.ReadCount) + (double)(p.WriteCount - d->prev.WriteCount) : 0;
            double tm  = both ? (double)(p.ReadTime.QuadPart - d->prev.ReadTime.QuadPart) +
                                (double)(p.WriteTime.QuadPart - d->prev.WriteTime.QuadPart) : 0;
            /* sem operações no intervalo, a resposta é 0 (como no Gerenciador de Tarefas) */
            field_set(&d->resp, both, ops > 0 ? tm / ops * 1e-4 : 0);   /* 100 ns -> ms */
            if (field_ok(&d->active) && d->active.v > busiest) { busiest = d->active.v; K.busiestDisk = n; }
            if (field_ok(&d->rd)) K.rdSum += d->rd.v;
            if (field_ok(&d->wr)) K.wrSum += d->wr.v;
        }
        if (ok) d->prev = p;
        d->prevOk = ok;
    }
    if (dt > 0) field_set(&K.busiest, busiest >= 0, busiest);
    return found;
}

/* letras de unidade: em que disco físico estão e quanto espaço livre têm */
static void scan_volumes(void)
{
    K.nvol = 0;
    DWORD mask = GetLogicalDrives();
    for (int i = 0; i < 26; i++) {
        if (!(mask & (1u << i))) continue;
        wchar_t root[4] = { (wchar_t)(L'A' + i), L':', L'\\', 0 };
        UINT t = GetDriveTypeW(root);
        if (t != DRIVE_FIXED && t != DRIVE_REMOVABLE) continue;   /* rede e CD ficam de fora */
        Volume *v = &K.v[K.nvol];
        memset(v, 0, sizeof *v);
        v->letter = root[0];
        v->disk = -1;
        wchar_t dev[8] = { L'\\', L'\\', L'.', L'\\', root[0], L':', 0 };
        HANDLE h = open_dev(dev);
        if (h != INVALID_HANDLE_VALUE) {
            STORAGE_DEVICE_NUMBER sdn;
            DWORD got;
            if (DeviceIoControl(h, IOCTL_STORAGE_GET_DEVICE_NUMBER, NULL, 0, &sdn, sizeof sdn, &got, NULL) &&
                sdn.DeviceType == FILE_DEVICE_DISK)
                v->disk = (int)sdn.DeviceNumber;
            CloseHandle(h);
        }
        ULARGE_INTEGER fa, tot, fr;
        if (GetDiskFreeSpaceExW(root, &fa, &tot, &fr)) {
            v->freeB = (double)fr.QuadPart;
            v->total = (double)tot.QuadPart;
            v->ok = 1;
        }
        if (v->ok || v->disk >= 0) K.nvol++;
    }
}

/* --------------------------------------------------------- ciclo de vida */

static int disk_init(void)
{
    memset(&K, 0, sizeof K);
    /* leitor de cartão sem cartão: sem a caixa "insira um disco" */
    SetErrorMode(SEM_FAILCRITICALERRORS);
    return scan(0) > 0;
}

static void disk_shutdown(void) {}

static void fmt_rate(wchar_t *out, size_t cap, const Field *f)
{
    if (!field_ok(f)) { wcsncpy_s(out, cap, field_missing(f), _TRUNCATE); return; }
    fmt_bytes(out, cap, f->v);
    appendf(out, cap, L"/s");
}

static void disk_sample(double dt, MonState *st)
{
    scan(dt);
    scan_volumes();

    wchar_t s1[64], s2[64];
    wchar_t *L = st->lines;
    const size_t C = _countof(st->lines);
    int ndisk = 0, only = -1;
    for (int n = 0; n < MAX_DISKS; n++) if (K.d[n].present) { ndisk++; only = n; }

    st->usage = field_ok(&K.busiest) ? K.busiest.v : -1;
    if (ndisk == 1) wcsncpy_s(st->title, 128, K.d[only].model, _TRUNCATE);
    else _snwprintf_s(st->title, 128, _TRUNCATE, L"Discos  (%d físicos)", ndisk);

    fmt_field(s1, 64, &K.busiest, L"%.0f%%");
    if (ndisk > 1 && K.busiestDisk >= 0) appendf(L, C, L"Tempo ativo\t%s  (disco %d, o mais ocupado)\n", s1, K.busiestDisk);
    else                                 appendf(L, C, L"Tempo ativo\t%s\n", s1);
    fmt_bytes(s1, 64, K.rdSum);
    fmt_bytes(s2, 64, K.wrSum);
    appendf(L, C, L"Leitura\t%s/s\n", s1);
    appendf(L, C, L"Gravação\t%s/s\n", s2);

    for (int n = 0; n < MAX_DISKS; n++) {
        Disk *d = &K.d[n];
        if (!d->present) continue;
        if (ndisk > 1) appendf(L, C, L"Disco %d\t%s\n", n, d->model);
        else           appendf(L, C, L"Disco %d\n", n);
        if (d->kind[0]) appendf(L, C, L"  Tipo\t%s\n", d->kind);
        if (ndisk > 1) {
            fmt_field(s1, 64, &d->active, L"%.0f%%");
            appendf(L, C, L"  Tempo ativo\t%s\n", s1);
            fmt_rate(s1, 64, &d->rd);
            fmt_rate(s2, 64, &d->wr);
            appendf(L, C, L"  Leitura / gravação\t%s / %s\n", s1, s2);
        }
        fmt_field(s1, 64, &d->resp, L"%.1f ms");
        appendf(L, C, L"  Tempo de resposta\t%s\n", s1);
        for (int i = 0; i < K.nvol; i++) {
            Volume *v = &K.v[i];
            if (v->disk != n) continue;
            if (v->ok) {
                fmt_bytes(s1, 64, v->freeB);
                fmt_bytes(s2, 64, v->total);
                appendf(L, C, L"  %c:\t%s livres de %s (%.0f%% usado)\n", v->letter, s1, s2,
                        v->total > 0 ? (v->total - v->freeB) * 100.0 / v->total : 0);
            } else {
                appendf(L, C, L"  %c:\tN/A\n", v->letter);
            }
        }
    }
    /* volumes que não estão num disco só (RAID dinâmico, Espaços...) */
    for (int i = 0; i < K.nvol; i++) {
        Volume *v = &K.v[i];
        if (v->disk >= 0 && v->disk < MAX_DISKS && K.d[v->disk].present) continue;
        if (!v->ok) continue;
        fmt_bytes(s1, 64, v->freeB);
        fmt_bytes(s2, 64, v->total);
        appendf(L, C, L"%c:\t%s livres de %s\n", v->letter, s1, s2);
    }
    size_t len = wcslen(L);
    if (len && L[len - 1] == L'\n') L[len - 1] = 0;

    /* barras: tempo ativo por disco */
    st->nbars = 0;
    for (int n = 0; n < MAX_DISKS && st->nbars < MON_MAX_BARS; n++) {
        if (!K.d[n].present) continue;
        st->bars[st->nbars] = field_ok(&K.d[n].active) ? K.d[n].active.v : 0;
        _snwprintf_s(st->barNames[st->nbars], 8, _TRUNCATE, L"%d", n);
        st->nbars++;
    }
    wcscpy_s(st->barsLabel, 32, L"Tempo ativo por disco (%)");

    fmt_field(s1, 64, &K.busiest, L"%.0f%%");
    wchar_t r[32], w[32];
    fmt_bytes(r, 32, K.rdSum);
    fmt_bytes(w, 32, K.wrSum);
    _snwprintf_s(st->tip, 128, _TRUNCATE, L"Disco  %s\nLeitura  %s/s\nGravação  %s/s", s1, r, w);
}

static void disk_dump(void (*out)(const wchar_t *))
{
    wchar_t b[256];
    for (int n = 0; n < MAX_DISKS; n++) {
        Disk *d = &K.d[n];
        if (!d->present) continue;
        _snwprintf_s(b, 256, _TRUNCATE, L"disco %d \"%s\" (%s)\n", n, d->model, d->kind);
        out(b);
        DISK_PERFORMANCE *p = &d->prev;
        _snwprintf_s(b, 256, _TRUNCATE,
                     L"  lido=%lld gravado=%lld leituras=%lu gravações=%lu t_leitura=%lld t_gravação=%lld ocioso=%lld instante=%lld fila=%lu\n",
                     p->BytesRead.QuadPart, p->BytesWritten.QuadPart, p->ReadCount, p->WriteCount,
                     p->ReadTime.QuadPart, p->WriteTime.QuadPart, p->IdleTime.QuadPart,
                     p->QueryTime.QuadPart, p->QueueDepth);
        out(b);
    }
    for (int i = 0; i < K.nvol; i++) {
        _snwprintf_s(b, 256, _TRUNCATE, L"%c: disco %d livre=%.0f total=%.0f\n",
                     K.v[i].letter, K.v[i].disk, K.v[i].freeB, K.v[i].total);
        out(b);
    }
}

static const MonDesc DESC = {
    L"disk-monitor", L"Disco", RGB(0, 255, 5), MON_ICON_DISK,
    L"Nenhum disco encontrado \x2014 nova tentativa em 10 s",
    disk_init, disk_sample, disk_shutdown, disk_dump,
};

int WINAPI wWinMain(HINSTANCE hi, HINSTANCE prev, LPWSTR cmd, int show)
{
    (void)prev; (void)show;
    return mon_run(&DESC, hi, cmd);
}
