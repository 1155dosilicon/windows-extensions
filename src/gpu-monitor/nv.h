/* Sensores da GPU NVIDIA via NVML (nvml.dll) com NVAPI (nvapi64.dll) de reserva.
 * As duas vêm com o driver e são carregadas dinamicamente: não precisa de SDK. */
#pragma once
#include "sensors.h"

extern const GpuSensors nv_sensors;
