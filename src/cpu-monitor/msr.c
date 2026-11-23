#ifndef UNICODE
#define UNICODE
#endif
#include "msr.h"
#include <intrin.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

typedef HRESULT (STDAPICALLTYPE *open_t)(PHANDLE);
typedef HRESULT (STDAPICALLTYPE *load_t)(HANDLE, const UCHAR *, SIZE_T);
typedef HRESULT (STDAPICALLTYPE *exec_t)(HANDLE, PCSTR, const ULONG64 *, SIZE_T, PULONG64, SIZE_T, PSIZE_T);
typedef HRESULT (STDAPICALLTYPE *close_t)(HANDLE);

static HMODULE g_lib;
static HANDLE  g_h;
static exec_t  p_exec;
static close_t p_close;

int msr_ready(void) { return g_h != NULL; }

static int is_intel(void)
{
    int r[4];
    __cpuid(r, 0);
    char v[13];
    memcpy(v, &r[1], 4); memcpy(v + 4, &r[3], 4); memcpy(v + 8, &r[2], 4); v[12] = 0;
    return strcmp(v, "GenuineIntel") == 0;
}

static HMODULE load_pawnio_lib(void)
{
    wchar_t path[MAX_PATH];
    DWORD n = MAX_PATH * sizeof(wchar_t);
    /* o instalador do PawnIO registra a pasta de instalação */
    if (RegGetValueW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\PawnIO",
                     L"InstallLocation", RRF_RT_REG_SZ, NULL, path, &n) == ERROR_SUCCESS) {
        wcscat_s(path, MAX_PATH, L"\\PawnIOLib.dll");
        HMODULE h = LoadLibraryExW(path, NULL, LOAD_WITH_ALTERED_SEARCH_PATH);
        if (h) return h;
    }
    ExpandEnvironmentStringsW(L"%ProgramFiles%\\PawnIO\\PawnIOLib.dll", path, MAX_PATH);
    return LoadLibraryExW(path, NULL, LOAD_WITH_ALTERED_SEARCH_PATH);
}

static UCHAR *read_module(SIZE_T *size)
{
    wchar_t path[MAX_PATH];
    GetModuleFileNameW(NULL, path, MAX_PATH);
    wchar_t *s = wcsrchr(path, L'\\');
    if (!s) return NULL;
    wcscpy_s(s + 1, MAX_PATH - (s + 1 - path), L"IntelMSR.bin");
    HANDLE f = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    if (f == INVALID_HANDLE_VALUE) return NULL;
    LARGE_INTEGER sz;
    UCHAR *buf = NULL;
    if (GetFileSizeEx(f, &sz) && sz.QuadPart > 0 && sz.QuadPart < (1 << 20)) {
        buf = malloc((size_t)sz.QuadPart);
        DWORD rd;
        if (buf && (!ReadFile(f, buf, (DWORD)sz.QuadPart, &rd, NULL) || rd != sz.QuadPart)) {
            free(buf);
            buf = NULL;
        }
        *size = (SIZE_T)sz.QuadPart;
    }
    CloseHandle(f);
    return buf;
}

MsrStatus msr_open(void)
{
    if (g_h) return MSR_OK;
    if (!is_intel()) return MSR_NOT_INTEL;
    if (!g_lib) g_lib = load_pawnio_lib();
    if (!g_lib) return MSR_NO_DRIVER;
    open_t p_open = (open_t)GetProcAddress(g_lib, "pawnio_open");
    load_t p_load = (load_t)GetProcAddress(g_lib, "pawnio_load");
    p_exec  = (exec_t)GetProcAddress(g_lib, "pawnio_execute");
    p_close = (close_t)GetProcAddress(g_lib, "pawnio_close");
    if (!p_open || !p_load || !p_exec || !p_close) return MSR_NO_DRIVER;

    HANDLE h = NULL;
    HRESULT hr = p_open(&h);
    if (FAILED(hr)) return hr == HRESULT_FROM_WIN32(ERROR_ACCESS_DENIED) ? MSR_NO_ADMIN : MSR_NO_DRIVER;

    SIZE_T sz = 0;
    UCHAR *blob = read_module(&sz);
    if (!blob) { p_close(h); return MSR_NO_MODULE; }
    hr = p_load(h, blob, sz);
    free(blob);
    if (FAILED(hr)) { p_close(h); return MSR_FAILED; }
    g_h = h;
    return MSR_OK;
}

void msr_close(void)
{
    if (g_h && p_close) p_close(g_h);
    g_h = NULL;
}

/* O MSR é do processador que executa a leitura: a thread vai até ele (afinidade)
 * uma vez, lê todos os pedidos e volta. */
void msr_read_n(int cpu, const DWORD *msr, int n, ULONG64 *value, int *ok)
{
    for (int i = 0; i < n; i++) { value[i] = 0; ok[i] = 0; }
    if (!g_h) return;
    GROUP_AFFINITY ga = { 0 }, old;
    ga.Group = (WORD)(cpu / 64);
    ga.Mask = (KAFFINITY)1 << (cpu % 64);
    if (!SetThreadGroupAffinity(GetCurrentThread(), &ga, &old)) return;
    for (int i = 0; i < n; i++) {
        ULONG64 in = msr[i], out = 0;
        SIZE_T ret = 0;
        HRESULT hr = p_exec(g_h, "ioctl_read_msr", &in, 1, &out, 1, &ret);
        if (SUCCEEDED(hr) && ret == 1) { value[i] = out; ok[i] = 1; }
    }
    SetThreadGroupAffinity(GetCurrentThread(), &old, NULL);
}

int msr_read(int cpu, DWORD msr, ULONG64 *value)
{
    ULONG64 v;
    int ok;
    msr_read_n(cpu, &msr, 1, &v, &ok);
    if (ok) *value = v;
    return ok;
}

const wchar_t *msr_status_text(MsrStatus s)
{
    switch (s) {
    case MSR_OK:        return L"PawnIO ativo";
    case MSR_NO_DRIVER: return L"instale o PawnIO para temperatura/energia";
    case MSR_NO_ADMIN:  return L"PawnIO precisa de administrador";
    case MSR_NO_MODULE: return L"IntelMSR.bin ausente";
    case MSR_NOT_INTEL: return L"CPU não Intel";
    default:            return L"falha ao carregar o PawnIO";
    }
}
