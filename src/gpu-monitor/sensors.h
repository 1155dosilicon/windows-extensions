/* Contrato entre gpu.c e os backends de sensores de cada fabricante.
 *
 * O gpu.c cuida de tudo que é genérico (DXGI, D3DKMT, PDH) e serve para qualquer
 * placa. Temperatura, clocks, ventoinha etc. só existem nas bibliotecas de cada
 * fabricante: cada uma vira um GpuSensors (adl.c = AMD, nv.c = NVIDIA).
 *
 * Toda leitura retorna 1 se deu certo e 0 se falhou ou o sensor não existe.
 * As bibliotecas são carregadas em tempo de execução e podem faltar: nesse caso
 * init() retorna 0 e o gpu.c tenta de novo na próxima amostra.
 *
 * refresh() (opcional) é chamado uma vez por amostra, antes das leituras: o
 * backend lê ali, de uma vez, o que várias leituras usam (no ADL, a mesma
 * estrutura dá clocks, atividade e PCIe, e cada chamada custa centenas de µs). */
#pragma once
#include <windows.h>

/* Identificação da placa escolhida no DXGI, para o backend achar a mesma. */
typedef struct {
    LUID luid;
    UINT vendor, device, subsys, revision;
} GpuId;

typedef struct {
    const wchar_t *vendorName;          /* "AMD", "NVIDIA" */
    UINT           vendorId;            /* VendorId PCI */
    int  (*init)(const GpuId *id);      /* 1 = achou a placa na biblioteca */
    void (*shutdown)(void);
    void (*refresh)(void);              /* opcional (NULL): 1x por amostra, antes das leituras */
    int  (*temp)(double *c);
    int  (*clocks)(double *coreMhz, double *memMhz);
    int  (*fan)(double *rpm, double *pct);       /* rpm/pct < 0 = não informado */
    int  (*power)(double *w);
    int  (*activity)(double *pct);               /* uso informado pelo próprio driver */
    int  (*pcie)(int *gen, int *lanes, int *maxLanes);  /* gen/maxLanes <= 0 = não informado */
    int  (*pstate)(int *p);                      /* opcional (NULL): estado de desempenho P0..P15 */
    void (*dump)(void (*out)(const wchar_t *));
} GpuSensors;
