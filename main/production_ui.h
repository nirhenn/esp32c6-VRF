#pragma once

#include "system_telemetry.h"

void ProductionUi_Init(const char *build_profile);
void ProductionUi_UpdateTelemetry(const SystemTelemetrySnapshot &snapshot);
