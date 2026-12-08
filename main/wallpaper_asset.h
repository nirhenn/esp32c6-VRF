#pragma once

#include "lvgl.h"

// The returned descriptor points directly into mapped flash. Drawing it does
// not allocate a full decoded frame in internal RAM.
const lv_image_dsc_t *WallpaperAsset_Get();
