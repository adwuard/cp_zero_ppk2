/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include "asset_manager.h"
#include "lvgl.h"
#include "theme.h"

#include <cstdint>

namespace screen::ui {

inline lv_obj_t* box(lv_obj_t* parent, int32_t x, int32_t y, int32_t w, int32_t h) {
    lv_obj_t* obj = lv_obj_create(parent);
    lv_obj_remove_style_all(obj);
    lv_obj_set_pos(obj, x, y);
    lv_obj_set_size(obj, w, h);
    lv_obj_clear_flag(obj, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_clear_flag(obj, LV_OBJ_FLAG_CLICKABLE);
    return obj;
}

inline lv_obj_t* label(lv_obj_t* parent, const lv_font_t* font, const char* text = "") {
    lv_obj_t* obj = lv_label_create(parent);
    if (font) {
        lv_obj_set_style_text_font(obj, font, 0);
    }
    lv_label_set_text(obj, text ? text : "");
    return obj;
}

inline const lv_font_t* bold_font(app::AssetManager& assets, int32_t size) {
    return assets.load_standard_font(size);
}

inline const lv_font_t* regular_font(app::AssetManager& assets, int32_t size) {
    return assets.load_standard_font(size, app::StandardFontWeight::Regular);
}

inline void show(lv_obj_t* obj, bool visible) {
    if (!obj) {
        return;
    }
    if (visible) {
        lv_obj_remove_flag(obj, LV_OBJ_FLAG_HIDDEN);
    }
    else {
        lv_obj_add_flag(obj, LV_OBJ_FLAG_HIDDEN);
    }
}

inline lv_color_t muted_color(const view::ThemePalette& pal, bool dark) {
    return lv_color_mix(pal.text, pal.surface, dark ? 140 : 120);
}

inline lv_color_t card_color(const view::ThemePalette& pal, bool dark) {
    return dark ? pal.bar : pal.button;
}

inline void style_card(lv_obj_t* obj, const view::ThemePalette& pal, bool dark, int32_t radius = 8) {
    lv_obj_set_style_radius(obj, radius, 0);
    lv_obj_set_style_bg_opa(obj, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(obj, card_color(pal, dark), 0);
    lv_obj_set_style_border_width(obj, 1, 0);
    lv_obj_set_style_border_color(obj, pal.border, 0);
    lv_obj_set_style_pad_all(obj, 0, 0);
}

inline lv_obj_t* chip(lv_obj_t* parent,
                      const lv_font_t* font,
                      const char* text,
                      lv_color_t bg,
                      lv_opa_t opa,
                      lv_color_t fg) {
    lv_obj_t* obj = lv_label_create(parent);
    if (font) {
        lv_obj_set_style_text_font(obj, font, 0);
    }
    lv_label_set_text(obj, text ? text : "");
    lv_obj_set_style_radius(obj, 3, 0);
    lv_obj_set_style_bg_opa(obj, opa, 0);
    lv_obj_set_style_bg_color(obj, bg, 0);
    lv_obj_set_style_text_color(obj, fg, 0);
    lv_obj_set_style_pad_hor(obj, 5, 0);
    lv_obj_set_style_pad_ver(obj, 1, 0);
    return obj;
}

} // namespace screen::ui
