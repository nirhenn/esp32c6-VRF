#include "wallpaper_asset.h"

#include <cstddef>
#include <cstdint>

extern const uint8_t g_wallpaper_rgb565_start[]
    asm("_binary_wallpaper_sunset_rgb565_start");
extern const uint8_t g_wallpaper_rgb565_end[]
    asm("_binary_wallpaper_sunset_rgb565_end");

const lv_image_dsc_t *WallpaperAsset_Get()
{
    static const lv_image_dsc_t descriptor{
        .header = {
            .magic = LV_IMAGE_HEADER_MAGIC,
            .cf = LV_COLOR_FORMAT_RGB565,
            .flags = 0,
            .w = 480,
            .h = 480,
            .stride = 480 * 2,
            .reserved_2 = 0,
        },
        .data_size = 480 * 480 * 2,
        .data = g_wallpaper_rgb565_start,
        .reserved = nullptr,
        .reserved_2 = nullptr,
    };
    return g_wallpaper_rgb565_end - g_wallpaper_rgb565_start ==
                   static_cast<std::ptrdiff_t>(descriptor.data_size)
               ? &descriptor
               : nullptr;
}
