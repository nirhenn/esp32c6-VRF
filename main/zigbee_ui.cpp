#include "zigbee_ui.h"

#include "lvgl.h"

#include "zigbee_probe.h"

namespace {

lv_obj_t *g_status_label = nullptr;
lv_obj_t *g_reset_confirm = nullptr;

const char *StateLabel(ZigbeeProbeState state)
{
    switch (state) {
        case ZigbeeProbeState::kRejoining: return "reconnecting";
        case ZigbeeProbeState::kFactoryNew: return "ready to pair";
        case ZigbeeProbeState::kSteering: return "searching";
        case ZigbeeProbeState::kJoined: return "joined";
        case ZigbeeProbeState::kFailed: return "error";
        default: return "starting";
    }
}

void CloseResetConfirm(lv_event_t *)
{
    if (g_reset_confirm != nullptr) {
        lv_obj_delete(g_reset_confirm);
        g_reset_confirm = nullptr;
    }
}

void OpenResetConfirm(lv_event_t *)
{
    if (g_reset_confirm != nullptr) {
        return;
    }
    g_reset_confirm = lv_obj_create(lv_layer_top());
    lv_obj_set_size(g_reset_confirm, 380, 210);
    lv_obj_center(g_reset_confirm);
    lv_obj_set_flex_flow(g_reset_confirm, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_all(g_reset_confirm, 16, 0);
    lv_obj_set_style_pad_gap(g_reset_confirm, 12, 0);

    lv_obj_t *message = lv_label_create(g_reset_confirm);
    lv_obj_set_width(message, LV_PCT(100));
    lv_label_set_text(message,
                      "Reset Zigbee pairing only?\nThe display will reboot and "
                      "must be added to the hub again.");

    lv_obj_t *actions = lv_obj_create(g_reset_confirm);
    lv_obj_remove_style_all(actions);
    lv_obj_set_size(actions, LV_PCT(100), 48);
    lv_obj_set_flex_flow(actions, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_gap(actions, 10, 0);

    lv_obj_t *cancel = lv_button_create(actions);
    lv_obj_set_flex_grow(cancel, 1);
    lv_obj_t *cancel_label = lv_label_create(cancel);
    lv_label_set_text(cancel_label, "Cancel");
    lv_obj_center(cancel_label);
    lv_obj_add_event_cb(cancel, CloseResetConfirm, LV_EVENT_CLICKED, nullptr);

    lv_obj_t *reset = lv_button_create(actions);
    lv_obj_set_flex_grow(reset, 1);
    lv_obj_set_style_bg_color(reset, lv_palette_main(LV_PALETTE_RED), 0);
    lv_obj_t *reset_label = lv_label_create(reset);
    lv_label_set_text(reset_label, "Reset Zigbee");
    lv_obj_center(reset_label);
    lv_obj_add_event_cb(reset, [](lv_event_t *) {
        ZigbeeProbe_FactoryReset();
    }, LV_EVENT_CLICKED, nullptr);
}

void PollState(lv_timer_t *)
{
    if (g_status_label == nullptr) {
        return;
    }
    const ZigbeeProbeSnapshot snapshot = ZigbeeProbe_GetSnapshot();
    if (snapshot.state == ZigbeeProbeState::kJoined) {
        lv_label_set_text_fmt(g_status_label, "Zigbee %s  ch %u",
                              StateLabel(snapshot.state), snapshot.channel);
    } else {
        lv_label_set_text_fmt(g_status_label, "Zigbee %s",
                              StateLabel(snapshot.state));
    }
}

}  // namespace

void ZigbeeUi_Init()
{
    lv_obj_t *panel = lv_obj_create(lv_layer_top());
    lv_obj_remove_style_all(panel);
    lv_obj_set_size(panel, 250, 42);
    lv_obj_align(panel, LV_ALIGN_TOP_LEFT, 8, 8);
    lv_obj_set_flex_flow(panel, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_gap(panel, 6, 0);

    lv_obj_t *pair = lv_button_create(panel);
    lv_obj_t *pair_label = lv_label_create(pair);
    lv_label_set_text(pair_label, "Pair");
    lv_obj_center(pair_label);
    lv_obj_add_event_cb(pair, [](lv_event_t *) {
        ZigbeeProbe_RequestSteering();
    }, LV_EVENT_CLICKED, nullptr);

    lv_obj_t *reset = lv_button_create(panel);
    lv_obj_t *reset_label = lv_label_create(reset);
    lv_label_set_text(reset_label, "Reset");
    lv_obj_center(reset_label);
    lv_obj_add_event_cb(reset, OpenResetConfirm, LV_EVENT_CLICKED, nullptr);

    g_status_label = lv_label_create(panel);
    lv_obj_set_flex_grow(g_status_label, 1);
    lv_label_set_text(g_status_label, "Zigbee starting");
    lv_timer_create(PollState, 500, nullptr);
}
