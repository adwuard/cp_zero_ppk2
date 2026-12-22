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
#include <cstring>
#include <string>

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
    if (lv_obj_has_flag(obj, LV_OBJ_FLAG_HIDDEN) == !visible) {
        return;
    }
    if (visible) {
        lv_obj_remove_flag(obj, LV_OBJ_FLAG_HIDDEN);
    }
    else {
        lv_obj_add_flag(obj, LV_OBJ_FLAG_HIDDEN);
    }
}

inline bool same_color(lv_color_t a, lv_color_t b) {
    return lv_color_to_u32(a) == lv_color_to_u32(b);
}

inline void set_text(lv_obj_t* obj, const char* text) {
    if (!obj) {
        return;
    }
    const char* next = text ? text : "";
    const char* current = lv_label_get_text(obj);
    if (current && std::strcmp(current, next) == 0) {
        return;
    }
    lv_label_set_text(obj, next);
}

inline void set_text(lv_obj_t* obj, const std::string& text) {
    set_text(obj, text.c_str());
}

inline void set_text_color(lv_obj_t* obj, lv_color_t color) {
    if (!obj || same_color(lv_obj_get_style_text_color(obj, LV_PART_MAIN), color)) {
        return;
    }
    lv_obj_set_style_text_color(obj, color, 0);
}

inline void set_bg_color(lv_obj_t* obj, lv_color_t color) {
    if (!obj || same_color(lv_obj_get_style_bg_color(obj, LV_PART_MAIN), color)) {
        return;
    }
    lv_obj_set_style_bg_color(obj, color, 0);
}

inline void set_bg_opa(lv_obj_t* obj, lv_opa_t opa) {
    if (!obj || lv_obj_get_style_bg_opa(obj, LV_PART_MAIN) == opa) {
        return;
    }
    lv_obj_set_style_bg_opa(obj, opa, 0);
}

inline void set_border_color(lv_obj_t* obj, lv_color_t color) {
    if (!obj || same_color(lv_obj_get_style_border_color(obj, LV_PART_MAIN), color)) {
        return;
    }
    lv_obj_set_style_border_color(obj, color, 0);
}

inline void set_border_opa(lv_obj_t* obj, lv_opa_t opa) {
    if (!obj || lv_obj_get_style_border_opa(obj, LV_PART_MAIN) == opa) {
        return;
    }
    lv_obj_set_style_border_opa(obj, opa, 0);
}

inline void set_shadow_color(lv_obj_t* obj, lv_color_t color) {
    if (!obj || same_color(lv_obj_get_style_shadow_color(obj, LV_PART_MAIN), color)) {
        return;
    }
    lv_obj_set_style_shadow_color(obj, color, 0);
}

inline lv_color_t muted_color(const view::ThemePalette& pal, bool dark) {
    return lv_color_mix(pal.text, pal.surface, dark ? 140 : 120);
}

inline lv_color_t card_color(const view::ThemePalette& pal, bool dark) {
    return dark ? pal.bar : pal.button;
}

inline void style_card(lv_obj_t* obj, const view::ThemePalette& pal, bool dark, int32_t radius = 8) {
    if (lv_obj_get_style_radius(obj, LV_PART_MAIN) != radius) {
        lv_obj_set_style_radius(obj, radius, 0);
    }
    if (lv_obj_get_style_bg_opa(obj, LV_PART_MAIN) != LV_OPA_COVER) {
        lv_obj_set_style_bg_opa(obj, LV_OPA_COVER, 0);
    }
    set_bg_color(obj, card_color(pal, dark));
    if (lv_obj_get_style_border_width(obj, LV_PART_MAIN) != 1) {
        lv_obj_set_style_border_width(obj, 1, 0);
    }
    set_border_color(obj, pal.border);
    if (lv_obj_get_style_pad_top(obj, LV_PART_MAIN) != 0) {
        lv_obj_set_style_pad_all(obj, 0, 0);
    }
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

// Static ellipsis replacement so dynamic labels never use LV_LABEL_LONG_DOT
// (LVGL's dot mode rewrites label->text in place, which races the render thread).
inline std::string ellipsize(const std::string& text, const lv_font_t* font, int32_t max_width) {
    static constexpr const char* kEllipsis = "\xE2\x80\xA6";
    if (!font || max_width <= 0) {
        return text;
    }
    lv_point_t size{};
    lv_text_get_size(&size, text.c_str(), font, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    if (size.x <= max_width) {
        return text;
    }
    lv_point_t ellipsis_size{};
    lv_text_get_size(&ellipsis_size, kEllipsis, font, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    const int32_t budget = max_width - ellipsis_size.x;
    if (budget <= 0) {
        return kEllipsis;
    }
    int32_t width = 0;
    size_t cut = 0;
    size_t i = 0;
    while (i < text.size()) {
        const unsigned char lead = static_cast<unsigned char>(text[i]);
        size_t len = 0;
        uint32_t cp = 0;
        if (lead < 0x80) {
            len = 1;
            cp = lead;
        }
        else if ((lead & 0xE0) == 0xC0) {
            len = 2;
            cp = lead & 0x1F;
        }
        else if ((lead & 0xF0) == 0xE0) {
            len = 3;
            cp = lead & 0x0F;
        }
        else if ((lead & 0xF8) == 0xF0) {
            len = 4;
            cp = lead & 0x07;
        }
        else {
            ++i;
            continue;
        }
        if (i + len > text.size()) {
            break;
        }
        bool valid = true;
        for (size_t k = 1; k < len; ++k) {
            const unsigned char c = static_cast<unsigned char>(text[i + k]);
            if ((c & 0xC0) != 0x80) {
                valid = false;
                break;
            }
            cp = (cp << 6) | (c & 0x3F);
        }
        if (!valid) {
            ++i;
            continue;
        }
        const int32_t glyph_width = lv_font_get_glyph_width(font, cp, 0);
        if (width + glyph_width > budget) {
            break;
        }
        width += glyph_width;
        i += len;
        cut = i;
    }
    return text.substr(0, cut) + kEllipsis;
}

} // namespace screen::ui
