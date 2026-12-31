#include "system_telemetry.h"

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_task_wdt.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sdkconfig.h"

#include <mutex>

namespace {

constexpr char kTag[] = "telemetry";
constexpr uint32_t kTaskStackBytes = 4096;
SystemTelemetryCallback g_callback = nullptr;
std::mutex g_snapshot_mutex;
SystemTelemetrySnapshot g_latest_snapshot{};

SystemTelemetrySnapshot Capture(bool watchdog_healthy)
{
    return {
        .free_heap_bytes = esp_get_free_heap_size(),
        .minimum_free_heap_bytes = esp_get_minimum_free_heap_size(),
        .largest_internal_block_bytes =
            heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL),
        .telemetry_stack_high_water_bytes =
            static_cast<uint32_t>(uxTaskGetStackHighWaterMark(nullptr)),
        .uptime_seconds =
            static_cast<uint32_t>(esp_timer_get_time() / 1000000ULL),
        .reset_reason = static_cast<int>(esp_reset_reason()),
#if CONFIG_ESP_TASK_WDT_EN
        .task_watchdog_enabled = true,
#else
        .task_watchdog_enabled = false,
#endif
        .task_watchdog_healthy = watchdog_healthy,
    };
}

void TelemetryTask(void *argument)
{
    (void)argument;
    bool watchdog_subscribed = false;
    bool watchdog_healthy = false;
    uint32_t seconds_until_report = 0;

#if CONFIG_ESP_TASK_WDT_EN
    const esp_err_t subscribe_result = esp_task_wdt_add(nullptr);
    watchdog_subscribed = subscribe_result == ESP_OK;
    watchdog_healthy = watchdog_subscribed;
    if (!watchdog_subscribed) {
        ESP_LOGW(kTag, "Could not subscribe telemetry task to watchdog: %s",
                 esp_err_to_name(subscribe_result));
    }
#endif

    while (true) {
#if CONFIG_ESP_TASK_WDT_EN
        if (watchdog_subscribed) {
            watchdog_healthy = esp_task_wdt_reset() == ESP_OK;
        }
#endif
        if (seconds_until_report == 0) {
            const SystemTelemetrySnapshot snapshot = Capture(watchdog_healthy);
            {
                std::lock_guard<std::mutex> lock(g_snapshot_mutex);
                g_latest_snapshot = snapshot;
            }
            ESP_LOGI(kTag,
                     "uptime=%lus heap_free=%u heap_min=%u largest=%u "
                     "stack_hwm=%lu watchdog=%s reset_reason=%d",
                     static_cast<unsigned long>(snapshot.uptime_seconds),
                     static_cast<unsigned>(snapshot.free_heap_bytes),
                     static_cast<unsigned>(snapshot.minimum_free_heap_bytes),
                     static_cast<unsigned>(snapshot.largest_internal_block_bytes),
                     static_cast<unsigned long>(snapshot.telemetry_stack_high_water_bytes),
                     snapshot.task_watchdog_healthy ? "healthy" : "not-subscribed",
                     snapshot.reset_reason);
            if (g_callback != nullptr) {
                g_callback(snapshot);
            }
            seconds_until_report = CONFIG_APP_TELEMETRY_INTERVAL_SECONDS;
        }
        --seconds_until_report;
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
}

}  // namespace

void SystemTelemetry_Start(SystemTelemetryCallback callback)
{
    g_callback = callback;
    const BaseType_t created = xTaskCreate(
        TelemetryTask, "system_telemetry", kTaskStackBytes, nullptr, 2, nullptr);
    if (created != pdPASS) {
        ESP_LOGE(kTag, "Could not create telemetry task");
    }
}

SystemTelemetrySnapshot SystemTelemetry_GetLatest()
{
    std::lock_guard<std::mutex> lock(g_snapshot_mutex);
    return g_latest_snapshot;
}
