#include "matter_ui.h"

#include <atomic>
#include <cstdint>
#include <limits>

#include "esp_err.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lvgl.h"

#include "matter_probe.h"

namespace {

constexpr uint32_t kResetHoldMilliseconds = 3000;

lv_obj_t *g_status_label = nullptr;
lv_obj_t *g_reset_confirm = nullptr;
lv_obj_t *g_hold_label = nullptr;
lv_timer_t *g_hold_timer = nullptr;
uint32_t g_hold_started_at = 0;
std::atomic<bool> g_reset_triggered{false};
std::atomic<int32_t> g_reset_result{ESP_OK};

void ResetMatterTask(void *)
{
    const esp_err_t result = MatterProbe_FactoryReset();
    // The device normally reboots on success. Publish failures for the LVGL
    // polling timer; this worker must never touch LVGL objects directly.
    g_reset_result.store(result);
    vTaskDelete(nullptr);
}

const char *StateLabel(MatterProbeState state)
{
    switch (state) {
        case MatterProbeState::kCommissionable: return "ready to pair";
        case MatterProbeState::kPairing: return "pairing";
        case MatterProbeState::kOperational: return "paired";
        case MatterProbeState::kFailed: return "error";
        default: return "starting";
    }
}

void StopHoldTimer()
{
    if (g_hold_timer != nullptr) {
        lv_timer_delete(g_hold_timer);
        g_hold_timer = nullptr;
    }
}

void CloseResetConfirm(lv_event_t *)
{
    StopHoldTimer();
    if (g_reset_confirm != nullptr) {
        lv_obj_delete(g_reset_confirm);
        g_reset_confirm = nullptr;
        g_hold_label = nullptr;
    }
    g_reset_triggered.store(false);
}

void HoldTick(lv_timer_t *)
{
    const uint32_t elapsed = lv_tick_elaps(g_hold_started_at);
    if (elapsed < kResetHoldMilliseconds) {
        const uint32_t remaining =
            (kResetHoldMilliseconds - elapsed + 999) / 1000;
        lv_label_set_text_fmt(g_hold_label, "Keep holding... %lu",
                              static_cast<unsigned long>(remaining));
        return;
    }

    g_reset_triggered.store(true);
    g_reset_result.store(std::numeric_limits<int32_t>::min());
    StopHoldTimer();
    lv_label_set_text(g_hold_label, "Resetting Matter...");
    if (xTaskCreate(ResetMatterTask, "matter_reset", 4096, nullptr, 4,
                    nullptr) != pdPASS) {
        g_reset_triggered.store(false);
        g_reset_result.store(ESP_ERR_NO_MEM);
        lv_label_set_text(g_hold_label, "Reset failed: no task memory");
    }
}

void HandleHold(lv_event_t *event)
{
    if (g_reset_triggered.load()) {
        return;
    }
    const lv_event_code_t code = lv_event_get_code(event);
    if (code == LV_EVENT_PRESSED) {
        StopHoldTimer();
        g_hold_started_at = lv_tick_get();
        lv_label_set_text(g_hold_label, "Keep holding... 3");
        g_hold_timer = lv_timer_create(HoldTick, 50, nullptr);
    } else if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) {
        StopHoldTimer();
        lv_label_set_text(g_hold_label, "Hold 3 seconds to reset");
    }
}

void OpenResetConfirm(lv_event_t *)
{
    if (g_reset_confirm != nullptr) {
        return;
    }
    g_reset_confirm = lv_obj_create(lv_layer_top());
    lv_obj_set_size(g_reset_confirm, 420, 260);
    lv_obj_center(g_reset_confirm);
    lv_obj_set_flex_flow(g_reset_confirm, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_all(g_reset_confirm, 16, 0);
    lv_obj_set_style_pad_gap(g_reset_confirm, 10, 0);

    lv_obj_t *message = lv_label_create(g_reset_confirm);
    lv_obj_set_width(message, LV_PCT(100));
    lv_label_set_text(message,
                      "Reset Matter fabrics and Matter Wi-Fi only?\n"
                      "Zigbee pairing, zone settings, and endpoint identities "
                      "will remain.");
    lv_label_set_long_mode(message, LV_LABEL_LONG_WRAP);

    g_hold_label = lv_label_create(g_reset_confirm);
    lv_label_set_text(g_hold_label, "Hold 3 seconds to reset");

    lv_obj_t *actions = lv_obj_create(g_reset_confirm);
    lv_obj_remove_style_all(actions);
    lv_obj_set_size(actions, LV_PCT(100), 54);
    lv_obj_set_flex_flow(actions, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_gap(actions, 10, 0);

    lv_obj_t *cancel = lv_button_create(actions);
    lv_obj_set_flex_grow(cancel, 1);
    lv_obj_t *cancel_label = lv_label_create(cancel);
    lv_label_set_text(cancel_label, "Cancel");
    lv_obj_center(cancel_label);
    lv_obj_add_event_cb(cancel, CloseResetConfirm, LV_EVENT_CLICKED, nullptr);

    lv_obj_t *reset = lv_button_create(actions);
    lv_obj_set_flex_grow(reset, 2);
    lv_obj_set_style_bg_color(reset, lv_palette_main(LV_PALETTE_RED), 0);
    lv_obj_t *reset_label = lv_label_create(reset);
    lv_label_set_text(reset_label, "Hold: Reset Matter");
    lv_obj_center(reset_label);
    lv_obj_add_event_cb(reset, HandleHold, LV_EVENT_PRESSED, nullptr);
    lv_obj_add_event_cb(reset, HandleHold, LV_EVENT_RELEASED, nullptr);
    lv_obj_add_event_cb(reset, HandleHold, LV_EVENT_PRESS_LOST, nullptr);
}

void PollState(lv_timer_t *)
{
    if (g_status_label == nullptr) {
        return;
    }
    const int32_t reset_result = g_reset_result.load();
    if (g_reset_triggered.load() &&
        reset_result != std::numeric_limits<int32_t>::min() &&
        reset_result != ESP_OK) {
        g_reset_triggered.store(false);
        if (g_hold_label != nullptr) {
            lv_label_set_text_fmt(g_hold_label, "Reset failed: %s",
                                  esp_err_to_name(reset_result));
        }
    }
    const MatterProbeSnapshot snapshot = MatterProbe_GetSnapshot();
    if (snapshot.state == MatterProbeState::kOperational) {
        lv_label_set_text_fmt(g_status_label, "Matter %s  fabrics %u",
                              StateLabel(snapshot.state), snapshot.fabric_count);
    } else {
        lv_label_set_text_fmt(g_status_label, "Matter %s",
                              StateLabel(snapshot.state));
    }
}

}  // namespace

void MatterUi_Init()
{
    lv_obj_t *panel = lv_obj_create(lv_layer_top());
    lv_obj_remove_style_all(panel);
    lv_obj_set_size(panel, 270, 42);
    lv_obj_align(panel, LV_ALIGN_TOP_RIGHT, -8, 58);
    lv_obj_set_flex_flow(panel, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_gap(panel, 8, 0);

    lv_obj_t *reset = lv_button_create(panel);
    lv_obj_t *reset_label = lv_label_create(reset);
    lv_label_set_text(reset_label, "Reset Matter");
    lv_obj_center(reset_label);
    lv_obj_add_event_cb(reset, OpenResetConfirm, LV_EVENT_CLICKED, nullptr);

    g_status_label = lv_label_create(panel);
    lv_obj_set_flex_grow(g_status_label, 1);
    lv_label_set_text(g_status_label, "Matter starting");
    lv_timer_create(PollState, 500, nullptr);
}
