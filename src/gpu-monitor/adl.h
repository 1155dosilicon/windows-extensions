/* Sensores da GPU AMD via AMD Display Library (atiadlxx.dll, vem com o driver).
 * Carregada dinamicamente: não precisa do SDK da AMD para compilar. */
#pragma once
#include <windows.h>

int  adl_init(UINT pciDeviceId);    /* 1 = achou a placa no ADL */
void adl_shutdown(void);

int  adl_temp(double *c);
int  adl_clocks(double *coreMhz, double *memMhz);
int  adl_activity(double *pct);     /* uso informado pelo próprio driver */
int  adl_fan(double *rpm, double *pct);
int  adl_power(double *w);
int  adl_pcie(int *gen, int *lanes, int *maxLanes);
int  adl_od_version(void);

void adl_dump(void (*out)(const wchar_t *));
