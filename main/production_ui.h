#pragma once

#include "esp_err.h"
#include "system_telemetry.h"

esp_err_t ProductionUi_Init(const char *build_profile);
void ProductionUi_ProtocolReady();
void ProductionUi_UpdateTelemetry(const SystemTelemetrySnapshot &snapshot);
