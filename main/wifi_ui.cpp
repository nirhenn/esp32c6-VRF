#include "wifi_ui.h"

#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "lvgl.h"
#include "sdkconfig.h"
#include "wifi_manager.h"

namespace {

lv_obj_t *g_wifi_button_label = nullptr;
lv_obj_t *g_setup_panel = nullptr;
lv_obj_t *g_status_label = nullptr;
lv_obj_t *g_network_list = nullptr;
lv_obj_t *g_password_panel = nullptr;
lv_obj_t *g_password_textarea = nullptr;
WifiNetwork g_selected_network{"", 0, WIFI_AUTH_OPEN};
std::vector<WifiNetwork> g_visible_networks;
uint32_t g_last_scan_generation = UINT32_MAX;

void SecureClear(char *value, size_t length)
{
    volatile char *cursor = value;
    while (length-- > 0) {
        *cursor++ = '\0';
    }
}

const char *AuthModeLabel(wifi_auth_mode_t mode)
{
    switch (mode) {
        case WIFI_AUTH_OPEN: return "open";
        case WIFI_AUTH_OWE: return "enhanced open";
        case WIFI_AUTH_WPA3_PSK: return "WPA3";
        case WIFI_AUTH_WPA2_WPA3_PSK: return "WPA2/WPA3";
        case WIFI_AUTH_WPA2_PSK: return "WPA2";
        default: return "secured";
    }
}

void ClosePasswordPanel()
{
    if (g_password_textarea != nullptr) {
        const char *password = lv_textarea_get_text(g_password_textarea);
        if (password != nullptr) {
            SecureClear(const_cast<char *>(password), std::strlen(password));
        }
        lv_textarea_set_text(g_password_textarea, "");
    }
    if (g_password_panel != nullptr) {
        lv_obj_delete(g_password_panel);
        g_password_panel = nullptr;
        g_password_textarea = nullptr;
    }
}

void CloseSetupPanel(lv_event_t *)
{
    ClosePasswordPanel();
    if (g_setup_panel != nullptr) {
        lv_obj_delete(g_setup_panel);
        g_setup_panel = nullptr;
        g_status_label = nullptr;
        g_network_list = nullptr;
    }
}

void RefreshNetworkList(const WifiSnapshot &snapshot)
{
    if (g_network_list == nullptr) {
        return;
    }

    lv_obj_clean(g_network_list);
    g_visible_networks.clear();
    g_visible_networks.reserve(snapshot.networks.size());
    for (const auto &network : snapshot.networks) {
        g_visible_networks.push_back(network);
    }

    for (size_t index = 0; index < snapshot.networks.size(); ++index) {
        const auto &network = snapshot.networks[index];
        char description[96];
        std::snprintf(description, sizeof(description), "%s  %s  %d dBm",
                      network.ssid.c_str(), AuthModeLabel(network.auth_mode),
                      network.rssi);
        lv_obj_t *button = lv_list_add_button(g_network_list, LV_SYMBOL_WIFI,
                                               description);
        lv_obj_add_event_cb(
            button,
            [](lv_event_t *event) {
                const auto *network = static_cast<const WifiNetwork *>(
                    lv_event_get_user_data(event));
                if (network == nullptr) {
                    return;
                }
                g_selected_network = *network;

                ClosePasswordPanel();
                g_password_panel = lv_obj_create(g_setup_panel);
                lv_obj_set_size(g_password_panel, LV_PCT(100), LV_PCT(100));
                lv_obj_center(g_password_panel);
                lv_obj_set_flex_flow(g_password_panel, LV_FLEX_FLOW_COLUMN);
                lv_obj_set_style_pad_all(g_password_panel, 12, 0);
                lv_obj_set_style_pad_gap(g_password_panel, 8, 0);

                lv_obj_t *title = lv_label_create(g_password_panel);
                lv_label_set_text_fmt(title, "Connect to %s",
                                      g_selected_network.ssid.c_str());

                g_password_textarea = lv_textarea_create(g_password_panel);
                lv_obj_set_width(g_password_textarea, LV_PCT(100));
                lv_textarea_set_one_line(g_password_textarea, true);
                lv_textarea_set_password_mode(g_password_textarea, true);
                lv_textarea_set_placeholder_text(g_password_textarea,
                    g_selected_network.auth_mode == WIFI_AUTH_OPEN ||
                            g_selected_network.auth_mode == WIFI_AUTH_OWE
                        ? "No password required"
                        : "Wi-Fi password");

                lv_obj_t *actions = lv_obj_create(g_password_panel);
                lv_obj_remove_style_all(actions);
                lv_obj_set_size(actions, LV_PCT(100), 46);
                lv_obj_set_flex_flow(actions, LV_FLEX_FLOW_ROW);
                lv_obj_set_style_pad_gap(actions, 8, 0);

                lv_obj_t *connect = lv_button_create(actions);
                lv_obj_set_flex_grow(connect, 1);
                lv_obj_t *connect_label = lv_label_create(connect);
                lv_label_set_text(connect_label, "Connect");
                lv_obj_center(connect_label);
                lv_obj_add_event_cb(
                    connect,
                    [](lv_event_t *) {
                        std::string password =
                            lv_textarea_get_text(g_password_textarea);
                        WifiManager::Instance().Connect(
                            g_selected_network, password);
                        SecureClear(password.data(), password.size());
                        ClosePasswordPanel();
                    },
                    LV_EVENT_CLICKED, nullptr);

                lv_obj_t *cancel = lv_button_create(actions);
                lv_obj_set_flex_grow(cancel, 1);
                lv_obj_t *cancel_label = lv_label_create(cancel);
                lv_label_set_text(cancel_label, "Cancel");
                lv_obj_center(cancel_label);
                lv_obj_add_event_cb(cancel, [](lv_event_t *) {
                    ClosePasswordPanel();
                }, LV_EVENT_CLICKED, nullptr);

                lv_obj_t *keyboard = lv_keyboard_create(g_password_panel);
                lv_obj_set_width(keyboard, LV_PCT(100));
                lv_obj_set_flex_grow(keyboard, 1);
                lv_keyboard_set_textarea(keyboard, g_password_textarea);
            },
            LV_EVENT_CLICKED,
            &g_visible_networks[index]);
    }

    if (snapshot.networks.empty() && !snapshot.scanning) {
        lv_list_add_text(g_network_list, snapshot.message.c_str());
    }
}

void OpenSetupPanel(lv_event_t *)
{
    if (g_setup_panel != nullptr) {
        return;
    }

    g_setup_panel = lv_obj_create(lv_layer_top());
    lv_obj_set_size(g_setup_panel, LV_PCT(100), LV_PCT(100));
    lv_obj_center(g_setup_panel);
    lv_obj_set_flex_flow(g_setup_panel, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_all(g_setup_panel, 12, 0);
    lv_obj_set_style_pad_gap(g_setup_panel, 8, 0);

    lv_obj_t *header = lv_obj_create(g_setup_panel);
    lv_obj_remove_style_all(header);
    lv_obj_set_size(header, LV_PCT(100), 42);
    lv_obj_set_flex_flow(header, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(header, LV_FLEX_ALIGN_SPACE_BETWEEN,
                          LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    lv_obj_t *title = lv_label_create(header);
    lv_label_set_text(title, "Wi-Fi setup");

    lv_obj_t *close = lv_button_create(header);
    lv_obj_t *close_label = lv_label_create(close);
    lv_label_set_text(close_label, LV_SYMBOL_CLOSE);
    lv_obj_center(close_label);
    lv_obj_add_event_cb(close, CloseSetupPanel, LV_EVENT_CLICKED, nullptr);

    g_status_label = lv_label_create(g_setup_panel);
    lv_obj_set_width(g_status_label, LV_PCT(100));
    lv_label_set_long_mode(g_status_label, LV_LABEL_LONG_MODE_SCROLL_CIRCULAR);

    lv_obj_t *actions = lv_obj_create(g_setup_panel);
    lv_obj_remove_style_all(actions);
    lv_obj_set_size(actions, LV_PCT(100), 44);
    lv_obj_set_flex_flow(actions, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_gap(actions, 8, 0);

    lv_obj_t *scan = lv_button_create(actions);
    lv_obj_set_flex_grow(scan, 1);
    lv_obj_t *scan_label = lv_label_create(scan);
    lv_label_set_text(scan_label, "Scan");
    lv_obj_center(scan_label);
    lv_obj_add_event_cb(scan, [](lv_event_t *) {
        WifiManager::Instance().Scan();
    }, LV_EVENT_CLICKED, nullptr);

#if !CONFIG_APP_PROFILE_ZIGBEE_MATTER
    lv_obj_t *forget = lv_button_create(actions);
    lv_obj_set_flex_grow(forget, 1);
    lv_obj_t *forget_label = lv_label_create(forget);
    lv_label_set_text(forget_label, "Forget");
    lv_obj_center(forget_label);
    lv_obj_add_event_cb(forget, [](lv_event_t *) {
        WifiManager::Instance().ForgetNetwork();
    }, LV_EVENT_CLICKED, nullptr);
#endif

    g_network_list = lv_list_create(g_setup_panel);
    lv_obj_set_width(g_network_list, LV_PCT(100));
    lv_obj_set_flex_grow(g_network_list, 1);

    const WifiSnapshot snapshot = WifiManager::Instance().GetSnapshot();
    lv_label_set_text(g_status_label, snapshot.message.c_str());
    RefreshNetworkList(snapshot);
    g_last_scan_generation = snapshot.scan_generation;
    WifiManager::Instance().Scan();
}

void PollWifiState(lv_timer_t *)
{
    const WifiSnapshot snapshot = WifiManager::Instance().GetSnapshot();

    if (g_wifi_button_label != nullptr) {
        switch (snapshot.state) {
            case WifiConnectionState::kConnected:
                lv_label_set_text(g_wifi_button_label, LV_SYMBOL_WIFI " OK");
                break;
            case WifiConnectionState::kConnecting:
                lv_label_set_text(g_wifi_button_label, LV_SYMBOL_WIFI " ...");
                break;
            case WifiConnectionState::kFailed:
                lv_label_set_text(g_wifi_button_label, LV_SYMBOL_WARNING " Wi-Fi");
                break;
            default:
                lv_label_set_text(g_wifi_button_label, LV_SYMBOL_WIFI " Setup");
                break;
        }
    }

    if (g_status_label != nullptr) {
        lv_label_set_text(g_status_label, snapshot.message.c_str());
    }
    if (g_network_list != nullptr &&
        snapshot.scan_generation != g_last_scan_generation) {
        g_last_scan_generation = snapshot.scan_generation;
        RefreshNetworkList(snapshot);
    }
}

}  // namespace

void WifiUi_Init(bool open_setup_on_start)
{
    lv_obj_t *button = lv_button_create(lv_layer_top());
    lv_obj_align(button, LV_ALIGN_TOP_RIGHT, -8, 8);
    g_wifi_button_label = lv_label_create(button);
    lv_label_set_text(g_wifi_button_label, LV_SYMBOL_WIFI " Setup");
    lv_obj_center(g_wifi_button_label);
    lv_obj_add_event_cb(button, OpenSetupPanel, LV_EVENT_CLICKED, nullptr);

    lv_timer_create(PollWifiState, 500, nullptr);
    if (open_setup_on_start) {
        OpenSetupPanel(nullptr);
    }
}
