#include "production_ui.h"

#include <array>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <mutex>

#include "esp_timer.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lvgl.h"
#include "lvgl_bsp.h"
#include "display_bsp.h"
#include "sdkconfig.h"
#include "nvs.h"

#include "build_profile.h"
#include "hvac_backend/backend.h"
#include "simulated_zones.h"
#include "ui_core/ui_action_queue.h"
#include "ui_core/display_idle.h"
#include "ui_core/ui_model.h"
#include "ui_core/setup_flow.h"
#include "wifi_manager.h"
#include "wallpaper_asset.h"
#include "zigbee_probe.h"
#if CONFIG_APP_HVAC_BACKEND_ELECTRA_CLOUD
#include "electra_cloud/electra_cloud.h"
#endif
#if CONFIG_APP_PROFILE_ZIGBEE_MATTER
#include "matter_probe.h"
#endif

extern DisplayPort *user_display;

namespace {

using ui_core::UiAction;
using ui_core::UiActionStatus;
using ui_core::UiActionType;
using ui_core::UiModel;
using ui_core::UiScreen;
using ui_core::UiSubsystemState;
using ui_core::UiZoneModel;
using ui_core::UiZoneState;
using ui_core::DisplayPowerState;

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
constexpr int64_t kScopedResetHoldUs = 3LL * 1000 * 1000;
constexpr int64_t kFactoryResetHoldUs = 5LL * 1000 * 1000;
constexpr int64_t kIdleOpenHoldUs = 600LL * 1000;
constexpr int64_t kWakeReleaseGuardUs = 200LL * 1000;
constexpr int64_t kWakeInputQuarantineUs = 400LL * 1000;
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
    lv_obj_t *wallpaper = nullptr;
    lv_obj_t *summary = nullptr;
    std::array<lv_obj_t *, zone_core::kMaxEnabledZones> chips{};
    std::array<lv_obj_t *, 4> subsystem_status{};
    lv_obj_t *telemetry = nullptr;
};

struct ZonesWidgets {
    lv_obj_t *root = nullptr;
    lv_obj_t *wallpaper = nullptr;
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
    lv_obj_t *wallpaper = nullptr;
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
    lv_obj_t *actions = nullptr;
    std::array<lv_obj_t *, 4> buttons{};
    std::array<ActionBinding *, 4> button_actions{};
    lv_obj_t *recovery = nullptr;
    std::array<lv_obj_t *, 4> reset_buttons{};
};

enum class WifiPage : uint8_t {
    kStatus,
    kChoose,
    kPassword,
    kProgress,
};

struct WifiWidgets {
    lv_obj_t *root = nullptr;
    lv_obj_t *status = nullptr;
    lv_obj_t *detail = nullptr;
    lv_obj_t *list = nullptr;
    lv_obj_t *password = nullptr;
    lv_obj_t *connect = nullptr;
    std::array<ActionBinding *, 20> network_actions{};
};

#if CONFIG_APP_HVAC_BACKEND_ELECTRA_CLOUD
struct ElectraWidgets {
    lv_obj_t *root = nullptr;
    lv_obj_t *status = nullptr;
    lv_obj_t *detail = nullptr;
    lv_obj_t *input = nullptr;
    lv_obj_t *list = nullptr;
};
#endif

struct IdleWidgets {
    lv_obj_t *root = nullptr;
    lv_obj_t *wallpaper = nullptr;
    lv_obj_t *time = nullptr;
    lv_obj_t *zone = nullptr;
    lv_obj_t *temperature = nullptr;
    lv_obj_t *hint = nullptr;
};

enum class ActiveView : uint8_t {
    kNone = 0,
    kHome,
    kZones,
    kDetail,
    kIdle,
    kSetup,
    kWifi,
#if CONFIG_APP_HVAC_BACKEND_ELECTRA_CLOUD
    kElectra,
#endif
    kSection,
};

struct DiscoveryUiState {
    bool scanning = false;
    bool manual_entry = false;
    bool confirmed = false;
    uint8_t pass = 0;
    int64_t started_at_us = 0;
};

ui_core::UiActionQueue g_actions;
UiModel g_model{};
// Keep the bridge snapshot off the ESP-IDF main-task stack.  The Electra
// account snapshot is already roughly 2 KiB; combining it with six complete
// ZoneSnapshot values in RefreshModel() overflowed the default 3584-byte main
// stack during first boot.
std::array<zone_core::ZoneSnapshot, zone_core::kMaxEnabledZones>
    g_zone_snapshots{};
std::array<PendingAction, zone_core::kMaxEnabledZones> g_pending{};
std::array<ActionBinding, 96> g_bindings{};
std::size_t g_binding_count = 0;
HomeWidgets g_home{};
ZonesWidgets g_zones{};
DetailWidgets g_detail{};
SetupWidgets g_setup{};
SectionWidgets g_section{};
WifiWidgets g_wifi{};
#if CONFIG_APP_HVAC_BACKEND_ELECTRA_CLOUD
ElectraWidgets g_electra{};
std::array<char, electra_cloud::kPhoneCapacity> g_electra_phone{};
std::array<char, electra_cloud::kOtpCapacity> g_electra_otp{};
uint32_t g_rendered_electra_generation = 0;
electra_cloud::ProvisioningState g_rendered_electra_state =
    electra_cloud::ProvisioningState::kStarting;
#endif
IdleWidgets g_idle{};
lv_obj_t *g_wifi_badge = nullptr;
WifiPage g_wifi_page = WifiPage::kStatus;
WifiPage g_rendered_wifi_page = WifiPage::kStatus;
uint32_t g_rendered_wifi_generation = 0;
WifiNetwork g_selected_wifi{};
std::array<char, 65> g_wifi_password{};
ActiveView g_active_view = ActiveView::kNone;
DiscoveryUiState g_discovery{};
ui_core::SetupProgress g_setup_progress{};
bool g_setup_progress_loaded = false;
std::atomic<bool> g_controller_started{false};
std::atomic<bool> g_protocol_ready{false};
std::atomic<bool> g_queue_full{false};
std::atomic<int64_t> g_last_interaction_us{0};
std::atomic<bool> g_panel_off{false};
std::atomic<bool> g_idle_touch_active{false};
std::atomic<int64_t> g_wake_restore_at_us{0};
std::atomic<int64_t> g_wake_input_enable_at_us{0};
lv_indev_t *g_wake_touch_indev = nullptr;
std::mutex g_panel_power_mutex;
int64_t g_next_panel_off_attempt_us = 0;
int64_t g_idle_pressed_at_us = 0;
bool g_idle_open_emitted = false;
bool g_idle_woke_from_off = false;
uint8_t g_active_brightness = 80;
std::size_t g_favorite_zone = 0;
std::atomic<zone_core::ZoneId> g_favorite_zone_id{
    zone_core::kInvalidZoneId};
SystemTelemetrySnapshot g_telemetry{};
std::mutex g_telemetry_mutex;

bool WakePanelHardware(bool *woke_from_off = nullptr)
{
    std::lock_guard<std::mutex> lock(g_panel_power_mutex);
    const bool was_off = g_panel_off.load();
    if (woke_from_off != nullptr) {
        *woke_from_off = was_off;
    }
    if (user_display == nullptr) {
        g_panel_off.store(false);
        return true;
    }

    user_display->Set_Backlight(g_active_brightness);
    if (!was_off) {
        return true;
    }

    const esp_err_t result = user_display->SetDisplayEnabled(true);
    if (result != ESP_OK) {
        ESP_LOGE(kTag, "DISPLAY_WAKE_FAILED: %s", esp_err_to_name(result));
        return false;
    }
    g_panel_off.store(false);
    ESP_LOGI(kTag, "DISPLAY_ACTIVE touch_wake");
    return true;
}

