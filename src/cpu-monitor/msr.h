/* Leitura de MSRs da CPU Intel pelo PawnIO (driver aberto e assinado,
 * https://github.com/namazso/PawnIO) com o módulo IntelMSR (LGPL-2.1).
 * O módulo só permite ler uma lista fixa de MSRs (térmicos, energia, clocks). */
#pragma once
#include <windows.h>

typedef enum {
    MSR_OK = 0,
    MSR_NO_DRIVER,      /* PawnIO não instalado */
    MSR_NO_ADMIN,       /* precisa rodar como administrador */
    MSR_NO_MODULE,      /* IntelMSR.bin não encontrado ao lado do .exe */
    MSR_NOT_INTEL,
    MSR_FAILED,
} MsrStatus;

MsrStatus msr_open(void);
void      msr_close(void);
int       msr_ready(void);
/* lê o MSR no processador lógico `cpu` (fixa a afinidade da thread) */
int       msr_read(int cpu, DWORD msr, ULONG64 *value);
/* lê n MSRs no processador lógico `cpu` com uma troca de afinidade só; ok[i] = 1
 * se a leitura i deu certo (senão value[i] = 0) */
void      msr_read_n(int cpu, const DWORD *msr, int n, ULONG64 *value, int *ok);
const wchar_t *msr_status_text(MsrStatus s);
