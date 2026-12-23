#pragma once

#include "esp_err.h"
#include "system_telemetry.h"
#if CONFIG_APP_ELECTRA_E2E_TEST
#include "ui_core/ui_action_queue.h"
#endif

esp_err_t ProductionUi_Init(const char *build_profile);
void ProductionUi_ProtocolReady();
void ProductionUi_UpdateTelemetry(const SystemTelemetrySnapshot &snapshot);

#if CONFIG_APP_ELECTRA_E2E_TEST
// Development-only injection at the same queue boundary used by touch input.
esp_err_t ProductionUi_InjectDevelopmentAction(
    const ui_core::UiAction &action);
#endif
