#include "production_ui.h"

#include <cstdio>

#include "lvgl.h"

namespace {

lv_obj_t *g_telemetry_label = nullptr;

lv_obj_t *CreateStatusRow(lv_obj_t *parent, const char *name, const char *status)
{
    lv_obj_t *row = lv_obj_create(parent);
    lv_obj_remove_style_all(row);
    lv_obj_set_width(row, LV_PCT(100));
    lv_obj_set_height(row, 34);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_SPACE_BETWEEN,
                          LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    lv_obj_t *name_label = lv_label_create(row);
    lv_label_set_text(name_label, name);
    lv_obj_t *status_label = lv_label_create(row);
    lv_label_set_text(status_label, status);
    lv_obj_set_style_text_color(status_label, lv_palette_main(LV_PALETTE_BLUE), 0);
    return row;
}

}  // namespace

void ProductionUi_Init(const char *build_profile)
{
    lv_obj_t *screen = lv_screen_active();
    lv_obj_set_style_bg_color(screen, lv_color_hex(0x080B12), 0);
    lv_obj_set_style_bg_opa(screen, LV_OPA_COVER, 0);
    lv_obj_set_style_text_color(screen, lv_color_hex(0xEEF3FF), 0);

    lv_obj_t *content = lv_obj_create(screen);
    lv_obj_remove_style_all(content);
    lv_obj_set_size(content, 440, 440);
    lv_obj_align(content, LV_ALIGN_BOTTOM_MID, 0, -12);
    lv_obj_set_flex_flow(content, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_all(content, 16, 0);
    lv_obj_set_style_pad_gap(content, 8, 0);

    lv_obj_t *title = lv_label_create(content);
    lv_label_set_text(title, "VRF Bridge");
    lv_obj_set_style_text_font(title, &lv_font_montserrat_16, 0);

    lv_obj_t *profile = lv_label_create(content);
    lv_label_set_text_fmt(profile, "%s  |  Phase 1 foundation", build_profile);
    lv_obj_set_style_text_color(profile, lv_color_hex(0x8EA2C9), 0);

    CreateStatusRow(content, "Display + touch", "ready");
    CreateStatusRow(content, "Wi-Fi", "setup available");
    CreateStatusRow(content, "CCM discovery", "planned");
    CreateStatusRow(content, "Zigbee", "planned");
    CreateStatusRow(content, "Native ecosystem", "planned");

    g_telemetry_label = lv_label_create(content);
    lv_obj_set_width(g_telemetry_label, LV_PCT(100));
    lv_label_set_text(g_telemetry_label, "Resource telemetry starting...");
    lv_obj_set_style_text_color(g_telemetry_label, lv_color_hex(0x8EA2C9), 0);
}

void ProductionUi_UpdateTelemetry(const SystemTelemetrySnapshot &snapshot)
{
    if (g_telemetry_label == nullptr) {
        return;
    }
    lv_label_set_text_fmt(
        g_telemetry_label,
        "Heap %u KiB  min %u KiB  largest %u KiB\n"
        "Telemetry stack %lu B  watchdog %s",
        static_cast<unsigned>(snapshot.free_heap_bytes / 1024),
        static_cast<unsigned>(snapshot.minimum_free_heap_bytes / 1024),
        static_cast<unsigned>(snapshot.largest_internal_block_bytes / 1024),
        static_cast<unsigned long>(snapshot.telemetry_stack_high_water_bytes),
        snapshot.task_watchdog_healthy ? "OK" : "unavailable");
}
