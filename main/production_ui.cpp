#include "production_ui.h"

#include <array>
#include <atomic>
#include <cstdint>
#include <cstdio>

#include "esp_timer.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lvgl.h"
#include "lvgl_bsp.h"
#include "sdkconfig.h"
#include "nvs.h"

#include "build_profile.h"
#include "simulated_zones.h"
#include "ui_core/ui_action_queue.h"
#include "ui_core/ui_model.h"
#include "ui_core/setup_flow.h"
#include "wifi_manager.h"
#include "zigbee_probe.h"
#if CONFIG_APP_PROFILE_ZIGBEE_MATTER
#include "matter_probe.h"
#endif

namespace {

using ui_core::UiAction;
using ui_core::UiActionStatus;
using ui_core::UiActionType;
using ui_core::UiModel;
using ui_core::UiScreen;
using ui_core::UiSubsystemState;
using ui_core::UiZoneModel;
using ui_core::UiZoneState;

constexpr uint32_t kControllerPeriodMs = 100;
constexpr int64_t kReadbackDelayUs = 1200LL * 1000;
constexpr uint32_t kBg = 0x000000;
constexpr uint32_t kSurface = 0x12161B;
constexpr uint32_t kSurface2 = 0x1A2028;
constexpr uint32_t kBorder = 0x2A313B;
constexpr uint32_t kText = 0xF2F4F7;
constexpr uint32_t kMuted = 0x98A2B3;
constexpr uint32_t kReady = 0x7BE0A3;
constexpr uint32_t kSending = 0xFFC266;
constexpr uint32_t kOffline = 0xFF8A8A;
constexpr uint32_t kPrimary = 0xE8EEF6;
constexpr uint32_t kPrimaryText = 0x0A0D12;
constexpr int64_t kSetupHoldUs = 2LL * 1000 * 1000;
constexpr char kSetupNvsNamespace[] = "ui_setup";
constexpr char kSetupNvsKey[] = "progress";
constexpr char kTag[] = "production_ui";

struct ActionBinding {
    UiAction action{};
    lv_obj_t *object = nullptr;
    int64_t pressed_at_us = 0;
    int64_t hold_us = 0;
    bool emitted = false;
};

struct PendingAction {
    bool active = false;
    UiAction action{};
    int64_t apply_at_us = 0;
};

struct HomeWidgets {
    lv_obj_t *root = nullptr;
    lv_obj_t *summary = nullptr;
    std::array<lv_obj_t *, zone_core::kMaxEnabledZones> chips{};
    std::array<lv_obj_t *, 4> subsystem_status{};
    lv_obj_t *telemetry = nullptr;
};

struct ZonesWidgets {
    lv_obj_t *root = nullptr;
    lv_obj_t *connectivity = nullptr;
    std::array<lv_obj_t *, 4> cards{};
    std::array<lv_obj_t *, 4> names{};
    std::array<lv_obj_t *, 4> statuses{};
    std::array<lv_obj_t *, 4> temperatures{};
    std::array<lv_obj_t *, 4> details{};
    std::array<ActionBinding *, 4> card_actions{};
    lv_obj_t *page = nullptr;
    lv_obj_t *counts = nullptr;
    lv_obj_t *previous = nullptr;
    lv_obj_t *next = nullptr;
    ActionBinding *previous_action = nullptr;
    ActionBinding *next_action = nullptr;
};

struct DetailWidgets {
    lv_obj_t *root = nullptr;
    lv_obj_t *name = nullptr;
    lv_obj_t *position = nullptr;
    lv_obj_t *power = nullptr;
    lv_obj_t *room = nullptr;
    lv_obj_t *activity = nullptr;
    lv_obj_t *target = nullptr;
    lv_obj_t *target_note = nullptr;
    std::array<lv_obj_t *, 6> modes{};
    std::array<lv_obj_t *, 4> fans{};
    lv_obj_t *status = nullptr;
    ActionBinding *power_action = nullptr;
    ActionBinding *minus_action = nullptr;
    ActionBinding *plus_action = nullptr;
    std::array<ActionBinding *, 6> mode_actions{};
    std::array<ActionBinding *, 4> fan_actions{};
    ActionBinding *previous_action = nullptr;
    ActionBinding *next_action = nullptr;
};

struct SetupWidgets {
    lv_obj_t *root = nullptr;
    lv_obj_t *profile = nullptr;
    lv_obj_t *progress = nullptr;
    lv_obj_t *progress_detail = nullptr;
    lv_obj_t *advance = nullptr;
    lv_obj_t *defer = nullptr;
    std::array<lv_obj_t *, 8> cards{};
    std::array<lv_obj_t *, 8> statuses{};
};

struct SectionWidgets {
    lv_obj_t *root = nullptr;
    lv_obj_t *title = nullptr;
    lv_obj_t *profile = nullptr;
    lv_obj_t *status = nullptr;
    lv_obj_t *detail = nullptr;
};

ui_core::UiActionQueue g_actions;
UiModel g_model{};
std::array<PendingAction, zone_core::kMaxEnabledZones> g_pending{};
std::array<ActionBinding, 64> g_bindings{};
std::size_t g_binding_count = 0;
HomeWidgets g_home{};
ZonesWidgets g_zones{};
DetailWidgets g_detail{};
SetupWidgets g_setup{};
SectionWidgets g_section{};
ui_core::SetupProgress g_setup_progress{};
bool g_setup_progress_loaded = false;
std::atomic<bool> g_controller_started{false};
std::atomic<bool> g_protocol_ready{false};
std::atomic<bool> g_queue_full{false};

const char *ProfileLabel()
{
    switch (GetBuildProfile()) {
        case BuildProfile::kZigbeeMatter: return "zigbee-matter · ccm15";
        case BuildProfile::kZigbeeHap: return "zigbee-hap · ccm15";
        case BuildProfile::kZigbeeProbe: return "zigbee-probe · ccm15";
    }
    return "Development build";
}

ui_core::UiProfile ProfileValue()
{
    switch (GetBuildProfile()) {
        case BuildProfile::kZigbeeMatter:
            return ui_core::UiProfile::kZigbeeMatter;
        case BuildProfile::kZigbeeHap:
            return ui_core::UiProfile::kZigbeeHap;
        case BuildProfile::kZigbeeProbe:
            return ui_core::UiProfile::kZigbeeProbe;
    }
    return ui_core::UiProfile::kZigbeeProbe;
}

zone_core::HvacMode ToCoreMode(HvacMode mode)
{
    switch (mode) {
        case HvacMode::kAuto: return zone_core::HvacMode::kAuto;
        case HvacMode::kCool: return zone_core::HvacMode::kCool;
        case HvacMode::kHeat: return zone_core::HvacMode::kHeat;
        case HvacMode::kFanOnly: return zone_core::HvacMode::kFanOnly;
        case HvacMode::kDry: return zone_core::HvacMode::kDry;
        case HvacMode::kOff: return zone_core::HvacMode::kOff;
    }
    return zone_core::HvacMode::kOff;
}

HvacMode FromCoreMode(zone_core::HvacMode mode)
{
    switch (mode) {
        case zone_core::HvacMode::kAuto: return HvacMode::kAuto;
        case zone_core::HvacMode::kCool: return HvacMode::kCool;
        case zone_core::HvacMode::kHeat: return HvacMode::kHeat;
        case zone_core::HvacMode::kFanOnly: return HvacMode::kFanOnly;
        case zone_core::HvacMode::kDry: return HvacMode::kDry;
        case zone_core::HvacMode::kOff: return HvacMode::kOff;
    }
    return HvacMode::kOff;
}

zone_core::FanMode ToCoreFan(FanMode fan)
{
    switch (fan) {
        case FanMode::kLow: return zone_core::FanMode::kLow;
        case FanMode::kMedium: return zone_core::FanMode::kMedium;
        case FanMode::kHigh: return zone_core::FanMode::kHigh;
        case FanMode::kAuto: return zone_core::FanMode::kAuto;
        case FanMode::kOff: return zone_core::FanMode::kOff;
    }
    return zone_core::FanMode::kAuto;
}

FanMode FromCoreFan(zone_core::FanMode fan)
{
    switch (fan) {
        case zone_core::FanMode::kLow: return FanMode::kLow;
        case zone_core::FanMode::kMedium: return FanMode::kMedium;
        case zone_core::FanMode::kHigh: return FanMode::kHigh;
        case zone_core::FanMode::kAuto: return FanMode::kAuto;
        case zone_core::FanMode::kOff: return FanMode::kOff;
    }
    return FanMode::kAuto;
}

void SaveSetupProgress()
{
    if (!g_setup_progress_loaded) return;
    ui_core::SealSetupProgress(&g_setup_progress);
    nvs_handle_t handle = 0;
    if (nvs_open(kSetupNvsNamespace, NVS_READWRITE, &handle) != ESP_OK) return;
    esp_err_t result = nvs_set_blob(handle, kSetupNvsKey, &g_setup_progress,
                                    sizeof(g_setup_progress));
    if (result == ESP_OK) result = nvs_commit(handle);
    nvs_close(handle);
    if (result != ESP_OK) {
        ESP_LOGW(kTag, "Could not persist non-secret setup progress: %s",
                 esp_err_to_name(result));
    }
}

void TryLoadSetupProgress()
{
    if (g_setup_progress_loaded) return;
    nvs_handle_t handle = 0;
    const esp_err_t open_result =
        nvs_open(kSetupNvsNamespace, NVS_READWRITE, &handle);
    if (open_result != ESP_OK) return;
    ui_core::SetupProgress loaded{};
    std::size_t size = sizeof(loaded);
    const esp_err_t read_result =
        nvs_get_blob(handle, kSetupNvsKey, &loaded, &size);
    nvs_close(handle);
    const bool valid_blob = read_result == ESP_OK && size == sizeof(loaded) &&
        ui_core::NormalizeSetupProgress(&loaded, g_model.profile);
    if (!valid_blob) loaded = ui_core::NewSetupProgress(g_model.profile);
    g_setup_progress = loaded;
    g_setup_progress_loaded = true;
    g_model.setup_step = static_cast<uint8_t>(loaded.step);
    g_model.setup_complete = loaded.complete;
    if (!loaded.complete && !loaded.deferred) g_model.screen = UiScreen::kSetup;
    if (!valid_blob) SaveSetupProgress();
}

const char *ModeLabel(zone_core::HvacMode mode)
{
    switch (mode) {
        case zone_core::HvacMode::kAuto: return "Auto";
        case zone_core::HvacMode::kCool: return "Cool";
        case zone_core::HvacMode::kHeat: return "Heat";
        case zone_core::HvacMode::kFanOnly: return "Fan";
        case zone_core::HvacMode::kDry: return "Dry";
        case zone_core::HvacMode::kOff: return "Off";
    }
    return "Off";
}

const char *FanLabel(zone_core::FanMode fan)
{
    switch (fan) {
        case zone_core::FanMode::kLow: return "Low";
        case zone_core::FanMode::kMedium: return "Med";
        case zone_core::FanMode::kHigh: return "High";
        case zone_core::FanMode::kAuto: return "Auto";
        case zone_core::FanMode::kOff: return "Off";
    }
    return "Auto";
}

const char *SubsystemLabel(UiSubsystemState state)
{
    switch (state) {
        case UiSubsystemState::kReady: return "Ready";
        case UiSubsystemState::kConnecting: return "Connecting";
        case UiSubsystemState::kAttention: return "Attention";
        case UiSubsystemState::kOffline: return "Offline";
        case UiSubsystemState::kNotConfigured: return "Not configured";
    }
    return "Attention";
}

uint32_t StatusColor(UiSubsystemState state)
{
    switch (state) {
        case UiSubsystemState::kReady: return kReady;
        case UiSubsystemState::kConnecting: return 0x7DB8FF;
        case UiSubsystemState::kAttention: return kSending;
        case UiSubsystemState::kOffline: return kOffline;
        case UiSubsystemState::kNotConfigured: return kMuted;
    }
    return kMuted;
}

uint32_t ZoneColor(UiZoneState state)
{
    switch (state) {
        case UiZoneState::kConfirmed: return kReady;
        case UiZoneState::kSending:
        case UiZoneState::kRejected: return kSending;
        case UiZoneState::kOffline:
        case UiZoneState::kMissing: return kOffline;
        case UiZoneState::kWaiting:
        case UiZoneState::kStale: return kMuted;
    }
    return kMuted;
}

void StyleRoot(lv_obj_t *root)
{
    lv_obj_remove_style_all(root);
    lv_obj_set_size(root, 480, 480);
    lv_obj_set_style_bg_color(root, lv_color_hex(kBg), 0);
    lv_obj_set_style_bg_opa(root, LV_OPA_COVER, 0);
    lv_obj_set_style_text_color(root, lv_color_hex(kText), 0);
    lv_obj_set_style_pad_all(root, 16, 0);
    lv_obj_set_style_pad_gap(root, 10, 0);
    lv_obj_set_flex_flow(root, LV_FLEX_FLOW_COLUMN);
}

void StyleSurface(lv_obj_t *object, int radius = 16)
{
    lv_obj_set_style_bg_color(object, lv_color_hex(kSurface), 0);
    lv_obj_set_style_bg_opa(object, LV_OPA_90, 0);
    lv_obj_set_style_border_color(object, lv_color_hex(kBorder), 0);
    lv_obj_set_style_border_width(object, 1, 0);
    lv_obj_set_style_radius(object, radius, 0);
    lv_obj_set_style_text_color(object, lv_color_hex(kText), 0);
}

lv_obj_t *Button(lv_obj_t *parent, const char *text, int width, int height,
                 bool primary = false)
{
    lv_obj_t *button = lv_button_create(parent);
    lv_obj_set_size(button, width, height);
    StyleSurface(button, 14);
    if (primary) {
        lv_obj_set_style_bg_color(button, lv_color_hex(kPrimary), 0);
        lv_obj_set_style_bg_opa(button, LV_OPA_COVER, 0);
        lv_obj_set_style_text_color(button, lv_color_hex(kPrimaryText), 0);
    }
    lv_obj_t *label = lv_label_create(button);
    lv_label_set_text(label, text);
    lv_obj_center(label);
    return button;
}

ActionBinding *Bind(lv_obj_t *object, const UiAction &action,
                    lv_event_code_t event = LV_EVENT_CLICKED)
{
    if (g_binding_count >= g_bindings.size()) {
        return nullptr;
    }
    ActionBinding *binding = &g_bindings[g_binding_count++];
    binding->action = action;
    binding->object = object;
    lv_obj_add_event_cb(
        object,
        [](lv_event_t *lv_event) {
            auto *selected = static_cast<ActionBinding *>(
                lv_event_get_user_data(lv_event));
            if (selected == nullptr ||
                g_actions.Push(selected->action) != UiActionStatus::kOk) {
                g_queue_full.store(true);
            }
        },
        event, binding);
    return binding;
}

ActionBinding *BindHold(lv_obj_t *object, const UiAction &action,
                        int64_t hold_us)
{
    if (g_binding_count >= g_bindings.size()) return nullptr;
    ActionBinding *binding = &g_bindings[g_binding_count++];
    binding->action = action;
    binding->object = object;
    binding->hold_us = hold_us;
    lv_obj_add_event_cb(
        object,
        [](lv_event_t *event) {
            auto *selected = static_cast<ActionBinding *>(
                lv_event_get_user_data(event));
            if (selected == nullptr) return;
            const lv_event_code_t code = lv_event_get_code(event);
            if (code == LV_EVENT_PRESSED) {
                selected->pressed_at_us = esp_timer_get_time();
                selected->emitted = false;
                return;
            }
            if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) {
                selected->pressed_at_us = 0;
                selected->emitted = false;
                return;
            }
            if (code == LV_EVENT_PRESSING && !selected->emitted &&
                selected->pressed_at_us != 0 &&
                esp_timer_get_time() - selected->pressed_at_us >=
                    selected->hold_us) {
                selected->emitted = true;
                if (g_actions.Push(selected->action) != UiActionStatus::kOk) {
                    g_queue_full.store(true);
                }
            }
        },
        LV_EVENT_ALL, binding);
    return binding;
}

