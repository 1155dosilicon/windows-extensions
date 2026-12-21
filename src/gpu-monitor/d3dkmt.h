/* D3DKMT: no MSVC vem do <d3dkmthk.h> do Windows SDK. O mingw-w64 (Clang do
 * Anvil, llvm-mingw) não tem esse header, mas o libgdi32.a dele exporta as
 * funções. Então, fora do MSVC, declaramos aqui só o que o gpu.c usa, com o
 * layout x64 do SDK (o kernel confere o tamanho das estruturas: os
 * _Static_assert abaixo garantem que batem com o SDK; os tamanhos foram
 * conferidos no gpu-monitor.exe compilado pelo MSVC). */
#pragma once

#ifdef _MSC_VER
#include <d3dkmthk.h>
#else
#include <windows.h>
#include <stddef.h>

typedef UINT D3DKMT_HANDLE;

typedef struct _D3DKMT_OPENADAPTERFROMLUID {
    LUID          AdapterLuid;
    D3DKMT_HANDLE hAdapter;
} D3DKMT_OPENADAPTERFROMLUID;

typedef struct _D3DKMT_CLOSEADAPTER {
    D3DKMT_HANDLE hAdapter;
} D3DKMT_CLOSEADAPTER;

/* KMTQUERYADAPTERINFOTYPE: só o valor usado */
typedef enum _KMTQUERYADAPTERINFOTYPE {
    KMTQAITYPE_NODEMETADATA = 25
} KMTQUERYADAPTERINFOTYPE;

typedef struct _D3DKMT_QUERYADAPTERINFO {
    D3DKMT_HANDLE           hAdapter;
    KMTQUERYADAPTERINFOTYPE Type;
    VOID                   *pPrivateDriverData;
    UINT                    PrivateDriverDataSize;
} D3DKMT_QUERYADAPTERINFO;

#define DXGK_MAX_METADATA_NAME_LENGTH 32

/* Empacotadas como no SDK: são 78 bytes, sem o preenchimento final, e o
 * driver recusa (STATUS_INVALID_PARAMETER) qualquer outro tamanho. */
#pragma pack(push, 1)
typedef struct _DXGK_NODEMETADATA {
    int     EngineType;        /* DXGK_ENGINE_TYPE */
    WCHAR   FriendlyName[DXGK_MAX_METADATA_NAME_LENGTH];
    UINT32  Flags;             /* DXGK_NODEMETADATA_FLAGS (WDDM 2.2+) */
    BOOLEAN GpuMmuSupported;
    BOOLEAN IoMmuSupported;
} DXGK_NODEMETADATA;

typedef struct _D3DKMT_NODEMETADATA {
    UINT              NodeOrdinalAndAdapterIndex;
    DXGK_NODEMETADATA NodeData;
} D3DKMT_NODEMETADATA;
#pragma pack(pop)

typedef enum _D3DKMT_QUERYSTATISTICS_TYPE {
    D3DKMT_QUERYSTATISTICS_ADAPTER = 0,
    D3DKMT_QUERYSTATISTICS_NODE    = 5
} D3DKMT_QUERYSTATISTICS_TYPE;

/* No SDK é uma união de várias estruturas de resultado; aqui ficam só os
 * campos lidos (que estão no início delas) e o tamanho total da união. */
typedef union _D3DKMT_QUERYSTATISTICS_RESULT {
    struct {
        ULONG NbSegments;
        ULONG NodeCount;
    } AdapterInformation;
    struct {
        struct {
            LARGE_INTEGER RunningTime;   /* em unidades de 100 ns */
        } GlobalInformation;
    } NodeInformation;
    UINT64 Reserved_[97];
} D3DKMT_QUERYSTATISTICS_RESULT;

typedef struct _D3DKMT_QUERYSTATISTICS {
    D3DKMT_QUERYSTATISTICS_TYPE   Type;
    LUID                          AdapterLuid;
    HANDLE                        hProcess;
    D3DKMT_QUERYSTATISTICS_RESULT QueryResult;
    union {
        struct { ULONG NodeId; } QueryNode;
        ULONG Reserved_;
    };
} D3DKMT_QUERYSTATISTICS;

#ifdef _WIN64
_Static_assert(sizeof(D3DKMT_QUERYSTATISTICS) == 0x328, "D3DKMT_QUERYSTATISTICS difere do SDK");
_Static_assert(offsetof(D3DKMT_QUERYSTATISTICS, QueryResult) == 24, "QueryResult fora do lugar");
_Static_assert(sizeof(D3DKMT_NODEMETADATA) == 78, "D3DKMT_NODEMETADATA difere do SDK");
_Static_assert(sizeof(D3DKMT_QUERYADAPTERINFO) == 24, "D3DKMT_QUERYADAPTERINFO difere do SDK");
#endif

NTSTATUS APIENTRY D3DKMTOpenAdapterFromLuid(D3DKMT_OPENADAPTERFROMLUID *);
NTSTATUS APIENTRY D3DKMTCloseAdapter(const D3DKMT_CLOSEADAPTER *);
NTSTATUS APIENTRY D3DKMTQueryAdapterInfo(const D3DKMT_QUERYADAPTERINFO *);
NTSTATUS APIENTRY D3DKMTQueryStatistics(const D3DKMT_QUERYSTATISTICS *);
#endif
