#pragma once

#include "esp_err.h"

// Starts the explicitly armed, development-only one-shot runner. Release and
// ordinary development builds return ESP_ERR_NOT_SUPPORTED.
esp_err_t ElectraE2e_Start();