void SetVisible(lv_obj_t *object, bool visible)
{
    lv_obj_set_hidden(object, !visible);
}

void SetEnabled(lv_obj_t *object, bool enabled)
{
    if (enabled) {
        lv_obj_remove_state(object, LV_STATE_DISABLED);
    } else {
        lv_obj_add_state(object, LV_STATE_DISABLED);
    }
}

void CreateHome(lv_obj_t *screen)
{
    g_home.root = lv_obj_create(screen);
    StyleRoot(g_home.root);

    lv_obj_t *header = lv_obj_create(g_home.root);
    lv_obj_remove_style_all(header);
    lv_obj_set_size(header, LV_PCT(100), 42);
    lv_obj_set_flex_flow(header, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(header, LV_FLEX_ALIGN_SPACE_BETWEEN,
                          LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_t *title = lv_label_create(header);
    lv_label_set_text(title, "VRF Bridge");
    lv_obj_set_style_text_font(title, &lv_font_montserrat_16, 0);
    lv_obj_t *profile = lv_label_create(header);
    lv_label_set_text(profile, ProfileLabel());
    lv_obj_set_style_text_color(profile, lv_color_hex(kMuted), 0);

    lv_obj_t *summary = lv_button_create(g_home.root);
    lv_obj_set_size(summary, LV_PCT(100), 88);
    StyleSurface(summary);
    lv_obj_set_flex_flow(summary, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_all(summary, 10, 0);
    lv_obj_set_style_pad_gap(summary, 8, 0);
    g_home.summary = lv_label_create(summary);
    lv_obj_t *chips = lv_obj_create(summary);
    lv_obj_remove_style_all(chips);
    lv_obj_set_size(chips, LV_PCT(100), 28);
    lv_obj_set_flex_flow(chips, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_gap(chips, 6, 0);
    for (std::size_t index = 0; index < g_home.chips.size(); ++index) {
        g_home.chips[index] = lv_label_create(chips);
        lv_obj_set_size(g_home.chips[index], 32, 28);
        lv_obj_set_style_radius(g_home.chips[index], 8, 0);
        lv_obj_set_style_text_align(g_home.chips[index], LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_style_pad_top(g_home.chips[index], 6, 0);
    }
    UiAction open_zones{};
    open_zones.type = UiActionType::kNavigate;
    open_zones.screen = UiScreen::kZones;
    Bind(summary, open_zones);

    lv_obj_t *subsystems = lv_obj_create(g_home.root);
    lv_obj_remove_style_all(subsystems);
    lv_obj_set_size(subsystems, LV_PCT(100), 218);
    lv_obj_set_flex_flow(subsystems, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_gap(subsystems, 10, 0);
    const std::array<const char *, 4> names{"Wi-Fi", "HVAC", "Zigbee",
                                              "Ecosystem"};
    const std::array<UiScreen, 4> screens{UiScreen::kWifi, UiScreen::kHvac,
                                          UiScreen::kZigbee,
                                          UiScreen::kMatterOrHap};
    for (std::size_t row_index = 0; row_index < 2; ++row_index) {
        lv_obj_t *row = lv_obj_create(subsystems);
        lv_obj_remove_style_all(row);
        lv_obj_set_size(row, LV_PCT(100), 104);
        lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
        lv_obj_set_style_pad_gap(row, 10, 0);
        for (std::size_t column = 0; column < 2; ++column) {
            const std::size_t index = row_index * 2 + column;
            lv_obj_t *tile = lv_button_create(row);
            lv_obj_set_size(tile, 219, 104);
            StyleSurface(tile);
            lv_obj_set_flex_flow(tile, LV_FLEX_FLOW_COLUMN);
            lv_obj_set_style_pad_all(tile, 12, 0);
            lv_obj_set_style_pad_gap(tile, 8, 0);
            lv_obj_t *name = lv_label_create(tile);
            lv_label_set_text(name, names[index]);
            g_home.subsystem_status[index] = lv_label_create(tile);
            UiAction action{};
            action.type = UiActionType::kNavigate;
            action.screen = screens[index];
            Bind(tile, action);
        }
    }

    lv_obj_t *footer = lv_obj_create(g_home.root);
    lv_obj_remove_style_all(footer);
    lv_obj_set_size(footer, LV_PCT(100), 56);
    lv_obj_set_flex_flow(footer, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_gap(footer, 10, 0);
    lv_obj_t *zones = Button(footer, "Open zones  >", 302, 56, true);
    Bind(zones, open_zones);
    lv_obj_t *setup = Button(footer, "Setup · Hold 2 s", 136, 56);
    UiAction setup_action{};
    setup_action.type = UiActionType::kBeginSetup;
    BindHold(setup, setup_action, kSetupHoldUs);
    g_home.telemetry = lv_label_create(g_home.root);
    lv_obj_set_hidden(g_home.telemetry, true);
}

void CreateZones(lv_obj_t *screen)
{
    g_zones.root = lv_obj_create(screen);
    StyleRoot(g_zones.root);
    SetVisible(g_zones.root, false);

    lv_obj_t *header = lv_obj_create(g_zones.root);
    lv_obj_remove_style_all(header);
    lv_obj_set_size(header, LV_PCT(100), 48);
    lv_obj_set_flex_flow(header, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(header, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER);
    lv_obj_t *back = Button(header, "<", 48, 48);
    UiAction home{};
    home.type = UiActionType::kNavigate;
    home.screen = UiScreen::kHome;
    Bind(back, home);
    lv_obj_t *title = lv_label_create(header);
    lv_obj_set_width(title, 82);
    lv_label_set_text(title, "Zones");
    lv_obj_set_style_text_font(title, &lv_font_montserrat_16, 0);
    g_zones.connectivity = lv_label_create(header);
    lv_obj_set_flex_grow(g_zones.connectivity, 1);
    lv_obj_set_style_text_align(g_zones.connectivity, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_set_style_text_color(g_zones.connectivity, lv_color_hex(kMuted), 0);

    lv_obj_t *grid = lv_obj_create(g_zones.root);
    lv_obj_remove_style_all(grid);
    lv_obj_set_size(grid, LV_PCT(100), 310);
    lv_obj_set_flex_flow(grid, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_gap(grid, 10, 0);
    for (std::size_t row_index = 0; row_index < 2; ++row_index) {
        lv_obj_t *row = lv_obj_create(grid);
        lv_obj_remove_style_all(row);
        lv_obj_set_size(row, LV_PCT(100), 150);
        lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
        lv_obj_set_style_pad_gap(row, 10, 0);
        for (std::size_t column = 0; column < 2; ++column) {
            const std::size_t index = row_index * 2 + column;
            g_zones.cards[index] = lv_button_create(row);
            lv_obj_set_size(g_zones.cards[index], 219, 150);
            StyleSurface(g_zones.cards[index]);
            lv_obj_set_flex_flow(g_zones.cards[index], LV_FLEX_FLOW_COLUMN);
            lv_obj_set_style_pad_all(g_zones.cards[index], 12, 0);
            lv_obj_set_style_pad_gap(g_zones.cards[index], 7, 0);
            g_zones.names[index] = lv_label_create(g_zones.cards[index]);
            lv_obj_set_width(g_zones.names[index], LV_PCT(100));
            lv_label_set_long_mode(g_zones.names[index], LV_LABEL_LONG_DOT);
            g_zones.statuses[index] = lv_label_create(g_zones.cards[index]);
            g_zones.temperatures[index] = lv_label_create(g_zones.cards[index]);
            lv_obj_set_style_text_font(g_zones.temperatures[index],
                                       &lv_font_montserrat_16, 0);
            g_zones.details[index] = lv_label_create(g_zones.cards[index]);
            lv_obj_set_style_text_color(g_zones.details[index],
                                        lv_color_hex(kMuted), 0);
            UiAction action{};
            action.type = UiActionType::kOpenZone;
            g_zones.card_actions[index] = Bind(g_zones.cards[index], action);
        }
    }

    lv_obj_t *footer = lv_obj_create(g_zones.root);
    lv_obj_remove_style_all(footer);
    lv_obj_set_size(footer, LV_PCT(100), 56);
    lv_obj_set_flex_flow(footer, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(footer, LV_FLEX_ALIGN_SPACE_BETWEEN,
                          LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    g_zones.previous = Button(footer, "< Prev", 96, 56);
    UiAction page{};
    page.type = UiActionType::kSelectDashboardPage;
    g_zones.previous_action = Bind(g_zones.previous, page);
    lv_obj_t *page_info = lv_obj_create(footer);
    lv_obj_remove_style_all(page_info);
    lv_obj_set_size(page_info, 220, 56);
    lv_obj_set_flex_flow(page_info, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(page_info, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER);
    g_zones.page = lv_label_create(page_info);
    g_zones.counts = lv_label_create(page_info);
    lv_obj_set_style_text_color(g_zones.counts, lv_color_hex(kMuted), 0);
    g_zones.next = Button(footer, "Next >", 96, 56);
    g_zones.next_action = Bind(g_zones.next, page);
}

void CreateDetail(lv_obj_t *screen)
{
    g_detail.root = lv_obj_create(screen);
    StyleRoot(g_detail.root);
    SetVisible(g_detail.root, false);

    lv_obj_t *header = lv_obj_create(g_detail.root);
    lv_obj_remove_style_all(header);
    lv_obj_set_size(header, LV_PCT(100), 48);
    lv_obj_set_flex_flow(header, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(header, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER);
    lv_obj_t *back = Button(header, "<", 48, 48);
    UiAction zones{};
    zones.type = UiActionType::kNavigate;
    zones.screen = UiScreen::kZones;
    Bind(back, zones);
    g_detail.name = lv_label_create(header);
    lv_obj_set_width(g_detail.name, 168);
    lv_label_set_long_mode(g_detail.name, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_font(g_detail.name, &lv_font_montserrat_16, 0);
    g_detail.position = lv_label_create(header);
    lv_obj_set_width(g_detail.position, 112);
    lv_obj_set_style_text_color(g_detail.position, lv_color_hex(kMuted), 0);
    g_detail.power = Button(header, "Off", 72, 48);
    UiAction power{};
    power.type = UiActionType::kSetPower;
    g_detail.power_action = Bind(g_detail.power, power);

    lv_obj_t *body = lv_obj_create(g_detail.root);
    lv_obj_remove_style_all(body);
    lv_obj_set_size(body, LV_PCT(100), 150);
    lv_obj_set_flex_flow(body, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_gap(body, 10, 0);
    lv_obj_t *room = lv_obj_create(body);
    lv_obj_remove_style_all(room);
    lv_obj_set_size(room, 202, 150);
    lv_obj_set_flex_flow(room, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(room, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_START,
                          LV_FLEX_ALIGN_CENTER);
    lv_obj_t *room_title = lv_label_create(room);
    lv_label_set_text(room_title, "ROOM");
    lv_obj_set_style_text_color(room_title, lv_color_hex(kMuted), 0);
    g_detail.room = lv_label_create(room);
#if LV_FONT_MONTSERRAT_48
    lv_obj_set_style_text_font(g_detail.room, &lv_font_montserrat_48, 0);
#endif
    g_detail.activity = lv_label_create(room);

    lv_obj_t *target = lv_obj_create(body);
    lv_obj_set_size(target, 236, 150);
    StyleSurface(target);
    lv_obj_set_flex_flow(target, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(target, LV_FLEX_ALIGN_SPACE_BETWEEN,
                          LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_t *target_title = lv_label_create(target);
    lv_label_set_text(target_title, "TARGET");
    lv_obj_set_style_text_color(target_title, lv_color_hex(kMuted), 0);
    lv_obj_t *stepper = lv_obj_create(target);
    lv_obj_remove_style_all(stepper);
    lv_obj_set_size(stepper, LV_PCT(100), 56);
    lv_obj_set_flex_flow(stepper, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(stepper, LV_FLEX_ALIGN_SPACE_BETWEEN,
                          LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_t *minus = Button(stepper, "-", 56, 56);
    UiAction setpoint{};
    setpoint.type = UiActionType::kSetCoolingSetpoint;
    g_detail.minus_action = Bind(minus, setpoint);
    g_detail.target = lv_label_create(stepper);
#if LV_FONT_MONTSERRAT_40
    lv_obj_set_style_text_font(g_detail.target, &lv_font_montserrat_40, 0);
#endif
    lv_obj_t *plus = Button(stepper, "+", 56, 56);
    g_detail.plus_action = Bind(plus, setpoint);
    g_detail.target_note = lv_label_create(target);
    lv_obj_set_style_text_color(g_detail.target_note, lv_color_hex(kMuted), 0);

    lv_obj_t *modes = lv_obj_create(g_detail.root);
    lv_obj_remove_style_all(modes);
    lv_obj_set_size(modes, LV_PCT(100), 56);
    lv_obj_set_flex_flow(modes, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_gap(modes, 6, 0);
    const std::array<const char *, 6> mode_names{"Off", "Auto", "Cool", "Heat",
                                                 "Fan", "Dry"};
    const std::array<zone_core::HvacMode, 6> mode_values{
        zone_core::HvacMode::kOff, zone_core::HvacMode::kAuto,
        zone_core::HvacMode::kCool, zone_core::HvacMode::kHeat,
        zone_core::HvacMode::kFanOnly, zone_core::HvacMode::kDry};
    for (std::size_t index = 0; index < mode_names.size(); ++index) {
        g_detail.modes[index] = Button(modes, mode_names[index], 69, 56);
        UiAction mode{};
        mode.type = UiActionType::kSetMode;
        mode.value = static_cast<int32_t>(mode_values[index]);
        g_detail.mode_actions[index] = Bind(g_detail.modes[index], mode);
    }

    lv_obj_t *fans = lv_obj_create(g_detail.root);
    lv_obj_remove_style_all(fans);
    lv_obj_set_size(fans, LV_PCT(100), 48);
    lv_obj_set_flex_flow(fans, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_gap(fans, 6, 0);
    lv_obj_t *fan_title = lv_label_create(fans);
    lv_obj_set_size(fan_title, 40, 48);
    lv_obj_set_style_pad_top(fan_title, 16, 0);
    lv_label_set_text(fan_title, "Fan");
    const std::array<const char *, 4> fan_names{"Auto", "Low", "Med", "High"};
    const std::array<zone_core::FanMode, 4> fan_values{
        zone_core::FanMode::kAuto, zone_core::FanMode::kLow,
        zone_core::FanMode::kMedium, zone_core::FanMode::kHigh};
    for (std::size_t index = 0; index < fan_names.size(); ++index) {
        g_detail.fans[index] = Button(fans, fan_names[index], 97, 48);
        UiAction fan{};
        fan.type = UiActionType::kSetFan;
        fan.value = static_cast<int32_t>(fan_values[index]);
        g_detail.fan_actions[index] = Bind(g_detail.fans[index], fan);
    }

    lv_obj_t *footer = lv_obj_create(g_detail.root);
    lv_obj_remove_style_all(footer);
    lv_obj_set_size(footer, LV_PCT(100), 48);
    lv_obj_set_flex_flow(footer, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(footer, LV_FLEX_ALIGN_SPACE_BETWEEN,
                          LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_t *previous = Button(footer, "<", 48, 48);
    UiAction open{};
    open.type = UiActionType::kOpenZone;
    g_detail.previous_action = Bind(previous, open);
    g_detail.status = lv_label_create(footer);
    lv_obj_set_width(g_detail.status, 320);
    lv_obj_set_style_text_align(g_detail.status, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_t *next = Button(footer, ">", 48, 48);
    g_detail.next_action = Bind(next, open);
}

void CreateSetup(lv_obj_t *screen)
{
    g_setup.root = lv_obj_create(screen);
    StyleRoot(g_setup.root);
    SetVisible(g_setup.root, false);

    lv_obj_t *header = lv_obj_create(g_setup.root);
    lv_obj_remove_style_all(header);
    lv_obj_set_size(header, LV_PCT(100), 42);
    lv_obj_set_flex_flow(header, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(header, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER);
    lv_obj_t *back = Button(header, "<", 42, 42);
    UiAction home{};
    home.type = UiActionType::kNavigate;
    home.screen = UiScreen::kHome;
    Bind(back, home);
    lv_obj_t *title = lv_label_create(header);
    lv_obj_set_width(title, 92);
    lv_label_set_text(title, "Setup");
    lv_obj_set_style_text_font(title, &lv_font_montserrat_16, 0);
    g_setup.profile = lv_label_create(header);
    lv_obj_set_flex_grow(g_setup.profile, 1);
    lv_obj_set_style_text_align(g_setup.profile, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_set_style_text_color(g_setup.profile, lv_color_hex(kMuted), 0);

    lv_obj_t *progress = lv_obj_create(g_setup.root);
    lv_obj_set_size(progress, LV_PCT(100), 76);
    StyleSurface(progress);
    lv_obj_set_style_pad_all(progress, 9, 0);
    lv_obj_set_flex_flow(progress, LV_FLEX_FLOW_ROW);
    lv_obj_t *copy = lv_obj_create(progress);
    lv_obj_remove_style_all(copy);
    lv_obj_set_size(copy, 270, 58);
    lv_obj_set_flex_flow(copy, LV_FLEX_FLOW_COLUMN);
    g_setup.progress = lv_label_create(copy);
    g_setup.progress_detail = lv_label_create(copy);
    lv_obj_set_style_text_color(g_setup.progress_detail, lv_color_hex(kMuted), 0);
    lv_obj_t *actions = lv_obj_create(progress);
    lv_obj_remove_style_all(actions);
    lv_obj_set_size(actions, 142, 58);
    lv_obj_set_flex_flow(actions, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_gap(actions, 6, 0);
    g_setup.defer = Button(actions, "Later", 64, 48);
    UiAction defer{};
    defer.type = UiActionType::kDeferSetup;
    Bind(g_setup.defer, defer);
    g_setup.advance = Button(actions, "Next", 72, 48, true);
    UiAction advance{};
    advance.type = UiActionType::kAdvanceSetup;
    Bind(g_setup.advance, advance);

    lv_obj_t *grid = lv_obj_create(g_setup.root);
    lv_obj_remove_style_all(grid);
    lv_obj_set_size(grid, LV_PCT(100), 300);
    lv_obj_set_flex_flow(grid, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_gap(grid, 6, 0);
    const std::array<const char *, 8> names{
        "Network", "HVAC & Zones", "Zigbee", "Matter / HomeKit",
        "Display", "Device", "Diagnostics", "Recovery"};
    const std::array<UiScreen, 8> screens{
        UiScreen::kWifi, UiScreen::kHvac, UiScreen::kZigbee,
        UiScreen::kMatterOrHap, UiScreen::kDisplay, UiScreen::kDevice,
        UiScreen::kDiagnostics, UiScreen::kRecovery};
    for (std::size_t row_index = 0; row_index < 4; ++row_index) {
        lv_obj_t *row = lv_obj_create(grid);
        lv_obj_remove_style_all(row);
        lv_obj_set_size(row, LV_PCT(100), 70);
        lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
        lv_obj_set_style_pad_gap(row, 8, 0);
        for (std::size_t column = 0; column < 2; ++column) {
            const std::size_t index = row_index * 2 + column;
            g_setup.cards[index] = lv_button_create(row);
            lv_obj_set_size(g_setup.cards[index], 220, 70);
            StyleSurface(g_setup.cards[index], 12);
            lv_obj_set_flex_flow(g_setup.cards[index], LV_FLEX_FLOW_COLUMN);
            lv_obj_set_style_pad_all(g_setup.cards[index], 9, 0);
            lv_obj_set_style_pad_gap(g_setup.cards[index], 4, 0);
            lv_obj_t *name = lv_label_create(g_setup.cards[index]);
            lv_label_set_text(name, names[index]);
            g_setup.statuses[index] = lv_label_create(g_setup.cards[index]);
            UiAction navigate{};
            navigate.type = UiActionType::kNavigate;
            navigate.screen = screens[index];
            Bind(g_setup.cards[index], navigate);
        }
    }
}

void CreateSection(lv_obj_t *screen)
{
    g_section.root = lv_obj_create(screen);
    StyleRoot(g_section.root);
    SetVisible(g_section.root, false);
    lv_obj_t *header = lv_obj_create(g_section.root);
    lv_obj_remove_style_all(header);
    lv_obj_set_size(header, LV_PCT(100), 48);
    lv_obj_set_flex_flow(header, LV_FLEX_FLOW_ROW);
    lv_obj_t *back = Button(header, "< Setup", 92, 48);
    UiAction setup{};
    setup.type = UiActionType::kNavigate;
    setup.screen = UiScreen::kSetup;
    Bind(back, setup);
    g_section.title = lv_label_create(header);
    lv_obj_set_width(g_section.title, 330);
    lv_obj_set_style_text_align(g_section.title, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_set_style_text_font(g_section.title, &lv_font_montserrat_16, 0);

    lv_obj_t *card = lv_obj_create(g_section.root);
    lv_obj_set_size(card, LV_PCT(100), 260);
    StyleSurface(card);
    lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_all(card, 18, 0);
    lv_obj_set_style_pad_gap(card, 18, 0);
    g_section.status = lv_label_create(card);
#if LV_FONT_MONTSERRAT_40
    lv_obj_set_style_text_font(g_section.status, &lv_font_montserrat_40, 0);
#endif
    g_section.detail = lv_label_create(card);
    lv_obj_set_width(g_section.detail, LV_PCT(100));
    lv_label_set_long_mode(g_section.detail, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_color(g_section.detail, lv_color_hex(kMuted), 0);
    g_section.profile = lv_label_create(g_section.root);
    lv_obj_set_width(g_section.profile, LV_PCT(100));
    lv_label_set_long_mode(g_section.profile, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_color(g_section.profile, lv_color_hex(kMuted), 0);
}

void BuildSnapshots(std::array<zone_core::ZoneSnapshot,
                               zone_core::kMaxEnabledZones> *snapshots,
                    std::size_t *count)
{
    *count = SimulatedZoneStore::Instance().Count();
    for (std::size_t index = 0; index < *count; ++index) {
        SimulatedZone source{};
        SimulatedZoneStore::Instance().Snapshot(index, &source);
        auto &snapshot = (*snapshots)[index];
        snapshot = {};
        snapshot.configuration.id = index + 1;
        snapshot.configuration.ccm_index = source.index;
        snapshot.configuration.enabled = true;
        snapshot.configuration.capabilities = zone_core::kCapabilityPower |
            zone_core::kCapabilityMode | zone_core::kCapabilityFan |
            zone_core::kCapabilityCoolingSetpoint |
            zone_core::kCapabilityHeatingSetpoint |
            zone_core::kCapabilityLocalTemperature;
        std::snprintf(snapshot.configuration.name.data(),
                      snapshot.configuration.name.size(), "%s",
                      source.name.data());
        snapshot.confirmed.initialized = true;
        snapshot.confirmed.online = true;
        snapshot.confirmed.values.power = source.mode != HvacMode::kOff;
        snapshot.confirmed.values.mode = ToCoreMode(source.mode);
        snapshot.confirmed.values.fan = ToCoreFan(source.fan_mode);
        snapshot.confirmed.values.cooling_setpoint_centi_c =
            source.cooling_setpoint_centi_c;
        snapshot.confirmed.values.heating_setpoint_centi_c =
            source.heating_setpoint_centi_c;
        snapshot.confirmed.local_temperature_centi_c =
            source.local_temperature_centi_c;
        snapshot.confirmed.version = 1;
        snapshot.confirmed.last_success_us = esp_timer_get_time();
        if (!g_pending[index].active) {
            continue;
        }
        const UiAction &action = g_pending[index].action;
        snapshot.requested.status = zone_core::CommandStatus::kPending;
        snapshot.requested.values = snapshot.confirmed.values;
        switch (action.type) {
            case UiActionType::kSetPower:
                snapshot.requested.fields = zone_core::kFieldPower;
                snapshot.requested.values.power = action.value != 0;
                break;
            case UiActionType::kSetMode:
                snapshot.requested.fields = zone_core::kFieldMode;
                snapshot.requested.values.mode =
                    static_cast<zone_core::HvacMode>(action.value);
                break;
            case UiActionType::kSetFan:
                snapshot.requested.fields = zone_core::kFieldFan;
                snapshot.requested.values.fan =
                    static_cast<zone_core::FanMode>(action.value);
                break;
            case UiActionType::kSetCoolingSetpoint:
                snapshot.requested.fields = zone_core::kFieldCoolingSetpoint;
                snapshot.requested.values.cooling_setpoint_centi_c =
                    static_cast<int16_t>(action.value);
                break;
            case UiActionType::kSetHeatingSetpoint:
                snapshot.requested.fields = zone_core::kFieldHeatingSetpoint;
                snapshot.requested.values.heating_setpoint_centi_c =
                    static_cast<int16_t>(action.value);
                break;
            default:
                break;
        }
    }
}

void RefreshConnectivity()
{
    switch (WifiManager::Instance().GetSnapshot().state) {
        case WifiConnectionState::kConnected:
            g_model.connectivity.wifi = UiSubsystemState::kReady;
            break;
        case WifiConnectionState::kConnecting:
            g_model.connectivity.wifi = UiSubsystemState::kConnecting;
            break;
        case WifiConnectionState::kFailed:
            g_model.connectivity.wifi = UiSubsystemState::kAttention;
            break;
        case WifiConnectionState::kIdle:
            g_model.connectivity.wifi = UiSubsystemState::kNotConfigured;
            break;
    }
    g_model.connectivity.ccm = UiSubsystemState::kNotConfigured;
    const ZigbeeProbeState zigbee = ZigbeeProbe_GetSnapshot().state;
    g_model.connectivity.zigbee =
        zigbee == ZigbeeProbeState::kJoined
            ? UiSubsystemState::kReady
            : zigbee == ZigbeeProbeState::kSteering ||
                      zigbee == ZigbeeProbeState::kRejoining
                  ? UiSubsystemState::kConnecting
                  : zigbee == ZigbeeProbeState::kFailed
                        ? UiSubsystemState::kAttention
                        : UiSubsystemState::kNotConfigured;
#if CONFIG_APP_PROFILE_ZIGBEE_MATTER
    const MatterProbeState matter = MatterProbe_GetSnapshot().state;
    g_model.connectivity.ecosystem =
        matter == MatterProbeState::kOperational
            ? UiSubsystemState::kReady
            : matter == MatterProbeState::kPairing
                  ? UiSubsystemState::kConnecting
                  : matter == MatterProbeState::kFailed
                        ? UiSubsystemState::kAttention
                        : UiSubsystemState::kNotConfigured;
#else
    g_model.connectivity.ecosystem = UiSubsystemState::kNotConfigured;
#endif
}

void RefreshModel()
{
    std::array<zone_core::ZoneSnapshot, zone_core::kMaxEnabledZones> snapshots{};
    std::size_t count = 0;
    BuildSnapshots(&snapshots, &count);
    ui_core::BuildZoneModels(snapshots.data(), count, &g_model);
    RefreshConnectivity();
    if (g_queue_full.exchange(false)) {
        g_model.fault = ui_core::UiFault::kActionQueueFull;
    }
}

std::size_t ZoneIndex(zone_core::ZoneId id)
{
    for (std::size_t index = 0; index < g_model.zone_count; ++index) {
        if (g_model.zones[index].id == id) {
            return index;
        }
    }
    return g_model.zone_count;
}

void QueueCommand(const UiAction &action)
{
    const std::size_t index = ZoneIndex(action.zone_id);
    if (index >= g_pending.size()) {
        return;
    }
    g_pending[index] = {true, action, esp_timer_get_time() + kReadbackDelayUs};
}

void ApplyPending(std::size_t index)
{
    PendingAction &pending = g_pending[index];
    if (!pending.active || pending.apply_at_us > esp_timer_get_time()) {
        return;
    }
    SimulatedZone zone{};
    if (!SimulatedZoneStore::Instance().Snapshot(index, &zone)) {
        pending.active = false;
        return;
    }
    switch (pending.action.type) {
        case UiActionType::kSetPower:
            SimulatedZoneStore::Instance().SetMode(
                zone.zigbee_endpoint,
                pending.action.value != 0 ? HvacMode::kCool : HvacMode::kOff);
            break;
        case UiActionType::kSetMode:
            SimulatedZoneStore::Instance().SetMode(
                zone.zigbee_endpoint,
                FromCoreMode(static_cast<zone_core::HvacMode>(
                    pending.action.value)));
            break;
        case UiActionType::kSetFan:
            SimulatedZoneStore::Instance().SetFanMode(
                zone.zigbee_endpoint,
                FromCoreFan(static_cast<zone_core::FanMode>(
                    pending.action.value)));
            break;
        case UiActionType::kSetCoolingSetpoint:
            SimulatedZoneStore::Instance().SetCoolingSetpoint(
                zone.zigbee_endpoint, static_cast<int16_t>(pending.action.value));
            break;
        case UiActionType::kSetHeatingSetpoint:
            SimulatedZoneStore::Instance().SetHeatingSetpoint(
                zone.zigbee_endpoint, static_cast<int16_t>(pending.action.value));
            break;
        default:
            break;
    }
    pending.active = false;
}

void HandleAction(const UiAction &action)
{
    switch (action.type) {
        case UiActionType::kNavigate:
            if (action.screen != UiScreen::kIdle &&
                action.screen >= UiScreen::kHome &&
                action.screen <= UiScreen::kRecovery) {
                g_model.screen = action.screen;
            }
            break;
        case UiActionType::kBeginSetup:
            g_model.screen = UiScreen::kSetup;
            break;
        case UiActionType::kAdvanceSetup:
            if (g_setup_progress_loaded && !g_setup_progress.complete) {
                g_setup_progress.step = ui_core::NextSetupStep(
                    g_model.profile, g_setup_progress.step);
                g_setup_progress.complete =
                    g_setup_progress.step == ui_core::SetupStep::kComplete;
                g_setup_progress.deferred = false;
                g_model.setup_step =
                    static_cast<uint8_t>(g_setup_progress.step);
                g_model.setup_complete = g_setup_progress.complete;
                SaveSetupProgress();
            }
            break;
        case UiActionType::kDeferSetup:
            if (g_setup_progress_loaded && !g_setup_progress.complete) {
                g_setup_progress.deferred = true;
                SaveSetupProgress();
                g_model.screen = UiScreen::kHome;
            }
            break;
        case UiActionType::kSelectDashboardPage:
            g_model.dashboard_page = static_cast<std::size_t>(action.value);
            break;
        case UiActionType::kOpenZone: {
            const std::size_t index = ZoneIndex(action.zone_id);
            if (index < g_model.zone_count) {
                g_model.selected_zone = index;
                g_model.screen = UiScreen::kZoneDetail;
            }
            break;
        }
        case UiActionType::kSetPower:
        case UiActionType::kSetMode:
        case UiActionType::kSetFan:
        case UiActionType::kSetCoolingSetpoint:
        case UiActionType::kSetHeatingSetpoint:
            QueueCommand(action);
            break;
        default:
            break;
    }
}

void RenderHome()
{
    std::size_t online = 0;
    std::size_t sending = 0;
    std::size_t offline = 0;
    for (std::size_t index = 0; index < g_model.zone_count; ++index) {
        const UiZoneState state = g_model.zones[index].state;
        online += state == UiZoneState::kConfirmed ||
                  state == UiZoneState::kSending;
        sending += state == UiZoneState::kSending;
        offline += state == UiZoneState::kOffline ||
                   state == UiZoneState::kMissing;
        lv_label_set_text_fmt(g_home.chips[index], "%u",
                              static_cast<unsigned>(index + 1));
        lv_obj_set_style_bg_color(g_home.chips[index],
                                  lv_color_hex(ZoneColor(state)), 0);
        lv_obj_set_style_bg_opa(g_home.chips[index], LV_OPA_30, 0);
        lv_obj_set_style_text_color(g_home.chips[index],
                                    lv_color_hex(ZoneColor(state)), 0);
        SetVisible(g_home.chips[index], true);
    }
    for (std::size_t index = g_model.zone_count; index < g_home.chips.size();
         ++index) {
        SetVisible(g_home.chips[index], false);
    }
    if (!g_model.setup_complete) {
        lv_label_set_text_fmt(g_home.summary,
                              "Setup pending · %u of %u zones online\n"
                              "Hold Setup for 2 seconds to continue",
                              static_cast<unsigned>(online),
                              static_cast<unsigned>(g_model.zone_count));
    } else {
        lv_label_set_text_fmt(g_home.summary,
                              "%u of %u zones online · %u sending · %u offline",
                              static_cast<unsigned>(online),
                              static_cast<unsigned>(g_model.zone_count),
                              static_cast<unsigned>(sending),
                              static_cast<unsigned>(offline));
    }
    const std::array<UiSubsystemState, 4> states{
        g_model.connectivity.wifi, g_model.connectivity.ccm,
        g_model.connectivity.zigbee, g_model.connectivity.ecosystem};
    for (std::size_t index = 0; index < states.size(); ++index) {
        lv_label_set_text(g_home.subsystem_status[index],
                          SubsystemLabel(states[index]));
        lv_obj_set_style_text_color(g_home.subsystem_status[index],
                                    lv_color_hex(StatusColor(states[index])), 0);
    }
}

void RenderZones()
{
    const std::size_t pages = ui_core::DashboardPageCount(g_model.zone_count);
    if (g_model.dashboard_page >= pages) {
        g_model.dashboard_page = pages - 1;
    }
    std::size_t online = 0;
    for (std::size_t index = 0; index < g_model.zone_count; ++index) {
        online += g_model.zones[index].state == UiZoneState::kConfirmed ||
                  g_model.zones[index].state == UiZoneState::kSending;
    }
    lv_label_set_text_fmt(g_zones.page, "Page %u / %u",
                          static_cast<unsigned>(g_model.dashboard_page + 1),
                          static_cast<unsigned>(pages));
    lv_label_set_text_fmt(g_zones.counts, "%u online · %u enabled",
                          static_cast<unsigned>(online),
                          static_cast<unsigned>(g_model.zone_count));
    if (g_model.dashboard_page == 0) {
        lv_obj_add_state(g_zones.previous, LV_STATE_DISABLED);
    } else {
        lv_obj_remove_state(g_zones.previous, LV_STATE_DISABLED);
    }
    if (g_model.dashboard_page + 1 >= pages) {
        lv_obj_add_state(g_zones.next, LV_STATE_DISABLED);
    } else {
        lv_obj_remove_state(g_zones.next, LV_STATE_DISABLED);
    }
    g_zones.previous_action->action.value = static_cast<int32_t>(
        g_model.dashboard_page == 0 ? 0 : g_model.dashboard_page - 1);
    g_zones.next_action->action.value = static_cast<int32_t>(
        g_model.dashboard_page + 1 < pages ? g_model.dashboard_page + 1
                                           : g_model.dashboard_page);

    const std::size_t first = g_model.dashboard_page * 4;
    for (std::size_t card = 0; card < 4; ++card) {
        const std::size_t index = first + card;
        if (index >= g_model.zone_count) {
            SetVisible(g_zones.cards[card], false);
            continue;
        }
        SetVisible(g_zones.cards[card], true);
        const UiZoneModel &zone = g_model.zones[index];
        lv_label_set_text(g_zones.names[card], zone.name.data());
        lv_label_set_text(g_zones.statuses[card],
                          ui_core::ZoneStateLabel(zone.state));
        lv_obj_set_style_text_color(g_zones.statuses[card],
                                    lv_color_hex(ZoneColor(zone.state)), 0);
        lv_label_set_text_fmt(g_zones.temperatures[card], "%d.%d C",
                              zone.local_temperature_centi_c / 100,
                              (zone.local_temperature_centi_c < 0
                                   ? -zone.local_temperature_centi_c
                                   : zone.local_temperature_centi_c) %
                                  100 / 10);
        if (zone.state == UiZoneState::kSending &&
            zone.requested_fields != 0) {
            lv_label_set_text_fmt(g_zones.details[card],
                                  "Set %d -> %d C · %s",
                                  zone.confirmed_setpoint_centi_c / 100,
                                  zone.requested_setpoint_centi_c / 100,
                                  ModeLabel(zone.confirmed_mode));
        } else if (!zone.confirmed_power) {
            lv_label_set_text(g_zones.details[card], "Standby · Off");
        } else {
            lv_label_set_text_fmt(g_zones.details[card], "Set %d C · %s",
                                  zone.confirmed_setpoint_centi_c / 100,
                                  ModeLabel(zone.confirmed_mode));
        }
        lv_obj_set_style_border_color(g_zones.cards[card],
                                      lv_color_hex(ZoneColor(zone.state)), 0);
        lv_obj_set_style_border_width(
            g_zones.cards[card],
            zone.state == UiZoneState::kConfirmed ? 1 : 2, 0);
        g_zones.card_actions[card]->action.zone_id = zone.id;
    }
    lv_label_set_text_fmt(
        g_zones.connectivity, "Wi-Fi %s · CCM %s · Zigbee %s · Eco %s",
        SubsystemLabel(g_model.connectivity.wifi),
        SubsystemLabel(g_model.connectivity.ccm),
        SubsystemLabel(g_model.connectivity.zigbee),
        SubsystemLabel(g_model.connectivity.ecosystem));
}

void RenderDetail()
{
    if (g_model.zone_count == 0 ||
        g_model.selected_zone >= g_model.zone_count) {
        g_model.screen = UiScreen::kZones;
        return;
    }
    const UiZoneModel &zone = g_model.zones[g_model.selected_zone];
    const bool controls_enabled =
        zone.state == UiZoneState::kConfirmed ||
        zone.state == UiZoneState::kSending ||
        zone.state == UiZoneState::kRejected;
    lv_label_set_text(g_detail.name, zone.name.data());
    lv_label_set_text_fmt(g_detail.position, "Zone %u/%u",
                          static_cast<unsigned>(g_model.selected_zone + 1),
                          static_cast<unsigned>(g_model.zone_count));
    lv_obj_t *power_label = lv_obj_get_child(g_detail.power, 0);
    if (power_label != nullptr) {
        lv_label_set_text(power_label, zone.confirmed_power ? "On" : "Off");
    }
    lv_label_set_text_fmt(g_detail.room, "%d.%d C",
                          zone.local_temperature_centi_c / 100,
                          (zone.local_temperature_centi_c < 0
                               ? -zone.local_temperature_centi_c
                               : zone.local_temperature_centi_c) %
                              100 / 10);
    lv_label_set_text_fmt(g_detail.activity, "%s · target %d C",
                          zone.confirmed_power ? ModeLabel(zone.confirmed_mode)
                                               : "Unit off",
                          zone.confirmed_setpoint_centi_c / 100);
    const bool sending = zone.state == UiZoneState::kSending;
    const int16_t shown = sending && zone.requested_fields != 0
                              ? zone.requested_setpoint_centi_c
                              : zone.confirmed_setpoint_centi_c;
    lv_label_set_text_fmt(g_detail.target, "%d C", shown / 100);
    if (sending) {
        lv_label_set_text_fmt(g_detail.target_note,
                              "Sending... · confirmed %d C",
                              zone.confirmed_setpoint_centi_c / 100);
        lv_obj_set_style_text_color(g_detail.target_note,
                                    lv_color_hex(kSending), 0);
    } else {
        lv_label_set_text(g_detail.target_note, "Confirmed by simulated CCM");
        lv_obj_set_style_text_color(g_detail.target_note, lv_color_hex(kMuted),
                                    0);
    }
    lv_label_set_text_fmt(g_detail.status, "%s · %s fan · zone %u of %u",
                          ui_core::ZoneStateLabel(zone.state),
                          FanLabel(zone.confirmed_fan),
                          static_cast<unsigned>(g_model.selected_zone + 1),
                          static_cast<unsigned>(g_model.zone_count));
    lv_obj_set_style_text_color(g_detail.status,
                                lv_color_hex(ZoneColor(zone.state)), 0);

    g_detail.power_action->action.zone_id = zone.id;
    g_detail.power_action->action.value = zone.confirmed_power ? 0 : 1;
    SetEnabled(g_detail.power_action->object, controls_enabled);
    const UiActionType setpoint_type =
        zone.confirmed_mode == zone_core::HvacMode::kHeat
            ? UiActionType::kSetHeatingSetpoint
            : UiActionType::kSetCoolingSetpoint;
    g_detail.minus_action->action.type = setpoint_type;
    g_detail.minus_action->action.zone_id = zone.id;
    g_detail.minus_action->action.value = shown <= 1600 ? 1600 : shown - 100;
    g_detail.plus_action->action.type = setpoint_type;
    g_detail.plus_action->action.zone_id = zone.id;
    g_detail.plus_action->action.value = shown >= 3000 ? 3000 : shown + 100;
    SetEnabled(g_detail.minus_action->object, controls_enabled);
    SetEnabled(g_detail.plus_action->object, controls_enabled);

    const std::array<zone_core::HvacMode, 6> modes{
        zone_core::HvacMode::kOff, zone_core::HvacMode::kAuto,
        zone_core::HvacMode::kCool, zone_core::HvacMode::kHeat,
        zone_core::HvacMode::kFanOnly, zone_core::HvacMode::kDry};
    for (std::size_t index = 0; index < modes.size(); ++index) {
        const bool selected = modes[index] == zone.confirmed_mode;
        lv_obj_set_style_bg_color(g_detail.modes[index],
                                  lv_color_hex(selected ? kPrimary : kSurface),
                                  0);
        lv_obj_set_style_text_color(
            g_detail.modes[index],
            lv_color_hex(selected ? kPrimaryText : kText), 0);
        g_detail.mode_actions[index]->action.zone_id = zone.id;
        SetEnabled(g_detail.mode_actions[index]->object, controls_enabled);
    }
    const std::array<zone_core::FanMode, 4> fans{
        zone_core::FanMode::kAuto, zone_core::FanMode::kLow,
        zone_core::FanMode::kMedium, zone_core::FanMode::kHigh};
    for (std::size_t index = 0; index < fans.size(); ++index) {
        const bool selected = fans[index] == zone.confirmed_fan;
        lv_obj_set_style_bg_color(g_detail.fans[index],
                                  lv_color_hex(selected ? kPrimary : kSurface),
                                  0);
        lv_obj_set_style_text_color(
            g_detail.fans[index],
            lv_color_hex(selected ? kPrimaryText : kText), 0);
        g_detail.fan_actions[index]->action.zone_id = zone.id;
        SetEnabled(g_detail.fan_actions[index]->object, controls_enabled);
    }
    g_detail.previous_action->action.zone_id =
        g_model.zones[(g_model.selected_zone + g_model.zone_count - 1) %
                      g_model.zone_count]
            .id;
    g_detail.next_action->action.zone_id =
        g_model.zones[(g_model.selected_zone + 1) % g_model.zone_count].id;
}

void RenderSetup()
{
    lv_label_set_text(g_setup.profile, ProfileLabel());
    if (!g_setup_progress_loaded) {
        lv_label_set_text(g_setup.progress, "Loading setup progress...");
        lv_label_set_text(g_setup.progress_detail, "Waiting for secure storage");
        SetEnabled(g_setup.advance, false);
        SetEnabled(g_setup.defer, false);
    } else {
        lv_label_set_text(g_setup.progress,
                          ui_core::SetupStepLabel(g_model.profile,
                                                  g_setup_progress.step));
        lv_label_set_text(
            g_setup.progress_detail,
            g_setup_progress.complete
                ? "Complete · open any card to review"
                : (g_setup_progress.deferred
                       ? "Deferred safely · progress resumes here"
                       : "Progress saves after every step"));
        SetEnabled(g_setup.advance, !g_setup_progress.complete);
        SetEnabled(g_setup.defer, !g_setup_progress.complete);
        lv_obj_t *advance_label = lv_obj_get_child(g_setup.advance, 0);
        if (advance_label != nullptr) {
            lv_label_set_text(advance_label,
                              g_setup_progress.step == ui_core::SetupStep::kSummary
                                  ? "Finish" : "Next");
        }
    }
    const std::array<UiSubsystemState, 8> states{
        g_model.connectivity.wifi, g_model.connectivity.ccm,
        g_model.connectivity.zigbee, g_model.connectivity.ecosystem,
        UiSubsystemState::kReady, UiSubsystemState::kReady,
        UiSubsystemState::kReady, UiSubsystemState::kReady};
    const std::array<const char *, 8> events{
        "station state", "controller state", "network state", "pairing state",
        "defaults active", "build fixed", "health available", "scoped actions"};
    for (std::size_t index = 0; index < states.size(); ++index) {
        lv_label_set_text_fmt(g_setup.statuses[index], "%s · %s",
                              SubsystemLabel(states[index]), events[index]);
        lv_obj_set_style_text_color(g_setup.statuses[index],
                                    lv_color_hex(StatusColor(states[index])), 0);
    }
}

void RenderSection()
{
    const char *title = "Setup";
    const char *detail = "This setup page is ready for its dedicated workflow.";
    UiSubsystemState state = UiSubsystemState::kReady;
    switch (g_model.screen) {
        case UiScreen::kWifi:
            title = "Network";
            state = g_model.connectivity.wifi;
            detail = "One Wi-Fi station is shared by Matter and CCM. "
                     "Credentials and SSID are never shown on this status page.";
            break;
        case UiScreen::kHvac:
            title = "HVAC & Zones";
            state = g_model.connectivity.ccm;
            detail = "CCM-15 local backend · automatic controller and zone "
                     "discovery. Backend selection is fixed for this build.";
            break;
        case UiScreen::kZigbee:
            title = "Zigbee";
            state = g_model.connectivity.zigbee;
            detail = "Zemismart/Tuya network admission and endpoint status. "
                     "Pairing secrets are not retained by the UI.";
            break;
        case UiScreen::kMatterOrHap:
            title = g_model.profile == ui_core::UiProfile::kZigbeeHap
                        ? "Apple HomeKit"
                        : (g_model.profile == ui_core::UiProfile::kZigbeeMatter
                               ? "Native Matter" : "Protocol probe");
            state = g_model.connectivity.ecosystem;
            if (g_model.profile == ui_core::UiProfile::kZigbeeHap) {
                detail = "Native HAP over the existing Wi-Fi station.";
            } else if (g_model.profile == ui_core::UiProfile::kZigbeeMatter) {
                detail = "Native Matter over the existing Wi-Fi station. "
                         "Commissioning codes appear only while pairing.";
            } else {
                detail = "Development probe status; no native ecosystem "
                         "commissioning is exposed by this profile.";
            }
            break;
        case UiScreen::kDisplay:
            title = "Display";
            detail = "Brightness, idle timing, wallpaper and pixel-shift settings.";
            break;
        case UiScreen::kDevice:
            title = "Device";
            detail = "Build profile and CCM backend are read-only. Reflash to change.";
            break;
        case UiScreen::kDiagnostics:
            title = "Diagnostics";
            detail = "Sanitized health, connectivity and controller diagnostics.";
            break;
        case UiScreen::kRecovery:
            title = "Recovery";
            detail = "Scoped reset actions preserve unrelated protocol and zone state.";
            break;
        default:
            break;
    }
    lv_label_set_text(g_section.title, title);
    lv_label_set_text(g_section.status, SubsystemLabel(state));
    lv_obj_set_style_text_color(g_section.status,
                                lv_color_hex(StatusColor(state)), 0);
    lv_label_set_text(g_section.detail, detail);
    lv_label_set_text_fmt(g_section.profile, "%s\nBuild fixed · reflash to change",
                          ProfileLabel());
}

void Render()
{
    RenderHome();
    RenderZones();
    RenderDetail();
    RenderSetup();
    RenderSection();
    SetVisible(g_home.root, g_model.screen == UiScreen::kHome);
    SetVisible(g_zones.root, g_model.screen == UiScreen::kZones);
    SetVisible(g_detail.root, g_model.screen == UiScreen::kZoneDetail);
    SetVisible(g_setup.root, g_model.screen == UiScreen::kSetup);
    const bool section_visible = g_model.screen >= UiScreen::kWifi &&
                                 g_model.screen <= UiScreen::kRecovery;
    SetVisible(g_section.root, section_visible);
}

void ControllerTask(void *)
{
    while (true) {
        if (g_protocol_ready.load()) TryLoadSetupProgress();
        UiAction action{};
        while (g_actions.Pop(&action) == UiActionStatus::kOk) {
            HandleAction(action);
        }
        for (std::size_t index = 0; index < g_pending.size(); ++index) {
            ApplyPending(index);
        }
        RefreshModel();
        if (Lvgl_lock(pdMS_TO_TICKS(100)) == ESP_OK) {
            Render();
            Lvgl_unlock();
        }
        vTaskDelay(pdMS_TO_TICKS(kControllerPeriodMs));
    }
}

}  // namespace

esp_err_t ProductionUi_Init(const char *)
{
    g_model.profile = ProfileValue();
    g_model.screen = UiScreen::kHome;
    g_setup_progress = ui_core::NewSetupProgress(g_model.profile);
    g_setup_progress_loaded = false;
    g_protocol_ready.store(false);
    RefreshModel();
    lv_obj_t *screen = lv_screen_active();
    lv_obj_clean(screen);
    lv_obj_set_style_bg_color(screen, lv_color_hex(kBg), 0);
    lv_obj_set_style_bg_opa(screen, LV_OPA_COVER, 0);
    g_binding_count = 0;
    CreateHome(screen);
    CreateZones(screen);
    CreateDetail(screen);
    CreateSetup(screen);
    CreateSection(screen);
    Render();

    bool expected = false;
    if (g_controller_started.compare_exchange_strong(expected, true) &&
        xTaskCreate(ControllerTask, "ui_controller", 6144, nullptr, 4,
                    nullptr) != pdPASS) {
        g_controller_started.store(false);
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}

void ProductionUi_ProtocolReady()
{
    g_protocol_ready.store(true);
}

void ProductionUi_UpdateTelemetry(const SystemTelemetrySnapshot &snapshot)
{
    if (g_home.telemetry == nullptr) {
        return;
    }
    lv_label_set_text_fmt(
        g_home.telemetry,
        "Heap %u KiB · min %u KiB · stack %lu B · watchdog %s",
        static_cast<unsigned>(snapshot.free_heap_bytes / 1024),
        static_cast<unsigned>(snapshot.minimum_free_heap_bytes / 1024),
        static_cast<unsigned long>(snapshot.telemetry_stack_high_water_bytes),
        snapshot.task_watchdog_healthy ? "OK" : "unavailable");
}
