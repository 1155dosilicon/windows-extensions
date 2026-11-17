/* Sensores da GPU AMD via AMD Display Library (atiadlxx.dll, vem com o driver).
 * Carregada dinamicamente: não precisa do SDK da AMD para compilar. */
#pragma once
#include "sensors.h"

extern const GpuSensors adl_sensors;