const char *ProfileLabel()
{
    static char label[48];
    const char *protocol = "zigbee-probe";
    switch (GetBuildProfile()) {
        case BuildProfile::kZigbeeMatter: protocol = "zigbee-matter"; break;
        case BuildProfile::kZigbeeHap: protocol = "zigbee-hap"; break;
        case BuildProfile::kZigbeeProbe: break;
    }
    std::snprintf(label, sizeof(label), "%s · %s", protocol,
                  hvac_backend::SelectedBackendDescriptor().id);
    return label;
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
    lv_obj_set_style_bg_opa(object, LV_OPA_80, 0);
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

lv_obj_t *Wallpaper(lv_obj_t *parent, lv_opa_t opacity)
{
    const lv_image_dsc_t *asset = WallpaperAsset_Get();
    if (asset == nullptr) {
        ESP_LOGE(kTag, "UI_ASSET_WALLPAPER_INVALID");
        return nullptr;
    }
    lv_obj_t *image = lv_image_create(parent);
    lv_image_set_src(image, asset);
    lv_obj_set_floating(image, true);
    lv_obj_set_clickable(image, false);
    lv_obj_set_scrollable(image, false);
    lv_obj_set_pos(image, -16, -16);
    lv_obj_set_style_image_opa(image, opacity, 0);
    ESP_LOGI(kTag, "UI_ASSET_WALLPAPER_READY rgb565 480x480");
    return image;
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
            g_last_interaction_us.store(esp_timer_get_time());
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
                g_last_interaction_us.store(esp_timer_get_time());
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
    if (object != nullptr) lv_obj_set_hidden(object, !visible);
}

void SetEnabled(lv_obj_t *object, bool enabled)
{
    if (enabled) {
        lv_obj_remove_state(object, LV_STATE_DISABLED);
    } else {
        lv_obj_add_state(object, LV_STATE_DISABLED);
    }
}

const char *WifiSecurityLabel(wifi_auth_mode_t mode)
{
    switch (mode) {
        case WIFI_AUTH_OPEN: return "Open";
        case WIFI_AUTH_WEP: return "WEP";
        case WIFI_AUTH_WPA_PSK: return "WPA1";
        case WIFI_AUTH_WPA_WPA2_PSK: return "WPA/WPA2";
        case WIFI_AUTH_WPA2_PSK: return "WPA2";
        case WIFI_AUTH_WPA2_WPA3_PSK: return "WPA2/WPA3";
        case WIFI_AUTH_WPA3_PSK: return "WPA3";
        case WIFI_AUTH_OWE: return "OWE";
        default: return "Unknown";
    }
}

int WifiBars(int8_t rssi)
{
    if (rssi >= -55) return 4;
    if (rssi >= -67) return 3;
    if (rssi >= -75) return 2;
    if (rssi >= -85) return 1;
    return 0;
}

lv_obj_t *WifiNetworkButton(lv_obj_t *parent, const WifiNetwork &network)
{
    lv_obj_t *button = lv_button_create(parent);
    lv_obj_set_size(button, LV_PCT(100), 48);
    StyleSurface(button, 12);
    lv_obj_set_style_pad_all(button, 0, 0);

    lv_obj_t *ssid = lv_label_create(button);
    lv_obj_set_width(ssid, 210);
    lv_label_set_long_mode(ssid, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_font(ssid, &lv_font_montserrat_16, 0);
    lv_label_set_text(ssid, network.ssid.c_str());
    lv_obj_align(ssid, LV_ALIGN_LEFT_MID, 10, 0);

    lv_obj_t *security = lv_label_create(button);
    lv_obj_set_width(security, 176);
    lv_obj_set_style_text_font(security, &lv_font_montserrat_12, 0);
    lv_obj_set_style_text_align(security, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_set_style_text_color(
        security, lv_color_hex(network.supported ? kMuted : kOffline), 0);
    if (network.supported) {
        lv_label_set_text(security, WifiSecurityLabel(network.auth_mode));
    } else {
        lv_label_set_text_fmt(security, "%s - unsupported",
                              WifiSecurityLabel(network.auth_mode));
    }
    lv_obj_align(security, LV_ALIGN_TOP_RIGHT, -10, 4);

    lv_obj_t *signal = lv_label_create(button);
    lv_obj_set_width(signal, 176);
    lv_obj_set_style_text_font(signal, &lv_font_montserrat_12, 0);
    lv_obj_set_style_text_align(signal, LV_TEXT_ALIGN_RIGHT, 0);
    lv_label_set_text_fmt(signal, "%d/4   %d dBm",
                          WifiBars(network.rssi), network.rssi);
    lv_obj_align(signal, LV_ALIGN_BOTTOM_RIGHT, -10, -4);
    return button;
}

lv_obj_t *CreateWifiBadge(lv_obj_t *parent, int width = 112)
{
    g_wifi_badge = Button(parent, "Wi-Fi", width, 42);
    UiAction action{};
    action.type = UiActionType::kNavigate;
    action.screen = UiScreen::kWifi;
    Bind(g_wifi_badge, action);
    return g_wifi_badge;
}

void RenderWifiBadge()
{
    if (g_wifi_badge == nullptr) return;
    const WifiSnapshot wifi = WifiManager::Instance().GetSnapshot();
    const char *label = "Not configured";
    uint32_t color = kSending;
    char text[32] = {};
    if (!wifi.enabled || wifi.user_disabled) {
        label = "Wi-Fi Off";
        color = kMuted;
    } else if (wifi.scanning) {
        label = "Scanning";
    } else if (wifi.state == WifiConnectionState::kConnecting) {
        label = "Connecting";
    } else if (wifi.state == WifiConnectionState::kConnected) {
        std::snprintf(text, sizeof(text), "Wi-Fi %d/4", WifiBars(wifi.rssi));
        label = text;
        color = kReady;
    } else if (wifi.state == WifiConnectionState::kFailed || wifi.provisioned) {
        label = "Attention";
        color = kOffline;
    }
    lv_obj_t *child = lv_obj_get_child(g_wifi_badge, 0);
    if (child != nullptr) {
        lv_label_set_text(child, label);
        lv_obj_set_style_text_color(child, lv_color_hex(color), 0);
    }
}

void ClearWifiPassword()
{
    volatile char *bytes = g_wifi_password.data();
    for (std::size_t index = 0; index < g_wifi_password.size(); ++index) {
        bytes[index] = 0;
    }
}

void ClearWifiPasswordEntry()
{
    ClearWifiPassword();
    if (g_wifi.password == nullptr) return;
    const char *text = lv_textarea_get_text(g_wifi.password);
    const std::size_t length = text == nullptr ? 0 : std::strlen(text);
    volatile char *bytes = const_cast<char *>(text);
    for (std::size_t index = 0; index < length; ++index) {
        bytes[index] = 0;
    }
    lv_textarea_set_text(g_wifi.password, "");
}

void WifiPasswordCancelEvent(lv_event_t *event)
{
    const lv_event_code_t code = lv_event_get_code(event);
    if (code != LV_EVENT_PRESSED && code != LV_EVENT_CLICKED &&
        code != LV_EVENT_CANCEL) return;

    // Queue navigation before changing the textarea. Clearing an attached
    // keyboard's textarea can emit additional LVGL events, so relying on a
    // second callback on the same button made the visible Cancel unreliable.
    g_last_interaction_us.store(esp_timer_get_time());
    UiAction wifi_back{};
    wifi_back.type = UiActionType::kWifiBack;
    if (g_actions.Push(wifi_back) != UiActionStatus::kOk) {
        g_queue_full.store(true);
        ESP_LOGW(kTag, "WIFI_UI_CANCEL queue full");
    } else {
        ESP_LOGI(kTag, "WIFI_UI_CANCEL accepted");
    }
    ClearWifiPasswordEntry();
}

void CreateHome(lv_obj_t *screen)
{
    g_home.root = lv_obj_create(screen);
    StyleRoot(g_home.root);
    g_home.wallpaper = Wallpaper(g_home.root, LV_OPA_COVER);

    lv_obj_t *header = lv_obj_create(g_home.root);
    lv_obj_remove_style_all(header);
    lv_obj_set_size(header, LV_PCT(100), 42);
    lv_obj_set_flex_flow(header, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(header, LV_FLEX_ALIGN_SPACE_BETWEEN,
                          LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_t *title = lv_label_create(header);
    lv_label_set_text(title, "VRF Bridge");
    lv_obj_set_style_text_font(title, &lv_font_montserrat_16, 0);
    CreateWifiBadge(header);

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
    g_zones.wallpaper = Wallpaper(g_zones.root, LV_OPA_COVER);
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
    CreateWifiBadge(header, 100);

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
#if LV_FONT_MONTSERRAT_40
            lv_obj_set_style_text_font(g_zones.temperatures[index],
                                       &lv_font_montserrat_40, 0);
#endif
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
    g_detail.wallpaper = Wallpaper(g_detail.root, LV_OPA_COVER);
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
    lv_obj_set_width(g_detail.position, 60);
    lv_obj_set_style_text_color(g_detail.position, lv_color_hex(kMuted), 0);
    CreateWifiBadge(header, 100);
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
    CreateWifiBadge(header, 100);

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
    lv_obj_set_width(g_section.title, 216);
    lv_obj_set_style_text_align(g_section.title, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_set_style_text_font(g_section.title, &lv_font_montserrat_16, 0);
    CreateWifiBadge(header, 112);

    lv_obj_t *card = lv_obj_create(g_section.root);
    lv_obj_set_size(card, LV_PCT(100), 210);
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
    g_section.actions = lv_obj_create(g_section.root);
    lv_obj_remove_style_all(g_section.actions);
    lv_obj_set_size(g_section.actions, LV_PCT(100), 56);
    lv_obj_set_flex_flow(g_section.actions, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_gap(g_section.actions, 8, 0);
    for (std::size_t index = 0; index < g_section.buttons.size(); ++index) {
        g_section.buttons[index] = Button(g_section.actions, "Action", 105, 56);
        UiAction action{};
        action.type = UiActionType::kNavigate;
        action.screen = UiScreen::kSetup;
        g_section.button_actions[index] = Bind(g_section.buttons[index], action);
    }

    g_section.recovery = lv_obj_create(g_section.root);
    lv_obj_remove_style_all(g_section.recovery);
    lv_obj_set_size(g_section.recovery, LV_PCT(100), 56);
    lv_obj_set_flex_flow(g_section.recovery, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_gap(g_section.recovery, 8, 0);
    const std::array<const char *, 4> reset_names{
        "Wi-Fi 3s", "Matter 3s", "Zigbee 3s", "Factory 5s"};
    const std::array<ui_core::UiResetScope, 4> reset_scopes{
        ui_core::UiResetScope::kWifi, ui_core::UiResetScope::kMatter,
        ui_core::UiResetScope::kZigbee, ui_core::UiResetScope::kFactory};
    for (std::size_t index = 0; index < g_section.reset_buttons.size(); ++index) {
        g_section.reset_buttons[index] = Button(
            g_section.recovery, reset_names[index], 105, 56);
        UiAction reset{};
        reset.type = UiActionType::kConfirmScopedReset;
        reset.reset_scope = reset_scopes[index];
        BindHold(g_section.reset_buttons[index], reset,
                 index == 3 ? kFactoryResetHoldUs : kScopedResetHoldUs);
    }

    g_section.profile = lv_label_create(g_section.root);
    lv_obj_set_width(g_section.profile, LV_PCT(100));
    lv_label_set_long_mode(g_section.profile, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_color(g_section.profile, lv_color_hex(kMuted), 0);
}

void CreateWifi(lv_obj_t *screen)
{
    g_wifi.root = lv_obj_create(screen);
    StyleRoot(g_wifi.root);
    // The network list owns its own vertical scrolling. The page itself must
    // never scroll because that can convert bottom action taps into scroll
    // gestures and suppress LV_EVENT_CLICKED.
    lv_obj_set_scrollable(g_wifi.root, false);
    lv_obj_t *header = lv_obj_create(g_wifi.root);
    lv_obj_remove_style_all(header);
    lv_obj_set_size(header, LV_PCT(100), 48);
    lv_obj_set_flex_flow(header, LV_FLEX_FLOW_ROW);
    const bool password_page = g_wifi_page == WifiPage::kPassword;
    lv_obj_t *back = Button(header, password_page ? "< Networks" : "< Setup",
                            password_page ? 112 : 92, 48);
    if (password_page) {
        lv_obj_add_event_cb(back, WifiPasswordCancelEvent,
                            LV_EVENT_CLICKED, nullptr);
    } else {
        UiAction setup{};
        setup.type = UiActionType::kNavigate;
        setup.screen = UiScreen::kSetup;
        Bind(back, setup);
    }
    lv_obj_t *title = lv_label_create(header);
    lv_obj_set_width(title, password_page ? 210 : 230);
    lv_label_set_text(title, g_wifi_page == WifiPage::kChoose ? "Choose network" :
                             g_wifi_page == WifiPage::kPassword ? "Wi-Fi password" : "Wi-Fi");
    lv_obj_set_style_text_font(title, &lv_font_montserrat_16, 0);
    CreateWifiBadge(header, 112);
    const WifiSnapshot wifi = WifiManager::Instance().GetSnapshot();
    g_rendered_wifi_generation = wifi.scan_generation;

    if (g_wifi_page == WifiPage::kChoose) {
        lv_obj_t *toolbar = lv_obj_create(g_wifi.root);
        lv_obj_remove_style_all(toolbar); lv_obj_set_size(toolbar, LV_PCT(100), 48);
        lv_obj_set_flex_flow(toolbar, LV_FLEX_FLOW_ROW); lv_obj_set_style_pad_gap(toolbar, 8, 0);
        UiAction scan{}; scan.type = UiActionType::kBeginWifiScan;
        Bind(Button(toolbar, wifi.scanning ? "Scanning..." : "Rescan", 216, 48), scan);
        UiAction cancel{}; cancel.type = UiActionType::kCancelWifiScan;
        Bind(Button(toolbar, "Cancel", 216, 48), cancel);
        g_wifi.list = lv_obj_create(g_wifi.root);
        lv_obj_set_size(g_wifi.list, LV_PCT(100), 330); StyleSurface(g_wifi.list, 12);
        lv_obj_set_flex_flow(g_wifi.list, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_style_pad_all(g_wifi.list, 8, 0); lv_obj_set_style_pad_gap(g_wifi.list, 6, 0);
        lv_obj_set_scroll_dir(g_wifi.list, LV_DIR_VER);
        for (std::size_t i = 0; i < wifi.networks.size() && i < 20; ++i) {
            const auto &network = wifi.networks[i];
            lv_obj_t *button = WifiNetworkButton(g_wifi.list, network);
            UiAction select{}; select.type = UiActionType::kSelectWifiNetwork;
            select.value = static_cast<int32_t>(i);
            g_wifi.network_actions[i] = Bind(button, select);
            SetEnabled(button, network.supported);
        }
        if (wifi.networks.empty()) {
            lv_obj_t *empty = lv_label_create(g_wifi.list);
            lv_label_set_text(empty, wifi.scanning ? "Scanning 2.4 GHz channels..." : wifi.message.c_str());
        }
        return;
    }

    if (g_wifi_page == WifiPage::kPassword) {
        const bool open_network = g_selected_wifi.auth_mode == WIFI_AUTH_OPEN;
        const bool passwordless = open_network ||
                                  g_selected_wifi.auth_mode == WIFI_AUTH_OWE;
        lv_obj_t *info = lv_label_create(g_wifi.root);
        lv_label_set_text_fmt(info, "%s | %s | %d dBm", g_selected_wifi.ssid.c_str(),
                              WifiSecurityLabel(g_selected_wifi.auth_mode), g_selected_wifi.rssi);
        if (open_network) {
            lv_obj_t *warning = lv_label_create(g_wifi.root);
            lv_obj_set_width(warning, LV_PCT(100));
            lv_label_set_long_mode(warning, LV_LABEL_LONG_WRAP);
            lv_label_set_text(warning,
                "Warning: this network is unencrypted. Anyone nearby may observe local network traffic. Confirm only if you trust it.");
            lv_obj_set_style_text_color(warning, lv_color_hex(kOffline), 0);
        } else if (!passwordless) {
            lv_obj_t *password_row = lv_obj_create(g_wifi.root);
            lv_obj_remove_style_all(password_row);
            lv_obj_set_size(password_row, LV_PCT(100), 54);
            lv_obj_set_flex_flow(password_row, LV_FLEX_FLOW_ROW);
            lv_obj_set_style_pad_gap(password_row, 8, 0);
            g_wifi.password = lv_textarea_create(password_row);
            lv_obj_set_size(g_wifi.password, 360, 54);
            lv_textarea_set_one_line(g_wifi.password, true);
            lv_textarea_set_password_mode(g_wifi.password, true);
            lv_textarea_set_max_length(g_wifi.password, 63);
            lv_textarea_set_placeholder_text(g_wifi.password, "Password (8-63 characters)");
            lv_obj_t *reveal = Button(password_row, "Hold", 80, 54);
            lv_obj_add_event_cb(reveal, [](lv_event_t *event) {
                if (g_wifi.password == nullptr) return;
                const lv_event_code_t code = lv_event_get_code(event);
                if (code == LV_EVENT_PRESSED) {
                    lv_textarea_set_password_mode(g_wifi.password, false);
                } else if (code == LV_EVENT_RELEASED ||
                           code == LV_EVENT_PRESS_LOST) {
                    lv_textarea_set_password_mode(g_wifi.password, true);
                }
            }, LV_EVENT_ALL, nullptr);
            lv_obj_t *keyboard = lv_keyboard_create(g_wifi.root);
            lv_obj_set_size(keyboard, LV_PCT(100), 210);
            lv_keyboard_set_textarea(keyboard, g_wifi.password);
            lv_obj_add_event_cb(keyboard, WifiPasswordCancelEvent,
                                LV_EVENT_CANCEL, nullptr);
        }
        lv_obj_t *actions = lv_obj_create(g_wifi.root);
        lv_obj_remove_style_all(actions);
        lv_obj_set_size(actions, LV_PCT(100), 48);
        lv_obj_set_flex_flow(actions, LV_FLEX_FLOW_ROW);
        lv_obj_set_style_pad_gap(actions, 8, 0);
        lv_obj_set_floating(actions, true);
        lv_obj_align(actions, LV_ALIGN_BOTTOM_MID, 0, 0);
        lv_obj_move_foreground(actions);
        lv_obj_t *cancel = Button(actions, "Cancel", 220, 48);
        lv_obj_add_event_cb(cancel, WifiPasswordCancelEvent,
                            LV_EVENT_PRESSED, nullptr);
        g_wifi.connect = Button(actions,
            open_network ? "Confirm open" : "Connect", 220, 48, true);
        lv_obj_add_event_cb(g_wifi.connect, [](lv_event_t *event) {
            if (lv_event_get_code(event) != LV_EVENT_CLICKED) return;
            ClearWifiPassword();
            if (g_wifi.password != nullptr) {
                const char *text = lv_textarea_get_text(g_wifi.password);
                const std::size_t length = strnlen(
                    text, g_wifi_password.size() - 1);
                std::memcpy(g_wifi_password.data(), text, length);
                volatile char *textarea_secret = const_cast<char *>(text);
                for (std::size_t index = 0; index < length; ++index) {
                    textarea_secret[index] = 0;
                }
                lv_textarea_set_text(g_wifi.password, "");
            }
            UiAction connect{};
            connect.type = UiActionType::kSubmitWifiPassword;
            if (g_actions.Push(connect) != UiActionStatus::kOk) {
                ClearWifiPassword();
                g_queue_full.store(true);
            }
        }, LV_EVENT_CLICKED, nullptr);
        return;
    }

    lv_obj_t *card = lv_obj_create(g_wifi.root);
    lv_obj_set_size(card, LV_PCT(100), 238); StyleSurface(card);
    lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN); lv_obj_set_style_pad_all(card, 14, 0);
    lv_obj_set_style_pad_gap(card, 8, 0);
    g_wifi.status = lv_label_create(card);
    lv_obj_set_style_text_font(g_wifi.status, &lv_font_montserrat_16, 0);
    g_wifi.detail = lv_label_create(card); lv_obj_set_width(g_wifi.detail, LV_PCT(100));
    lv_label_set_long_mode(g_wifi.detail, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_color(g_wifi.detail, lv_color_hex(kMuted), 0);
    lv_obj_t *actions = lv_obj_create(g_wifi.root);
    lv_obj_remove_style_all(actions); lv_obj_set_size(actions, LV_PCT(100), 56);
    lv_obj_set_flex_flow(actions, LV_FLEX_FLOW_ROW); lv_obj_set_style_pad_gap(actions, 8, 0);
    UiAction toggle{}; toggle.type = UiActionType::kSetWifiEnabled; toggle.value = wifi.enabled ? 0 : 1;
    lv_obj_t *toggle_button = Button(actions, wifi.enabled ? "Wi-Fi Off - hold" : "Turn Wi-Fi On", 142, 56);
    if (wifi.enabled) BindHold(toggle_button, toggle, kScopedResetHoldUs); else Bind(toggle_button, toggle);
    UiAction change{}; change.type = UiActionType::kBeginWifiScan;
    Bind(Button(actions, "Change network", 142, 56), change);
    UiAction reconnect{}; reconnect.type = UiActionType::kReconnectWifi;
    Bind(Button(actions, "Reconnect", 142, 56), reconnect);
    lv_obj_t *forget = Button(g_wifi.root, "Forget network - hold 3 s", 448, 48);
    UiAction forget_action{}; forget_action.type = UiActionType::kForgetWifi;
    BindHold(forget, forget_action, kScopedResetHoldUs);
}

#if CONFIG_APP_HVAC_BACKEND_ELECTRA_CLOUD
void SecureClearElectra(void *data, std::size_t size)
{
    volatile uint8_t *bytes = static_cast<volatile uint8_t *>(data);
    while (size-- > 0) *bytes++ = 0;
}

void ClearElectraInput()
{
    SecureClearElectra(g_electra_phone.data(), g_electra_phone.size());
    SecureClearElectra(g_electra_otp.data(), g_electra_otp.size());
    if (g_electra.input == nullptr) return;
    const char *text = lv_textarea_get_text(g_electra.input);
    const std::size_t length = text == nullptr ? 0 : std::strlen(text);
    SecureClearElectra(const_cast<char *>(text), length);
    lv_textarea_set_text(g_electra.input, "");
}

const char *ElectraStateLabel(electra_cloud::ProvisioningState state)
{
    using electra_cloud::ProvisioningState;
    switch (state) {
        case ProvisioningState::kStarting: return "Starting";
        case ProvisioningState::kAccountRequired: return "Account required";
        case ProvisioningState::kRequestingOtp: return "Sending SMS";
        case ProvisioningState::kAwaitingOtp: return "Enter SMS code";
        case ProvisioningState::kValidatingOtp: return "Validating";
        case ProvisioningState::kDiscovering: return "Finding A/C units";
        case ProvisioningState::kSelectingDevices: return "Select A/C units";
        case ProvisioningState::kReady: return "Connected";
        case ProvisioningState::kLockedOut: return "Sign-in required";
        case ProvisioningState::kFailed: return "Attention";
    }
    return "Attention";
}

void ElectraSubmitInput(lv_event_t *event)
{
    if (lv_event_get_code(event) != LV_EVENT_CLICKED || g_electra.input == nullptr) return;
    const electra_cloud::Snapshot snapshot =
        electra_cloud::Manager::Instance().GetSnapshot();
    const char *text = lv_textarea_get_text(g_electra.input);
    const bool otp = snapshot.state == electra_cloud::ProvisioningState::kAwaitingOtp;
    char *target = otp ? g_electra_otp.data() : g_electra_phone.data();
    const std::size_t capacity = otp ? g_electra_otp.size() : g_electra_phone.size();
    SecureClearElectra(target, capacity);
    const std::size_t length = text == nullptr ? 0 : strnlen(text, capacity - 1);
    std::memcpy(target, text, length);
    SecureClearElectra(const_cast<char *>(text), text == nullptr ? 0 : std::strlen(text));
    lv_textarea_set_text(g_electra.input, "");
    UiAction action{};
    action.type = otp ? UiActionType::kElectraSubmitOtp
                      : UiActionType::kElectraRequestOtp;
    if (g_actions.Push(action) != UiActionStatus::kOk) {
        SecureClearElectra(target, capacity);
        g_queue_full.store(true);
    }
}

void CreateElectra(lv_obj_t *screen)
{
    const electra_cloud::Snapshot snapshot =
        electra_cloud::Manager::Instance().GetSnapshot();
    g_rendered_electra_generation = snapshot.generation;
    g_rendered_electra_state = snapshot.state;
    g_electra.root = lv_obj_create(screen);
    StyleRoot(g_electra.root);
    lv_obj_set_scrollable(g_electra.root, false);

    lv_obj_t *header = lv_obj_create(g_electra.root);
    lv_obj_remove_style_all(header);
    lv_obj_set_size(header, LV_PCT(100), 48);
    lv_obj_set_flex_flow(header, LV_FLEX_FLOW_ROW);
    lv_obj_t *back = Button(header, "< Setup", 92, 48);
    UiAction exit{};
    exit.type = UiActionType::kElectraExit;
    Bind(back, exit);
    lv_obj_t *title = lv_label_create(header);
    lv_obj_set_width(title, 230);
    lv_label_set_text(title, "Electra Smart");
    lv_obj_set_style_text_font(title, &lv_font_montserrat_16, 0);
    CreateWifiBadge(header, 112);

    lv_obj_t *card = lv_obj_create(g_electra.root);
    lv_obj_set_size(card, LV_PCT(100), 96);
    StyleSurface(card);
    lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_all(card, 12, 0);
    lv_obj_set_style_pad_gap(card, 6, 0);
    g_electra.status = lv_label_create(card);
    lv_obj_set_style_text_font(g_electra.status, &lv_font_montserrat_16, 0);
    g_electra.detail = lv_label_create(card);
    lv_obj_set_width(g_electra.detail, LV_PCT(100));
    lv_label_set_long_mode(g_electra.detail, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_color(g_electra.detail, lv_color_hex(kMuted), 0);

    using electra_cloud::ProvisioningState;
    const bool phone_page = snapshot.state == ProvisioningState::kAccountRequired ||
                            snapshot.state == ProvisioningState::kFailed ||
                            snapshot.state == ProvisioningState::kLockedOut;
    const bool otp_page = snapshot.state == ProvisioningState::kAwaitingOtp;
    if (phone_page || otp_page) {
        g_electra.input = lv_textarea_create(g_electra.root);
        lv_obj_set_size(g_electra.input, LV_PCT(100), 50);
        lv_textarea_set_one_line(g_electra.input, true);
        lv_textarea_set_accepted_chars(g_electra.input, "0123456789");
        lv_textarea_set_max_length(g_electra.input,
            otp_page ? electra_cloud::kOtpCapacity - 1
                     : electra_cloud::kPhoneCapacity - 1);
        lv_textarea_set_placeholder_text(g_electra.input,
            otp_page ? "SMS code" : "Registered phone (digits only)");
        lv_obj_t *keyboard = lv_keyboard_create(g_electra.root);
        lv_obj_set_size(keyboard, LV_PCT(100), 190);
        lv_keyboard_set_mode(keyboard, LV_KEYBOARD_MODE_NUMBER);
        lv_keyboard_set_textarea(keyboard, g_electra.input);
        lv_obj_t *actions = lv_obj_create(g_electra.root);
        lv_obj_remove_style_all(actions);
        lv_obj_set_size(actions, LV_PCT(100), 48);
        lv_obj_set_flex_flow(actions, LV_FLEX_FLOW_ROW);
        lv_obj_set_style_pad_gap(actions, 8, 0);
        UiAction cancel{};
        cancel.type = UiActionType::kElectraExit;
        Bind(Button(actions, "Cancel", otp_page ? 140 : 220, 48), cancel);
        if (otp_page) {
            UiAction resend{};
            resend.type = UiActionType::kElectraResendOtp;
            Bind(Button(actions, "Resend", 140, 48), resend);
        }
        lv_obj_t *submit = Button(actions, otp_page ? "Verify" : "Send SMS",
                                  otp_page ? 140 : 220, 48, true);
        lv_obj_add_event_cb(submit, ElectraSubmitInput, LV_EVENT_CLICKED, nullptr);
        return;
    }

    if (snapshot.state == ProvisioningState::kSelectingDevices ||
        snapshot.state == ProvisioningState::kReady) {
        g_electra.list = lv_obj_create(g_electra.root);
        lv_obj_set_size(g_electra.list, LV_PCT(100), 230);
        StyleSurface(g_electra.list, 12);
        lv_obj_set_flex_flow(g_electra.list, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_style_pad_all(g_electra.list, 8, 0);
        lv_obj_set_style_pad_gap(g_electra.list, 6, 0);
        lv_obj_set_scroll_dir(g_electra.list, LV_DIR_VER);
        for (std::size_t index = 0; index < snapshot.device_count; ++index) {
            const auto &device = snapshot.devices[index];
            char label[80] = {};
            std::snprintf(label, sizeof(label), "%s  %s",
                          device.selected ? "[x]" : "[ ]", device.name.data());
            lv_obj_t *button = Button(g_electra.list, label, 414, 48,
                                      device.selected);
            UiAction toggle{};
            toggle.type = UiActionType::kElectraToggleDevice;
            toggle.value = static_cast<int32_t>(index);
            Bind(button, toggle);
        }
        if (snapshot.device_count == 0) {
            lv_obj_t *empty = lv_label_create(g_electra.list);
            lv_label_set_text(empty, "No Electra A/C units found");
        }
        lv_obj_t *actions = lv_obj_create(g_electra.root);
        lv_obj_remove_style_all(actions);
        lv_obj_set_size(actions, LV_PCT(100), 48);
        lv_obj_set_flex_flow(actions, LV_FLEX_FLOW_ROW);
        lv_obj_set_style_pad_gap(actions, 8, 0);
        UiAction refresh{};
        refresh.type = UiActionType::kElectraRefreshDevices;
        Bind(Button(actions, "Refresh", 140, 48), refresh);
        if (snapshot.state == ProvisioningState::kSelectingDevices) {
            UiAction save{};
            save.type = UiActionType::kElectraCommitDevices;
            Bind(Button(actions, "Save selection", 292, 48, true), save);
        } else {
            UiAction reset{};
            reset.type = UiActionType::kElectraResetAccount;
            BindHold(Button(actions, "Reset account 3s", 292, 48), reset,
                     kScopedResetHoldUs);
        }
        return;
    }

    lv_obj_t *busy = lv_label_create(g_electra.root);
    lv_obj_set_width(busy, LV_PCT(100));
    lv_obj_set_style_text_align(busy, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_text(busy, "Please wait - cloud request in progress");
    UiAction cancel{};
    cancel.type = UiActionType::kElectraExit;
    Bind(Button(g_electra.root, "Cancel", 448, 48), cancel);
}

void RenderElectra()
{
    const electra_cloud::Snapshot snapshot =
        electra_cloud::Manager::Instance().GetSnapshot();
    lv_label_set_text(g_electra.status, ElectraStateLabel(snapshot.state));
    lv_label_set_text(g_electra.detail, snapshot.message.data());
    const uint32_t color = snapshot.state == electra_cloud::ProvisioningState::kReady
                               ? kReady
                               : (snapshot.state == electra_cloud::ProvisioningState::kFailed ||
                                  snapshot.state == electra_cloud::ProvisioningState::kLockedOut)
                                     ? kOffline : kSending;
    lv_obj_set_style_text_color(g_electra.status, lv_color_hex(color), 0);
}
#endif

void CreateIdle(lv_obj_t *screen)
{
    g_idle.root = lv_obj_create(screen);
    StyleRoot(g_idle.root);
    lv_obj_set_style_bg_color(g_idle.root, lv_color_hex(0x020304), 0);
    lv_obj_set_style_pad_all(g_idle.root, 32, 0);
    lv_obj_set_flex_align(g_idle.root, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    SetVisible(g_idle.root, false);
    g_idle.wallpaper = Wallpaper(g_idle.root, LV_OPA_40);
    g_idle.time = lv_label_create(g_idle.root);
#if LV_FONT_MONTSERRAT_48
    lv_obj_set_style_text_font(g_idle.time, &lv_font_montserrat_48, 0);
#endif
    g_idle.zone = lv_label_create(g_idle.root);
    lv_obj_set_style_text_font(g_idle.zone, &lv_font_montserrat_16, 0);
    g_idle.temperature = lv_label_create(g_idle.root);
#if LV_FONT_MONTSERRAT_40
    lv_obj_set_style_text_font(g_idle.temperature, &lv_font_montserrat_40, 0);
#endif
    g_idle.hint = lv_label_create(g_idle.root);
    lv_label_set_text(g_idle.hint,
                      "Tap to wake - hold 0.6 s for favorite zone");
    lv_obj_set_style_text_color(g_idle.hint, lv_color_hex(kMuted), 0);
    lv_obj_t *badge = CreateWifiBadge(g_idle.root, 112);
    lv_obj_set_floating(badge, true);
    lv_obj_align(badge, LV_ALIGN_TOP_RIGHT, 0, 0);

    // Idle must consume the first touch regardless of which visual child is
    // under the finger. A root callback is insufficient because LVGL hit
    // testing may target a label or the Wi-Fi badge without bubbling the
    // event. Keep this transparent surface above the complete idle view.
    lv_obj_t *wake_surface = lv_obj_create(g_idle.root);
    lv_obj_remove_style_all(wake_surface);
    lv_obj_set_size(wake_surface, 480, 480);
    lv_obj_set_floating(wake_surface, true);
    lv_obj_set_clickable(wake_surface, true);
    lv_obj_set_scrollable(wake_surface, false);
    lv_obj_align(wake_surface, LV_ALIGN_CENTER, 0, 0);
    lv_obj_move_foreground(wake_surface);
    lv_obj_add_event_cb(
        wake_surface,
        [](lv_event_t *event) {
            const lv_event_code_t code = lv_event_get_code(event);
            if (code == LV_EVENT_PRESSED) {
                const int64_t now = esp_timer_get_time();
                g_idle_touch_active.store(true);
                g_last_interaction_us.store(now);
                g_idle_pressed_at_us = now;
                g_idle_open_emitted = false;
                WakePanelHardware(&g_idle_woke_from_off);
                if (g_idle_woke_from_off) {
                    // Keep the idle overlay alive until this physical contact
                    // is released. The active view is deliberately not
                    // restored here, so no control exists beneath the waking
                    // finger while it is pressed.
                    ESP_LOGI(kTag, "WAKE_TOUCH_ARMED awaiting_release=1");
                    lv_event_stop_bubbling(event);
                    lv_event_stop_processing(event);
                    return;
                }
            }
            if (g_idle_woke_from_off) {
                if (code == LV_EVENT_RELEASED ||
                    code == LV_EVENT_PRESS_LOST) {
                    const int64_t released_at = esp_timer_get_time();
                    lv_indev_t *indev = lv_indev_active();
                    if (indev != nullptr) {
                        // Clear LVGL's pressed/click/gesture bookkeeping and
                        // quarantine this input device while the interactive
                        // view is rebuilt. This prevents any trailing sample
                        // or synthesized click from the wake contact from
                        // targeting a newly created control.
                        lv_indev_wait_release(indev);
                        lv_indev_reset(indev, nullptr);
                        lv_indev_enable(indev, false);
                        g_wake_touch_indev = indev;
                    }
                    g_wake_restore_at_us.store(released_at +
                                               kWakeReleaseGuardUs);
                    g_wake_input_enable_at_us.store(
                        released_at + kWakeInputQuarantineUs);
                    g_idle_pressed_at_us = 0;
                    g_idle_open_emitted = false;
                    g_idle_woke_from_off = false;
                    g_idle_touch_active.store(false);
                    ESP_LOGI(kTag,
                             "WAKE_TOUCH_RELEASED restore_guard_ms=%lld "
                             "input_quarantine_ms=%lld",
                             static_cast<long long>(
                                 kWakeReleaseGuardUs / 1000),
                             static_cast<long long>(
                                 kWakeInputQuarantineUs / 1000));
                }
                lv_event_stop_bubbling(event);
                lv_event_stop_processing(event);
                return;
            }
            if (g_wake_restore_at_us.load() != 0) {
                lv_event_stop_bubbling(event);
                lv_event_stop_processing(event);
                return;
            }
            if (code == LV_EVENT_PRESSING && !g_idle_open_emitted &&
                       !g_idle_woke_from_off &&
                       g_idle_pressed_at_us != 0 &&
                       esp_timer_get_time() - g_idle_pressed_at_us >=
                           kIdleOpenHoldUs) {
                UiAction action{};
                action.type = UiActionType::kOpenZone;
                action.zone_id = g_favorite_zone_id.load();
                if (action.zone_id != zone_core::kInvalidZoneId) {
                    g_idle_open_emitted =
                        g_actions.Push(action) == UiActionStatus::kOk;
                }
            } else if (code == LV_EVENT_RELEASED ||
                       code == LV_EVENT_PRESS_LOST) {
                if (!g_idle_open_emitted) {
                    UiAction wake{};
                    wake.type = UiActionType::kWakeDisplay;
                    if (g_actions.Push(wake) != UiActionStatus::kOk) {
                        g_queue_full.store(true);
                    }
                }
                g_idle_pressed_at_us = 0;
                g_idle_open_emitted = false;
                g_idle_woke_from_off = false;
                g_idle_touch_active.store(false);
            }
        },
        LV_EVENT_ALL, nullptr);
}

ActiveView ViewForScreen(UiScreen screen)
{
    switch (screen) {
        case UiScreen::kHome: return ActiveView::kHome;
        case UiScreen::kZones: return ActiveView::kZones;
        case UiScreen::kZoneDetail: return ActiveView::kDetail;
        case UiScreen::kIdle: return ActiveView::kIdle;
        case UiScreen::kSetup: return ActiveView::kSetup;
        case UiScreen::kWifi: return ActiveView::kWifi;
        case UiScreen::kHvac:
#if CONFIG_APP_HVAC_BACKEND_ELECTRA_CLOUD
            if (hvac_backend::SelectedBackendDescriptor().kind ==
                hvac_backend::Kind::kElectraCloud) return ActiveView::kElectra;
#endif
            return ActiveView::kSection;
        case UiScreen::kZigbee:
        case UiScreen::kMatterOrHap:
        case UiScreen::kDisplay:
        case UiScreen::kDevice:
        case UiScreen::kDiagnostics:
        case UiScreen::kRecovery:
            return ActiveView::kSection;
    }
    return ActiveView::kHome;
}

lv_obj_t *ActiveRoot()
{
    switch (g_active_view) {
        case ActiveView::kHome: return g_home.root;
        case ActiveView::kZones: return g_zones.root;
        case ActiveView::kDetail: return g_detail.root;
        case ActiveView::kIdle: return g_idle.root;
        case ActiveView::kSetup: return g_setup.root;
        case ActiveView::kWifi: return g_wifi.root;
#if CONFIG_APP_HVAC_BACKEND_ELECTRA_CLOUD
        case ActiveView::kElectra: return g_electra.root;
#endif
        case ActiveView::kSection: return g_section.root;
        case ActiveView::kNone: return nullptr;
    }
    return nullptr;
}

void ClearWidgetReferences()
{
    g_home = {};
    g_zones = {};
    g_detail = {};
    g_setup = {};
    g_wifi = {};
#if CONFIG_APP_HVAC_BACKEND_ELECTRA_CLOUD
    g_electra = {};
#endif
    g_section = {};
    g_idle = {};
    g_wifi_badge = nullptr;
}

void EnsureActiveView()
{
    const ActiveView requested = ViewForScreen(g_model.screen);
    bool wifi_refresh = false;
    if (requested == ActiveView::kWifi && g_active_view == requested) {
        const WifiSnapshot snapshot = WifiManager::Instance().GetSnapshot();
        wifi_refresh = g_rendered_wifi_page != g_wifi_page ||
            (g_wifi_page == WifiPage::kChoose &&
             snapshot.scan_generation != g_rendered_wifi_generation);
    }
#if CONFIG_APP_HVAC_BACKEND_ELECTRA_CLOUD
    bool electra_refresh = false;
    if (requested == ActiveView::kElectra && g_active_view == requested) {
        const electra_cloud::Snapshot snapshot =
            electra_cloud::Manager::Instance().GetSnapshot();
        electra_refresh = snapshot.generation != g_rendered_electra_generation ||
                          snapshot.state != g_rendered_electra_state;
    }
#else
    constexpr bool electra_refresh = false;
#endif
    if (requested == g_active_view && !wifi_refresh && !electra_refresh) return;

    lv_obj_t *old_root = ActiveRoot();
    if (old_root != nullptr) lv_obj_delete(old_root);
    ClearWidgetReferences();
    g_binding_count = 0;

    lv_obj_t *screen = lv_screen_active();
    switch (requested) {
        case ActiveView::kHome: CreateHome(screen); break;
        case ActiveView::kZones: CreateZones(screen); break;
        case ActiveView::kDetail: CreateDetail(screen); break;
        case ActiveView::kIdle: CreateIdle(screen); break;
        case ActiveView::kSetup: CreateSetup(screen); break;
        case ActiveView::kWifi:
            CreateWifi(screen);
            g_rendered_wifi_page = g_wifi_page;
            break;
#if CONFIG_APP_HVAC_BACKEND_ELECTRA_CLOUD
        case ActiveView::kElectra: CreateElectra(screen); break;
#endif
        case ActiveView::kSection: CreateSection(screen); break;
        case ActiveView::kNone: return;
    }
    g_active_view = requested;
    SetVisible(ActiveRoot(), true);

    lv_mem_monitor_t memory{};
    lv_mem_monitor(&memory);
    ESP_LOGI(kTag,
             "LVGL_VIEW_READY view=%u used=%u%% free=%u largest=%u frag=%u%%",
             static_cast<unsigned>(requested),
             static_cast<unsigned>(memory.used_pct),
             static_cast<unsigned>(memory.free_size),
             static_cast<unsigned>(memory.free_biggest_size),
             static_cast<unsigned>(memory.frag_pct));
}

void BuildSnapshots(std::array<zone_core::ZoneSnapshot,
                               zone_core::kMaxEnabledZones> *snapshots,
                    std::size_t *count)
{
#if CONFIG_APP_HVAC_BACKEND_ELECTRA_CLOUD
    const electra_cloud::Snapshot cloud =
        electra_cloud::Manager::Instance().GetSnapshot();
    *count = 0;
    for (std::size_t device_index = 0;
         device_index < cloud.device_count && *count < snapshots->size();
         ++device_index) {
        const electra_cloud::Device &source = cloud.devices[device_index];
        if (!source.selected) continue;
        uint64_t identity = 1469598103934665603ULL;
        for (const char *cursor = source.id.data(); *cursor != '\0'; ++cursor) {
            identity ^= static_cast<uint8_t>(*cursor);
            identity *= 1099511628211ULL;
        }
        if (identity == zone_core::kInvalidZoneId) identity = 1;
        auto &snapshot = (*snapshots)[(*count)++];
        snapshot = {};
        snapshot.configuration.id = identity;
        snapshot.configuration.ccm_index = static_cast<uint8_t>(device_index);
        snapshot.configuration.enabled = true;
        snapshot.configuration.capabilities = zone_core::kCapabilityPower |
            zone_core::kCapabilityMode | zone_core::kCapabilityFan |
            zone_core::kCapabilityCoolingSetpoint |
            zone_core::kCapabilityHeatingSetpoint |
            zone_core::kCapabilityLocalTemperature;
        std::snprintf(snapshot.configuration.name.data(),
                      snapshot.configuration.name.size(), "%s",
                      source.name.data());
        snapshot.confirmed.initialized = source.telemetry_valid;
        snapshot.confirmed.online = source.online;
        snapshot.confirmed.values.power = source.power;
        snapshot.confirmed.values.mode =
            static_cast<zone_core::HvacMode>(source.power ? source.mode : 0);
        snapshot.confirmed.values.fan =
            static_cast<zone_core::FanMode>(source.fan);
        snapshot.confirmed.values.cooling_setpoint_centi_c =
            source.setpoint_centi_c;
        snapshot.confirmed.values.heating_setpoint_centi_c =
            source.setpoint_centi_c;
        snapshot.confirmed.local_temperature_centi_c =
            source.room_temperature_centi_c;
        snapshot.confirmed.version = cloud.generation;
        snapshot.confirmed.last_success_us = esp_timer_get_time();
    }
    return;
#endif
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
#if CONFIG_APP_HVAC_BACKEND_ELECTRA_CLOUD
    switch (electra_cloud::Manager::Instance().GetSnapshot().state) {
        case electra_cloud::ProvisioningState::kReady:
            g_model.connectivity.ccm = UiSubsystemState::kReady;
            break;
        case electra_cloud::ProvisioningState::kRequestingOtp:
        case electra_cloud::ProvisioningState::kValidatingOtp:
        case electra_cloud::ProvisioningState::kDiscovering:
            g_model.connectivity.ccm = UiSubsystemState::kConnecting;
            break;
        case electra_cloud::ProvisioningState::kFailed:
        case electra_cloud::ProvisioningState::kLockedOut:
            g_model.connectivity.ccm = UiSubsystemState::kAttention;
            break;
        default:
            g_model.connectivity.ccm = UiSubsystemState::kNotConfigured;
            break;
    }
#else
    g_model.connectivity.ccm = UiSubsystemState::kNotConfigured;
#endif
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
    std::size_t count = 0;
    BuildSnapshots(&g_zone_snapshots, &count);
    ui_core::BuildZoneModels(g_zone_snapshots.data(), count, &g_model);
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
#if CONFIG_APP_HVAC_BACKEND_ELECTRA_CLOUD
    const electra_cloud::Snapshot cloud =
        electra_cloud::Manager::Instance().GetSnapshot();
    for (std::size_t index = 0; index < cloud.device_count; ++index) {
        const auto &device = cloud.devices[index];
        if (!device.selected) continue;
        uint64_t identity = 1469598103934665603ULL;
        for (const char *cursor = device.id.data(); *cursor != '\0'; ++cursor) {
            identity ^= static_cast<uint8_t>(*cursor);
            identity *= 1099511628211ULL;
        }
        if (identity == zone_core::kInvalidZoneId) identity = 1;
        if (identity != action.zone_id) continue;
        esp_err_t result = ESP_ERR_INVALID_ARG;
        switch (action.type) {
            case UiActionType::kSetPower:
                result = electra_cloud::Manager::Instance().SetPower(
                    index, action.value != 0, action.enqueued_at_us,
                    device.id.data());
                break;
            case UiActionType::kSetMode:
                result = electra_cloud::Manager::Instance().SetMode(
                    index, static_cast<uint8_t>(action.value),
                    action.enqueued_at_us, device.id.data());
                break;
            case UiActionType::kSetFan:
                result = electra_cloud::Manager::Instance().SetFan(
                    index, static_cast<uint8_t>(action.value),
                    action.enqueued_at_us, device.id.data());
                break;
            case UiActionType::kSetCoolingSetpoint:
            case UiActionType::kSetHeatingSetpoint:
                result = electra_cloud::Manager::Instance().SetSetpoint(
                    index, static_cast<int16_t>(action.value),
                    action.enqueued_at_us, device.id.data());
                break;
            default:
                break;
        }
        if (result != ESP_OK) {
            ESP_LOGW(kTag, "Electra command rejected locally: %s",
                     esp_err_to_name(result));
        }
        return;
    }
    ESP_LOGW(kTag, "Electra command zone not found");
    return;
#endif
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
    ESP_LOGI(kTag,
             "UI_ACTION type=%u screen=%u zone=%u value=%ld scope=%u",
             static_cast<unsigned>(action.type),
             static_cast<unsigned>(action.screen),
             static_cast<unsigned>(action.zone_id),
             static_cast<long>(action.value),
             static_cast<unsigned>(action.reset_scope));
    g_last_interaction_us.store(esp_timer_get_time());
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
            if (index < g_model.zone_count && WakePanelHardware()) {
                g_model.selected_zone = index;
                g_model.screen = UiScreen::kZoneDetail;
                g_model.display_dimmed = false;
                g_model.display_off = false;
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
        case UiActionType::kBeginWifiScan:
            g_wifi_page = WifiPage::kChoose;
            if (WifiManager::Instance().Scan() != ESP_OK) {
                ESP_LOGW(kTag, "Wi-Fi scan request was not accepted");
            }
            break;
        case UiActionType::kCancelWifiScan:
            if (WifiManager::Instance().CancelScan() != ESP_OK) {
                ESP_LOGW(kTag, "Wi-Fi scan cancellation was not accepted");
            }
            g_wifi_page = WifiPage::kStatus;
            break;
        case UiActionType::kSetWifiEnabled: {
            const bool enable = action.value != 0;
            if (WifiManager::Instance().SetEnabled(enable) != ESP_OK) {
                ESP_LOGW(kTag, "Wi-Fi power change was not accepted");
            }
            ClearWifiPassword();
            g_wifi_page = WifiPage::kStatus;
            if (enable &&
                !WifiManager::Instance().GetSnapshot().provisioned) {
                g_wifi_page = WifiPage::kChoose;
                if (WifiManager::Instance().Scan() != ESP_OK) {
                    ESP_LOGW(kTag, "Wi-Fi scan after enabling failed");
                }
            }
            break;
        }
        case UiActionType::kReconnectWifi:
            if (WifiManager::Instance().Reconnect() != ESP_OK) {
                ESP_LOGW(kTag, "Wi-Fi reconnect was not accepted");
                g_wifi_page = WifiPage::kStatus;
            } else {
                g_wifi_page = WifiPage::kProgress;
            }
            break;
        case UiActionType::kSelectWifiNetwork: {
            const WifiSnapshot snapshot = WifiManager::Instance().GetSnapshot();
            const std::size_t index = static_cast<std::size_t>(action.value);
            if (index >= snapshot.networks.size() ||
                !snapshot.networks[index].supported) {
                ESP_LOGW(kTag, "Invalid or unsupported Wi-Fi selection");
                break;
            }
            g_selected_wifi = snapshot.networks[index];
            ClearWifiPassword();
            g_wifi_page = WifiPage::kPassword;
            break;
        }
        case UiActionType::kSubmitWifiPassword: {
            const std::size_t length = strnlen(g_wifi_password.data(),
                                               g_wifi_password.size());
            const bool password_required =
                g_selected_wifi.auth_mode != WIFI_AUTH_OPEN &&
                g_selected_wifi.auth_mode != WIFI_AUTH_OWE;
            if ((password_required && (length < 8 || length > 63)) ||
                (!password_required && length != 0)) {
                ESP_LOGW(kTag, "Wi-Fi password did not meet network requirements");
                ClearWifiPassword();
                break;
            }
            std::string password(g_wifi_password.data(), length);
            ClearWifiPassword();
            const esp_err_t err = WifiManager::Instance().Connect(
                g_selected_wifi, password);
            volatile char *secret = password.empty() ? nullptr : password.data();
            for (std::size_t index = 0; index < password.size(); ++index) {
                secret[index] = 0;
            }
            password.clear();
            if (err == ESP_OK) {
                g_wifi_page = WifiPage::kProgress;
            } else {
                ESP_LOGW(kTag, "Wi-Fi connection request was not accepted");
            }
            break;
        }
        case UiActionType::kWifiBack:
            ClearWifiPassword();
            g_wifi_page = g_wifi_page == WifiPage::kPassword
                              ? WifiPage::kChoose
                              : WifiPage::kStatus;
            break;
        case UiActionType::kForgetWifi:
            ClearWifiPassword();
            if (WifiManager::Instance().ForgetNetwork() != ESP_OK) {
                ESP_LOGW(kTag, "Wi-Fi forget request failed");
            }
            g_wifi_page = WifiPage::kStatus;
            break;
        case UiActionType::kBeginControllerScan:
            g_discovery = {true, false, false, 1, esp_timer_get_time()};
            break;
        case UiActionType::kCancelControllerScan:
            g_discovery.scanning = false;
            g_discovery.pass = 0;
            break;
        case UiActionType::kBeginManualControllerEntry:
            g_discovery.scanning = false;
            g_discovery.manual_entry = true;
            break;
        case UiActionType::kConfirmController:
            g_discovery.scanning = false;
            g_discovery.manual_entry = false;
            g_discovery.confirmed = true;
            g_discovery.pass = 2;
            break;
#if CONFIG_APP_HVAC_BACKEND_ELECTRA_CLOUD
        case UiActionType::kElectraRequestOtp: {
            const esp_err_t result = electra_cloud::Manager::Instance().RequestOtp(
                g_electra_phone.data());
            SecureClearElectra(g_electra_phone.data(), g_electra_phone.size());
            if (result != ESP_OK) ESP_LOGW(kTag, "Electra SMS request rejected: %s", esp_err_to_name(result));
            break;
        }
        case UiActionType::kElectraSubmitOtp: {
            const esp_err_t result = electra_cloud::Manager::Instance().SubmitOtp(
                g_electra_otp.data());
            SecureClearElectra(g_electra_otp.data(), g_electra_otp.size());
            if (result != ESP_OK) ESP_LOGW(kTag, "Electra OTP submission rejected: %s", esp_err_to_name(result));
            break;
        }
        case UiActionType::kElectraResendOtp:
            electra_cloud::Manager::Instance().ResendOtp();
            break;
        case UiActionType::kElectraCancel:
            ClearElectraInput();
            electra_cloud::Manager::Instance().CancelProvisioning();
            break;
        case UiActionType::kElectraExit:
            ClearElectraInput();
            {
                const auto state = electra_cloud::Manager::Instance()
                                       .GetSnapshot().state;
                if (state != electra_cloud::ProvisioningState::kReady &&
                    state != electra_cloud::ProvisioningState::kSelectingDevices) {
                    electra_cloud::Manager::Instance().CancelProvisioning();
                }
            }
            g_model.screen = UiScreen::kSetup;
            break;
        case UiActionType::kElectraToggleDevice: {
            const auto snapshot = electra_cloud::Manager::Instance().GetSnapshot();
            const std::size_t index = static_cast<std::size_t>(action.value);
            if (index < snapshot.device_count) {
                electra_cloud::Manager::Instance().SetSelected(
                    index, !snapshot.devices[index].selected);
            }
            break;
        }
        case UiActionType::kElectraCommitDevices:
            electra_cloud::Manager::Instance().CommitSelection();
            break;
        case UiActionType::kElectraRefreshDevices:
            electra_cloud::Manager::Instance().RefreshDevices();
            break;
        case UiActionType::kElectraResetAccount:
            ClearElectraInput();
            electra_cloud::Manager::Instance().ResetAccount();
            break;
#else
        case UiActionType::kElectraRequestOtp:
        case UiActionType::kElectraSubmitOtp:
        case UiActionType::kElectraResendOtp:
        case UiActionType::kElectraCancel:
        case UiActionType::kElectraExit:
        case UiActionType::kElectraToggleDevice:
        case UiActionType::kElectraCommitDevices:
        case UiActionType::kElectraRefreshDevices:
        case UiActionType::kElectraResetAccount:
            break;
#endif
        case UiActionType::kBeginZigbeePairing:
            if (ZigbeeProbe_RequestSteering() != ESP_OK) {
                ESP_LOGW(kTag, "Zigbee steering request was not accepted");
            }
            break;
        case UiActionType::kBeginEcosystemPairing:
            // Matter and HAP advertise through their owning stacks. This
            // action only returns the user to the live pairing status panel.
            g_model.screen = UiScreen::kMatterOrHap;
            break;
        case UiActionType::kAdjustBrightness: {
            const int next = static_cast<int>(g_active_brightness) +
                             static_cast<int>(action.value);
            g_active_brightness = static_cast<uint8_t>(
                next < 20 ? 20 : (next > 100 ? 100 : next));
            if (user_display != nullptr && !g_model.display_dimmed) {
                user_display->Set_Backlight(g_active_brightness);
            }
            break;
        }
        case UiActionType::kToggleWallpaper:
            g_model.wallpaper_enabled = !g_model.wallpaper_enabled;
            break;
        case UiActionType::kSetFavoriteZone:
            if (static_cast<std::size_t>(action.value) < g_model.zone_count) {
                g_favorite_zone = static_cast<std::size_t>(action.value);
            }
            break;
        case UiActionType::kPreviewIdle:
            g_model.screen_before_idle = g_model.screen;
            g_model.screen = UiScreen::kIdle;
            g_model.display_dimmed = true;
            if (user_display != nullptr) user_display->Set_Backlight(10);
            break;
        case UiActionType::kWakeDisplay:
            if (WakePanelHardware()) {
                g_model.screen = g_model.screen_before_idle;
                g_model.display_dimmed = false;
                g_model.display_off = false;
            }
            break;
        case UiActionType::kConfirmScopedReset:
            switch (action.reset_scope) {
                case ui_core::UiResetScope::kWifi:
                    if (WifiManager::Instance().ForgetNetwork() != ESP_OK) {
                        ESP_LOGW(kTag, "Scoped Wi-Fi reset failed");
                    }
                    break;
#if CONFIG_APP_PROFILE_ZIGBEE_MATTER
                case ui_core::UiResetScope::kMatter:
                    if (MatterProbe_FactoryReset() != ESP_OK) {
                        ESP_LOGW(kTag, "Scoped Matter reset failed");
                    }
                    break;
#endif
                case ui_core::UiResetScope::kZigbee:
                    ZigbeeProbe_FactoryReset();
                    break;
                case ui_core::UiResetScope::kCcm:
                    g_discovery = {};
                    break;
                case ui_core::UiResetScope::kFactory:
                    // Full erase is deliberately unavailable until all
                    // profile owners provide a coordinated scoped API.
                    ESP_LOGW(kTag, "Full reset unavailable; use scoped resets");
                    break;
                default:
                    ESP_LOGW(kTag, "Reset scope unavailable in this profile");
                    break;
            }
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
        g_zones.connectivity, "Wi-Fi %s · HVAC %s · Zigbee %s · Eco %s",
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
        lv_label_set_text(g_detail.target_note, "Confirmed by simulation");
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
        const char *step_label = ui_core::SetupStepLabel(
            g_model.profile, g_setup_progress.step);
        if (g_setup_progress.step == ui_core::SetupStep::kController &&
            hvac_backend::SelectedBackendDescriptor().kind ==
                hvac_backend::Kind::kElectraCloud) {
            step_label = "Connect Electra Smart account";
        }
        lv_label_set_text(g_setup.progress, step_label);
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
        "station state",
        hvac_backend::SelectedBackendDescriptor().kind ==
                hvac_backend::Kind::kElectraCloud
            ? "cloud account state" : "controller state",
        "network state", "pairing state",
        "defaults active", "build fixed", "health available", "scoped actions"};
    for (std::size_t index = 0; index < states.size(); ++index) {
        lv_label_set_text_fmt(g_setup.statuses[index], "%s · %s",
                              SubsystemLabel(states[index]), events[index]);
        lv_obj_set_style_text_color(g_setup.statuses[index],
                                    lv_color_hex(StatusColor(states[index])), 0);
    }
}

void ConfigureSectionButton(std::size_t index, const char *label,
                            const UiAction &action, bool visible = true)
{
    if (index >= g_section.buttons.size()) return;
    SetVisible(g_section.buttons[index], visible);
    lv_obj_t *text = lv_obj_get_child(g_section.buttons[index], 0);
    if (text != nullptr) lv_label_set_text(text, label);
    if (g_section.button_actions[index] != nullptr) {
        g_section.button_actions[index]->action = action;
    }
}

void RenderSection()
{
    const char *title = "Setup";
    const char *detail = "This setup page is ready for its dedicated workflow.";
    UiSubsystemState state = UiSubsystemState::kReady;
    SetVisible(g_section.actions, true);
    SetVisible(g_section.recovery, false);
    for (std::size_t index = 0; index < g_section.buttons.size(); ++index) {
        ConfigureSectionButton(index, "", UiAction{}, false);
    }
    switch (g_model.screen) {
        case UiScreen::kWifi:
            title = "Network";
            state = g_model.connectivity.wifi;
            {
                const WifiSnapshot wifi = WifiManager::Instance().GetSnapshot();
                static char wifi_detail[220];
                std::snprintf(wifi_detail, sizeof(wifi_detail),
                              "One station is shared by Matter and HVAC. "
                              "%u networks found - generation %lu. "
                              "SSID, password and IP are intentionally hidden.",
                              static_cast<unsigned>(wifi.networks.size()),
                              static_cast<unsigned long>(wifi.scan_generation));
                detail = wifi_detail;
                UiAction scan{};
                scan.type = UiActionType::kBeginWifiScan;
                ConfigureSectionButton(0, wifi.scanning ? "Scanning" : "Scan",
                                       scan);
            }
            break;
        case UiScreen::kHvac:
            title = "HVAC & Zones";
            if (hvac_backend::SelectedBackendDescriptor().kind ==
                hvac_backend::Kind::kElectraCloud) {
                state = UiSubsystemState::kNotConfigured;
                detail = "Electra Smart · verified HTTPS cloud. Account login, "
                         "SMS verification and device selection arrive in the "
                         "attended provisioning slice; no credentials are "
                         "compiled into this image.";
                break;
            }
            state = g_discovery.confirmed ? UiSubsystemState::kReady
                                          : (g_discovery.scanning
                                                 ? UiSubsystemState::kConnecting
                                                 : UiSubsystemState::kNotConfigured);
            {
                static char hvac_detail[300];
                const char *phase = g_discovery.scanning
                    ? (g_discovery.pass == 1 ? "pass 1 of 2" : "pass 2 of 2")
                    : (g_discovery.manual_entry ? "manual candidate ready"
                       : g_discovery.confirmed ? "controller confirmed"
                                               : "awaiting explicit scan");
                std::snprintf(
                    hvac_detail, sizeof(hvac_detail),
                    "CCM-15 · local HTTP · %s. Read-only scan checks 64 "
                    "slots; 6 detected, 6 online, 6 enabled, 0 missing. "
                    "Six-zone product limit; a seventh selection is rejected.",
                    phase);
                detail = hvac_detail;
                UiAction scan{};
                scan.type = UiActionType::kBeginControllerScan;
                ConfigureSectionButton(0, "Scan 64", scan,
                                       !g_discovery.scanning);
                UiAction cancel{};
                cancel.type = UiActionType::kCancelControllerScan;
                ConfigureSectionButton(1, "Cancel", cancel,
                                       g_discovery.scanning);
                UiAction manual{};
                manual.type = UiActionType::kBeginManualControllerEntry;
                ConfigureSectionButton(2, "Manual", manual,
                                       !g_discovery.scanning);
                UiAction confirm{};
                confirm.type = UiActionType::kConfirmController;
                ConfigureSectionButton(3, "Confirm", confirm,
                                       !g_discovery.scanning);
            }
            break;
        case UiScreen::kZigbee:
            title = "Zigbee";
            state = g_model.connectivity.zigbee;
            {
                const ZigbeeProbeSnapshot zigbee = ZigbeeProbe_GetSnapshot();
                static char zigbee_detail[220];
                std::snprintf(zigbee_detail, sizeof(zigbee_detail),
                              "Zemismart/Tuya admission · channel %u · %s. "
                              "Network identifiers and pairing secrets are hidden.",
                              static_cast<unsigned>(zigbee.channel),
                              zigbee.state == ZigbeeProbeState::kJoined
                                  ? "joined" : "not joined");
                detail = zigbee_detail;
                UiAction pair{};
                pair.type = UiActionType::kBeginZigbeePairing;
                ConfigureSectionButton(0, "Pair", pair);
            }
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
#if CONFIG_APP_PROFILE_ZIGBEE_MATTER
                static char matter_detail[240];
                const MatterProbeSnapshot matter = MatterProbe_GetSnapshot();
                std::snprintf(matter_detail, sizeof(matter_detail),
                              "Native Matter over shared Wi-Fi · %u fabric(s) · "
                              "6 bridged zone endpoints. Commissioning data is "
                              "never retained or shown by this status screen.",
                              static_cast<unsigned>(matter.fabric_count));
                detail = matter_detail;
#else
                detail = "Matter is not compiled into this profile.";
#endif
            } else {
                detail = "Development probe status; no native ecosystem "
                         "commissioning is exposed by this profile.";
            }
            {
                UiAction pair{};
                pair.type = UiActionType::kBeginEcosystemPairing;
                ConfigureSectionButton(0, "Pair", pair,
                                       g_model.profile !=
                                           ui_core::UiProfile::kZigbeeProbe);
            }
            break;
        case UiScreen::kDisplay:
            title = "Display";
            {
                static char display_detail[240];
                std::snprintf(display_detail, sizeof(display_detail),
                              "Brightness %u%% · Dim after 30 s · wallpaper %s. "
                              "Pixel shift runs in glance view. Panel Off is "
                              "disabled until CST92xx wake is proven on hardware.",
                              static_cast<unsigned>(g_active_brightness),
                              g_model.wallpaper_enabled ? "on" : "off");
                detail = display_detail;
                UiAction down{};
                down.type = UiActionType::kAdjustBrightness;
                down.value = -10;
                ConfigureSectionButton(0, "Dim -", down);
                UiAction up{};
                up.type = UiActionType::kAdjustBrightness;
                up.value = 10;
                ConfigureSectionButton(1, "Bright +", up);
                UiAction wallpaper{};
                wallpaper.type = UiActionType::kToggleWallpaper;
                ConfigureSectionButton(2, "Wallpaper", wallpaper);
                UiAction favorite{};
                favorite.type = UiActionType::kSetFavoriteZone;
                favorite.value = static_cast<int32_t>(
                    g_model.zone_count == 0
                        ? 0 : (g_favorite_zone + 1) % g_model.zone_count);
                ConfigureSectionButton(3, "Favorite +", favorite,
                                       g_model.zone_count != 0);
            }
            break;
        case UiScreen::kDevice:
            title = "Device";
            {
                static char device_detail[180];
                std::snprintf(device_detail, sizeof(device_detail),
                              "Build profile and %s backend are read-only. "
                              "Reflash to change.",
                              hvac_backend::SelectedBackendDescriptor().display_name);
                detail = device_detail;
            }
            break;
        case UiScreen::kDiagnostics:
            title = "Diagnostics";
            {
                static char diagnostic_detail[300];
                SystemTelemetrySnapshot telemetry{};
                {
                    std::lock_guard<std::mutex> lock(g_telemetry_mutex);
                    telemetry = g_telemetry;
                }
                std::snprintf(
                    diagnostic_detail, sizeof(diagnostic_detail),
                    "Sanitized health · heap %u KiB, minimum %u KiB, stack %lu B, "
                    "watchdog %s, reset reason %d. No SSID, IP, PAN, controller "
                    "URL, setup code, credential or raw protocol payload is shown.",
                    static_cast<unsigned>(telemetry.free_heap_bytes / 1024),
                    static_cast<unsigned>(telemetry.minimum_free_heap_bytes / 1024),
                    static_cast<unsigned long>(telemetry.telemetry_stack_high_water_bytes),
                    telemetry.task_watchdog_healthy ? "OK" : "unavailable",
                    static_cast<int>(esp_reset_reason()));
                detail = diagnostic_detail;
            }
            break;
        case UiScreen::kRecovery:
            title = "Recovery";
            detail = "Hold a scoped action for 3 seconds. Wi-Fi removes only the "
                     "station profile; Matter removes fabrics and Matter-managed "
                     "Wi-Fi; Zigbee removes only Zigbee network state. Full reset "
                     "is intentionally unavailable until coordinated erase exists.";
            SetVisible(g_section.actions, false);
            SetVisible(g_section.recovery, true);
#if !CONFIG_APP_PROFILE_ZIGBEE_MATTER
            SetEnabled(g_section.reset_buttons[1], false);
#else
            SetEnabled(g_section.reset_buttons[1], true);
#endif
            SetEnabled(g_section.reset_buttons[3], false);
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

void RenderWifi()
{
    RenderWifiBadge();
    if (g_wifi.status == nullptr || g_wifi.detail == nullptr) return;
    const WifiSnapshot wifi = WifiManager::Instance().GetSnapshot();
    const char *status = "Not configured";
    uint32_t color = kSending;
    if (!wifi.enabled || wifi.user_disabled) {
        status = "Wi-Fi Off";
        color = kMuted;
    } else if (wifi.state == WifiConnectionState::kConnected) {
        status = g_wifi_page == WifiPage::kProgress ? "Connected" : "Ready";
        color = kReady;
    } else if (wifi.state == WifiConnectionState::kConnecting) {
        status = "Connecting";
    } else if (wifi.state == WifiConnectionState::kFailed) {
        status = "Couldn't connect";
        color = kOffline;
    } else if (wifi.provisioned) {
        status = "Attention";
        color = kOffline;
    }
    lv_label_set_text(g_wifi.status, status);
    lv_obj_set_style_text_color(g_wifi.status, lv_color_hex(color), 0);

    static char detail[640];
    if (g_wifi_page == WifiPage::kProgress) {
        const unsigned step =
            wifi.stage == WifiConnectStage::kAssociating ? 1 :
            wifi.stage == WifiConnectStage::kAuthenticating ? 2 :
            wifi.stage == WifiConnectStage::kDhcp ? 3 :
            wifi.stage == WifiConnectStage::kCommitting ||
            wifi.stage == WifiConnectStage::kConnected ? 4 : 0;
        std::snprintf(detail, sizeof(detail),
                      "%s\n\n%s Associate\n%s Authenticate\n%s DHCP address\n%s Save network\n\n%s",
                      wifi.ssid.empty() ? g_selected_wifi.ssid.c_str() : wifi.ssid.c_str(),
                      step >= 1 ? "[ok]" : "[ ]", step >= 2 ? "[ok]" : "[ ]",
                      step >= 3 ? "[ok]" : "[ ]", step >= 4 ? "[ok]" : "[ ]",
                      wifi.message.c_str());
    } else if (!wifi.enabled || wifi.user_disabled) {
        std::snprintf(detail, sizeof(detail),
                      "Radio disabled by user. Matter, HVAC, network time and remote control are offline.\n\nSaved network and Matter fabrics are retained.");
    } else {
        const char *ipv6 = wifi.ipv6_addresses.empty()
                               ? "Not assigned"
                               : wifi.ipv6_addresses.front().c_str();
        std::snprintf(detail, sizeof(detail),
                      "Network  %s\nSecurity  %s\nSignal  %d dBm | %d/4\nHostname  %s\nIPv4  %s\nIPv6  %s\n\n%s",
                      wifi.ssid.empty() ? "Not configured" : wifi.ssid.c_str(),
                      WifiSecurityLabel(wifi.auth_mode), wifi.rssi,
                      WifiBars(wifi.rssi), wifi.hostname.c_str(),
                      wifi.ipv4_address.empty() ? "Not assigned" : wifi.ipv4_address.c_str(),
                      ipv6, wifi.message.c_str());
    }
    lv_label_set_text(g_wifi.detail, detail);
}

void RenderIdle()
{
    const int64_t seconds = esp_timer_get_time() / 1000000;
    const int64_t minutes = seconds / 60;
    lv_label_set_text_fmt(g_idle.time, "UP %02lld:%02lld",
                          static_cast<long long>((minutes / 60) % 24),
                          static_cast<long long>(minutes % 60));
    if (g_model.zone_count == 0) {
        g_favorite_zone_id.store(zone_core::kInvalidZoneId);
        lv_label_set_text(g_idle.zone, "No enabled zone");
        lv_label_set_text(g_idle.temperature, "-- C");
        return;
    }
    if (g_favorite_zone >= g_model.zone_count) g_favorite_zone = 0;
    const UiZoneModel &zone = g_model.zones[g_favorite_zone];
    g_favorite_zone_id.store(zone.id);
    lv_label_set_text(g_idle.zone, zone.name.data());
    lv_label_set_text_fmt(g_idle.temperature, "%d.%d C",
                          zone.local_temperature_centi_c / 100,
                          (zone.local_temperature_centi_c < 0
                               ? -zone.local_temperature_centi_c
                               : zone.local_temperature_centi_c) % 100 / 10);
    const int shift = static_cast<int>((seconds / 60) % 5) - 2;
    lv_obj_set_style_translate_x(g_idle.zone, shift, 0);
    lv_obj_set_style_translate_y(g_idle.temperature, -shift, 0);
}

void Render()
{
    EnsureActiveView();
    switch (g_active_view) {
        case ActiveView::kHome:
            RenderHome();
            SetVisible(g_home.wallpaper, g_model.wallpaper_enabled);
            break;
        case ActiveView::kZones:
            RenderZones();
            SetVisible(g_zones.wallpaper, g_model.wallpaper_enabled);
            break;
        case ActiveView::kDetail:
            RenderDetail();
            SetVisible(g_detail.wallpaper, g_model.wallpaper_enabled);
            break;
        case ActiveView::kIdle:
            RenderIdle();
            SetVisible(g_idle.wallpaper, g_model.wallpaper_enabled);
            break;
        case ActiveView::kSetup: RenderSetup(); break;
        case ActiveView::kWifi: RenderWifi(); break;
#if CONFIG_APP_HVAC_BACKEND_ELECTRA_CLOUD
        case ActiveView::kElectra: RenderElectra(); break;
#endif
        case ActiveView::kSection: RenderSection(); break;
        case ActiveView::kNone: break;
    }
    RenderWifiBadge();
}

void ControllerTask(void *)
{
    while (true) {
        if (g_protocol_ready.load()) TryLoadSetupProgress();
        UiAction action{};
        while (g_actions.Pop(&action) == UiActionStatus::kOk) {
            HandleAction(action);
        }
        int64_t wake_restore_at = g_wake_restore_at_us.load();
        const int64_t wake_now = esp_timer_get_time();
        if (wake_restore_at != 0 && wake_now >= wake_restore_at &&
            g_wake_restore_at_us.compare_exchange_strong(wake_restore_at, 0)) {
            // An Off-originating contact only powers the panel. Keep the idle
            // view in place so waking cannot look like navigation or execute
            // the pre-idle screen transition. A second, separate tap on the
            // awake idle view queues kWakeDisplay and restores the prior view.
            g_model.display_off = false;
            g_model.display_dimmed = true;
            g_model.screen = UiScreen::kIdle;
            g_last_interaction_us.store(wake_now);
            ESP_LOGI(kTag,
                     "WAKE_TOUCH_CONSUMED panel_only=1 second_tap_required=1");
        }
        int64_t input_enable_at = g_wake_input_enable_at_us.load();
        if (input_enable_at != 0 && wake_now >= input_enable_at &&
            g_wake_input_enable_at_us.compare_exchange_strong(
                input_enable_at, 0)) {
            if (Lvgl_lock(pdMS_TO_TICKS(100)) == ESP_OK) {
                if (g_wake_touch_indev != nullptr) {
                    lv_indev_reset(g_wake_touch_indev, nullptr);
                    lv_indev_enable(g_wake_touch_indev, true);
                    g_wake_touch_indev = nullptr;
                }
                Lvgl_unlock();
                ESP_LOGI(kTag, "WAKE_INPUT_READY new_contact_required=1");
            } else {
                g_wake_input_enable_at_us.store(
                    esp_timer_get_time() + kControllerPeriodMs * 1000LL);
            }
        }
        for (std::size_t index = 0; index < g_pending.size(); ++index) {
            ApplyPending(index);
        }
        const int64_t now = esp_timer_get_time();
        if (g_discovery.scanning) {
            const int64_t elapsed = now - g_discovery.started_at_us;
            if (elapsed >= 2000000) {
                g_discovery.scanning = false;
                g_discovery.pass = 2;
            } else if (elapsed >= 1000000) {
                g_discovery.pass = 2;
            }
        }
        const int64_t idle_us = now - g_last_interaction_us.load();
        const DisplayPowerState requested_power =
            ui_core::DisplayPowerStateForIdle(idle_us);
        if (!g_model.display_dimmed &&
            requested_power != DisplayPowerState::kActive) {
            g_model.screen_before_idle = g_model.screen;
            g_model.screen = UiScreen::kIdle;
            g_model.display_dimmed = true;
            if (user_display != nullptr) user_display->Set_Backlight(10);
            ESP_LOGI(kTag, "DISPLAY_DIM idle_ms=%lld",
                     static_cast<long long>(idle_us / 1000));
        }
        if (g_model.display_dimmed && !g_model.display_off &&
            requested_power == DisplayPowerState::kOff &&
            now >= g_next_panel_off_attempt_us) {
            std::lock_guard<std::mutex> lock(g_panel_power_mutex);
            const int64_t command_now = esp_timer_get_time();
            const int64_t command_idle_us =
                command_now - g_last_interaction_us.load();
            if (!g_idle_touch_active.load() &&
                ui_core::DisplayPowerStateForIdle(command_idle_us) ==
                    DisplayPowerState::kOff) {
                const esp_err_t result =
                    user_display == nullptr
                        ? ESP_OK
                        : user_display->SetDisplayEnabled(false);
                if (result == ESP_OK) {
                    g_model.display_off = true;
                    g_panel_off.store(true);
                    ESP_LOGI(kTag,
                             "DISPLAY_OFF idle_ms=%lld touch_irq_active=1",
                             static_cast<long long>(command_idle_us / 1000));
                } else {
                    g_next_panel_off_attempt_us =
                        command_now + 5LL * 1000 * 1000;
                    ESP_LOGE(kTag, "DISPLAY_OFF_FAILED: %s",
                             esp_err_to_name(result));
                }
            }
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
    ClearWidgetReferences();
    g_active_view = ActiveView::kNone;
    g_last_interaction_us.store(esp_timer_get_time());
    g_panel_off.store(false);
    g_idle_touch_active.store(false);
    g_wake_restore_at_us.store(0);
    g_wake_input_enable_at_us.store(0);
    g_wake_touch_indev = nullptr;
    g_next_panel_off_attempt_us = 0;
    if (user_display != nullptr) {
        g_active_brightness = user_display->Get_Brightness();
    }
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
    std::lock_guard<std::mutex> lock(g_telemetry_mutex);
    g_telemetry = snapshot;
}

#if CONFIG_APP_ELECTRA_E2E_TEST
esp_err_t ProductionUi_InjectDevelopmentAction(const UiAction &action)
{
    if (!ui_core::IsValidAction(action)) return ESP_ERR_INVALID_ARG;
    switch (g_actions.Push(action)) {
        case UiActionStatus::kOk: return ESP_OK;
        case UiActionStatus::kFull: return ESP_ERR_TIMEOUT;
        case UiActionStatus::kInvalid: return ESP_ERR_INVALID_ARG;
        case UiActionStatus::kEmpty: return ESP_ERR_INVALID_STATE;
    }
    return ESP_FAIL;
}
#endif
