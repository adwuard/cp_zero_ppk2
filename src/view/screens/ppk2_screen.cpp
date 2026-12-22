/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "ppk2_screen.h"

#include "bindings.h"
#include "i18n.h"
#include "screen_helpers.h"
#include "ui_const.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

using namespace view;

namespace screen {
namespace {

uint32_t rgb_of(lv_color_t color) {
    return static_cast<uint32_t>(lv_color_to_u32(color) & 0xFFFFFFU);
}

uint32_t argb_of(uint32_t rgb) {
    return 0xFF000000U | (rgb & 0xFFFFFFU);
}

uint32_t mix_rgb(uint32_t a, uint32_t b, double t) {
    const double k = std::clamp(t, 0.0, 1.0);
    auto channel = [&](int shift) {
        const double ca = static_cast<double>((a >> shift) & 0xFFU);
        const double cb = static_cast<double>((b >> shift) & 0xFFU);
        return static_cast<uint32_t>(std::lround(ca + (cb - ca) * k));
    };
    return (channel(16) << 16) | (channel(8) << 8) | channel(0);
}

uint32_t mix_hash(uint32_t hash, uint32_t value) {
    hash ^= value;
    return hash * 16777619U;
}

uint32_t hash_float(uint32_t hash, float value) {
    uint32_t bits = 0;
    std::memcpy(&bits, &value, sizeof(bits));
    return mix_hash(hash, bits);
}

uint32_t hash_size(uint32_t hash, std::size_t value) {
    const uint64_t wide = static_cast<uint64_t>(value);
    return mix_hash(mix_hash(hash, static_cast<uint32_t>(wide & 0xFFFFFFFFULL)),
                    static_cast<uint32_t>((wide >> 32) & 0xFFFFFFFFULL));
}

void put_pixel(std::vector<uint32_t>& buf, int w, int h, int x, int y, uint32_t rgb) {
    if (x < 0 || y < 0 || x >= w || y >= h) {
        return;
    }
    buf[static_cast<std::size_t>(y * w + x)] = argb_of(rgb);
}

void fill_rect(std::vector<uint32_t>& buf,
               int w,
               int h,
               int x0,
               int y0,
               int x1,
               int y1,
               uint32_t rgb) {
    if (x0 > x1) {
        std::swap(x0, x1);
    }
    if (y0 > y1) {
        std::swap(y0, y1);
    }
    x0 = std::max(0, x0);
    y0 = std::max(0, y0);
    x1 = std::min(w - 1, x1);
    y1 = std::min(h - 1, y1);
    if (x0 > x1 || y0 > y1) {
        return;
    }
    const uint32_t packed = argb_of(rgb);
    for (int y = y0; y <= y1; ++y) {
        uint32_t* row = buf.data() + static_cast<std::size_t>(y * w);
        for (int x = x0; x <= x1; ++x) {
            row[x] = packed;
        }
    }
}

void draw_line(std::vector<uint32_t>& buf,
               int w,
               int h,
               int x0,
               int y0,
               int x1,
               int y1,
               uint32_t rgb) {
    int dx = std::abs(x1 - x0);
    int sx = x0 < x1 ? 1 : -1;
    int dy = -std::abs(y1 - y0);
    int sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    for (int guard = 0; guard < 2048; ++guard) {
        put_pixel(buf, w, h, x0, y0, rgb);
        if (x0 == x1 && y0 == y1) {
            break;
        }
        const int e2 = 2 * err;
        if (e2 >= dy) {
            err += dy;
            x0 += sx;
        }
        if (e2 <= dx) {
            err += dx;
            y0 += sy;
        }
    }
}

const uint8_t kTinyDigits[8][5] = {
    {0b111, 0b101, 0b101, 0b101, 0b111},
    {0b010, 0b110, 0b010, 0b010, 0b111},
    {0b111, 0b001, 0b111, 0b100, 0b111},
    {0b111, 0b001, 0b111, 0b001, 0b111},
    {0b101, 0b101, 0b111, 0b001, 0b001},
    {0b111, 0b100, 0b111, 0b001, 0b111},
    {0b111, 0b100, 0b111, 0b101, 0b111},
    {0b111, 0b001, 0b010, 0b010, 0b010},
};

void draw_tiny_digit(std::vector<uint32_t>& buf,
                     int w,
                     int h,
                     int x,
                     int y,
                     int digit,
                     uint32_t rgb) {
    if (digit < 0 || digit > 7) {
        return;
    }
    for (int row = 0; row < 5; ++row) {
        const uint8_t bits = kTinyDigits[digit][row];
        for (int col = 0; col < 3; ++col) {
            if ((bits >> (2 - col)) & 0x01U) {
                put_pixel(buf, w, h, x + col, y + row, rgb);
            }
        }
    }
}

std::string format_current(double ua) {
    char buf[40];
    const double a = std::abs(ua);
    if (a >= 1e6) {
        std::snprintf(buf, sizeof(buf), "%.2f A", ua / 1e6);
    }
    else if (a >= 1000.0) {
        std::snprintf(buf, sizeof(buf), "%.2f mA", ua / 1000.0);
    }
    else if (a >= 1.0) {
        std::snprintf(buf, sizeof(buf), "%.2f \xC2\xB5" "A", ua);
    }
    else if (a >= 1e-4) {
        std::snprintf(buf, sizeof(buf), "%.1f nA", ua * 1000.0);
    }
    else {
        std::snprintf(buf, sizeof(buf), "0.00 \xC2\xB5" "A");
    }
    return buf;
}

std::string format_charge(double uah) {
    char buf[40];
    const double a = std::abs(uah);
    if (a >= 1000.0) {
        std::snprintf(buf, sizeof(buf), "%.2f mAh", uah / 1000.0);
    }
    else if (a >= 1.0) {
        std::snprintf(buf, sizeof(buf), "%.2f \xC2\xB5" "Ah", uah);
    }
    else if (a >= 1e-3) {
        std::snprintf(buf, sizeof(buf), "%.1f nAh", uah * 1000.0);
    }
    else {
        std::snprintf(buf, sizeof(buf), "0.00 \xC2\xB5" "Ah");
    }
    return buf;
}

std::string format_duration(double seconds) {
    char buf[40];
    if (seconds < 0.0) {
        seconds = 0.0;
    }
    if (seconds < 60.0) {
        std::snprintf(buf, sizeof(buf), "%.1f s", seconds);
    }
    else if (seconds < 3600.0) {
        const int minutes = static_cast<int>(seconds / 60.0);
        const double rest = seconds - minutes * 60.0;
        std::snprintf(buf, sizeof(buf), "%d:%04.1f", minutes, rest);
    }
    else {
        const int total = static_cast<int>(seconds);
        std::snprintf(buf, sizeof(buf), "%d:%02d:%02d", total / 3600, (total / 60) % 60,
                      total % 60);
    }
    return buf;
}

std::string format_duration_row(double seconds) {
    char buf[40];
    if (seconds < 0.0) {
        seconds = 0.0;
    }
    if (seconds < 60.0) {
        std::snprintf(buf, sizeof(buf), "%.1fs", seconds);
    }
    else if (seconds < 3600.0) {
        const int total = static_cast<int>(seconds);
        std::snprintf(buf, sizeof(buf), "%dm%02ds", total / 60, total % 60);
    }
    else {
        const int total = static_cast<int>(seconds);
        std::snprintf(buf, sizeof(buf), "%dh%02dm", total / 3600, (total / 60) % 60);
    }
    return buf;
}

std::string format_size(uint64_t bytes) {
    char buf[40];
    if (bytes >= 1024ULL * 1024ULL * 1024ULL) {
        std::snprintf(buf, sizeof(buf), "%.1f GB",
                      static_cast<double>(bytes) / (1024.0 * 1024.0 * 1024.0));
    }
    else if (bytes >= 1024ULL * 1024ULL) {
        std::snprintf(buf, sizeof(buf), "%.1f MB",
                      static_cast<double>(bytes) / (1024.0 * 1024.0));
    }
    else if (bytes >= 1024ULL) {
        std::snprintf(buf, sizeof(buf), "%.0f KB", static_cast<double>(bytes) / 1024.0);
    }
    else {
        std::snprintf(buf, sizeof(buf), "%u B", static_cast<unsigned>(bytes));
    }
    return buf;
}

std::string format_size_compact(uint64_t bytes) {
    char buf[40];
    if (bytes >= 1024ULL * 1024ULL * 1024ULL) {
        std::snprintf(buf, sizeof(buf), "%.1fGB",
                      static_cast<double>(bytes) / (1024.0 * 1024.0 * 1024.0));
    }
    else if (bytes >= 1024ULL * 1024ULL) {
        std::snprintf(buf, sizeof(buf), "%.1fMB",
                      static_cast<double>(bytes) / (1024.0 * 1024.0));
    }
    else if (bytes >= 1024ULL) {
        std::snprintf(buf, sizeof(buf), "%.0fKB", static_cast<double>(bytes) / 1024.0);
    }
    else {
        std::snprintf(buf, sizeof(buf), "%uB", static_cast<unsigned>(bytes));
    }
    return buf;
}

std::string format_volts(int mv) {
    char buf[24];
    std::snprintf(buf, sizeof(buf), "%.2f V", static_cast<double>(mv) / 1000.0);
    return buf;
}

std::string format_volts_compact(int mv) {
    char buf[24];
    std::snprintf(buf, sizeof(buf), "%.2fV", static_cast<double>(mv) / 1000.0);
    return buf;
}

void compute_chart_window(std::size_t total,
                          int zoom,
                          int pan,
                          std::size_t& start,
                          std::size_t& end) {
    start = 0;
    end = total;
    if (total == 0) {
        return;
    }
    const int z = std::clamp(zoom, 0, 5);
    const uint64_t denom = 1ULL << z;
    std::size_t window =
        static_cast<std::size_t>((static_cast<uint64_t>(total) + denom - 1) / denom);
    window = std::max<std::size_t>(window, 1);
    window = std::min(window, total);
    if (total > window) {
        const uint64_t slack = static_cast<uint64_t>(total - window);
        const int p = std::clamp(pan, 0, 1000);
        start = static_cast<std::size_t>(slack * static_cast<uint64_t>(p) / 1000ULL);
    }
    end = std::min(total, start + window);
}

// Max points visited per pixel column when the chart window is denser than the plot width.
// Keeps a chart redraw bounded (~10k point reads) regardless of buffer size (240k live /
// 600k loaded log points); sparse columns are drawn exactly.
constexpr std::size_t kChartColSampleBudget = 32;

} // namespace

Ppk2Screen::Ppk2Screen(viewmodel::BaseViewModel& view_model, app::AssetManager& assets)
    : BaseScreen(view_model, assets) {
    init();
}

Ppk2Screen::~Ppk2Screen() = default;

void Ppk2Screen::build_content(lv_obj_t* content) {
    auto& assets = this->assets();

    value_font_ = ui::bold_font(assets, 22);
    title_font_ = ui::bold_font(assets, 12);
    body_font_ = ui::bold_font(assets, 11);
    small_font_ = ui::regular_font(assets, 10);
    small_bold_font_ = ui::bold_font(assets, 10);
    icon_font_ = assets.load_font("Phosphor-Fill.ttf", 22);
    eye_font_ = assets.load_font("Phosphor-Fill.ttf", 12);

    // Top status strip
    status_dot_ = ui::box(content, 6, 6, 6, 6);
    lv_obj_set_style_radius(status_dot_, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_opa(status_dot_, LV_OPA_COVER, 0);

    status_label_ = ui::label(content, small_bold_font_, "");
    lv_label_set_long_mode(status_label_, LV_LABEL_LONG_CLIP);
    lv_obj_set_size(status_label_, 134, 14);
    lv_obj_set_pos(status_label_, 16, 2);

    chips_box_ = ui::box(content, 154, 2, 162, 14);
    lv_obj_set_flex_flow(chips_box_, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(chips_box_, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(chips_box_, 3, 0);

    auto make_chip = [&](const char* text) {
        lv_obj_t* chip = ui::chip(chips_box_, small_bold_font_, text, lv_color_black(),
                                  LV_OPA_TRANSP, lv_color_white());
        lv_obj_set_style_pad_hor(chip, 3, 0);
        lv_obj_set_style_pad_ver(chip, 0, 0);
        return chip;
    };
    mode_chip_ = make_chip("SMU");
    vdd_chip_ = make_chip("3.30V");
    rate_chip_ = make_chip("1kS/s");
    store_chip_ = make_chip("APP");

    // Simple mode
    hero_card_ = ui::box(content, 4, 20, 312, 56);
    big_value_ = ui::label(hero_card_, value_font_, "--");
    lv_label_set_long_mode(big_value_, LV_LABEL_LONG_CLIP);
    lv_obj_set_size(big_value_, 186, 30);
    lv_obj_set_pos(big_value_, 10, 5);

    live_caption_ = ui::label(hero_card_, small_font_, "");
    lv_label_set_long_mode(live_caption_, LV_LABEL_LONG_CLIP);
    lv_obj_set_size(live_caption_, 186, 14);
    lv_obj_set_pos(live_caption_, 12, 37);

    spark_buf_.assign(static_cast<std::size_t>(kSparkW * kSparkH), 0);
    spark_canvas_ = lv_canvas_create(hero_card_);
    lv_canvas_set_buffer(spark_canvas_, spark_buf_.data(), kSparkW, kSparkH,
                         LV_COLOR_FORMAT_XRGB8888);
    lv_obj_set_pos(spark_canvas_, 202, 8);
    lv_obj_clear_flag(spark_canvas_, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_clear_flag(spark_canvas_, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_pad_all(spark_canvas_, 0, 0);
    lv_obj_set_style_border_width(spark_canvas_, 0, 0);
    lv_obj_set_style_radius(spark_canvas_, 0, 0);

    for (int i = 0; i < kStatCount; ++i) {
        stat_cards_[i] = ui::box(content, 4 + i * 79, 79, 75, 28);
        stat_caption_[i] = ui::label(stat_cards_[i], small_font_, "");
        lv_obj_set_pos(stat_caption_[i], 5, 1);
        stat_value_[i] = ui::label(stat_cards_[i], body_font_, "--");
        lv_label_set_long_mode(stat_value_[i], LV_LABEL_LONG_CLIP);
        lv_obj_set_size(stat_value_[i], 67, 14);
        lv_obj_set_pos(stat_value_[i], 5, 12);
    }

    logic_card_ = ui::box(content, 4, 110, 312, 17);
    for (int i = 0; i < kLogicCount; ++i) {
        lv_obj_t* pill = lv_label_create(logic_card_);
        lv_obj_remove_style_all(pill);
        lv_obj_set_pos(pill, 3 + i * 38, 1);
        lv_obj_set_size(pill, 36, 15);
        lv_obj_set_style_radius(pill, 3, 0);
        if (small_bold_font_) {
            lv_obj_set_style_text_font(pill, small_bold_font_, 0);
        }
        lv_obj_set_style_text_align(pill, LV_TEXT_ALIGN_CENTER, 0);
        lv_label_set_text(pill, "D0 0");
        logic_pills_[i] = pill;
    }

    // Chart mode
    chart_card_ = ui::box(content, 4, 20, 312, 94);
    chart_buf_.assign(static_cast<std::size_t>(kChartW * kChartH), 0);
    chart_canvas_ = lv_canvas_create(chart_card_);
    lv_canvas_set_buffer(chart_canvas_, chart_buf_.data(), kChartW, kChartH,
                         LV_COLOR_FORMAT_XRGB8888);
    lv_obj_set_pos(chart_canvas_, 3, 3);
    lv_obj_clear_flag(chart_canvas_, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_clear_flag(chart_canvas_, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_pad_all(chart_canvas_, 0, 0);
    lv_obj_set_style_border_width(chart_canvas_, 0, 0);
    lv_obj_set_style_radius(chart_canvas_, 0, 0);

    chart_max_label_ = ui::label(chart_card_, small_font_, "");
    lv_obj_set_style_radius(chart_max_label_, 2, 0);
    lv_obj_set_style_pad_hor(chart_max_label_, 3, 0);
    lv_obj_set_pos(chart_max_label_, 5, 4);

    chart_min_label_ = ui::label(chart_card_, small_font_, "");
    lv_obj_set_style_radius(chart_min_label_, 2, 0);
    lv_obj_set_style_pad_hor(chart_min_label_, 3, 0);
    lv_obj_set_pos(chart_min_label_, 5, 40);

    chart_info_label_ = ui::label(chart_card_, small_font_, "");
    lv_label_set_long_mode(chart_info_label_, LV_LABEL_LONG_CLIP);
    lv_obj_set_size(chart_info_label_, 160, 13);
    lv_obj_set_style_text_align(chart_info_label_, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_set_style_radius(chart_info_label_, 2, 0);
    lv_obj_set_style_pad_hor(chart_info_label_, 3, 0);
    lv_obj_align(chart_info_label_, LV_ALIGN_TOP_RIGHT, -5, 4);

    footer_ = ui::label(content, small_font_, "");
    lv_label_set_long_mode(footer_, LV_LABEL_LONG_CLIP);
    lv_obj_set_size(footer_, 320, 12);
    lv_obj_set_style_text_align(footer_, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(footer_, 0, 115);

    // Empty / disconnected state overlay card
    empty_box_ = ui::box(content, 4, 20, 312, 94);
    empty_icon_ = ui::label(empty_box_, icon_font_, ICON_PLUG);
    lv_obj_align(empty_icon_, LV_ALIGN_TOP_MID, 0, 9);
    empty_title_ = ui::label(empty_box_, title_font_, "");
    lv_label_set_long_mode(empty_title_, LV_LABEL_LONG_CLIP);
    lv_obj_set_width(empty_title_, 288);
    lv_obj_set_style_text_align(empty_title_, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(empty_title_, LV_ALIGN_TOP_MID, 0, 36);
    empty_hint_ = ui::label(empty_box_, small_font_, "");
    lv_label_set_long_mode(empty_hint_, LV_LABEL_LONG_CLIP);
    lv_obj_set_width(empty_hint_, 296);
    lv_obj_set_style_text_align(empty_hint_, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(empty_hint_, LV_ALIGN_TOP_MID, 0, 58);

    // Overlay layer
    overlay_ = lv_obj_create(content);
    lv_obj_remove_style_all(overlay_);
    lv_obj_set_pos(overlay_, 0, 0);
    lv_obj_set_size(overlay_, 320, 128);
    lv_obj_set_style_bg_color(overlay_, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(overlay_, LV_OPA_40, 0);
    lv_obj_clear_flag(overlay_, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(overlay_, LV_OBJ_FLAG_CLICKABLE);

    panel_ = lv_obj_create(overlay_);
    lv_obj_remove_style_all(panel_);
    lv_obj_set_pos(panel_, 8, 4);
    lv_obj_set_size(panel_, 304, 120);
    lv_obj_set_style_radius(panel_, 8, 0);
    lv_obj_set_style_bg_opa(panel_, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(panel_, 1, 0);
    lv_obj_set_style_shadow_width(panel_, 14, 0);
    lv_obj_set_style_shadow_opa(panel_, LV_OPA_20, 0);
    lv_obj_set_style_pad_all(panel_, 0, 0);
    lv_obj_clear_flag(panel_, LV_OBJ_FLAG_SCROLLABLE);

    overlay_title_ = ui::label(panel_, title_font_, "");
    lv_label_set_long_mode(overlay_title_, LV_LABEL_LONG_CLIP);
    lv_obj_set_size(overlay_title_, 148, 14);
    lv_obj_set_pos(overlay_title_, 10, 6);

    overlay_subtitle_ = ui::label(panel_, small_font_, "");
    lv_label_set_long_mode(overlay_subtitle_, LV_LABEL_LONG_CLIP);
    lv_obj_set_size(overlay_subtitle_, 134, 14);
    lv_obj_set_style_text_align(overlay_subtitle_, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_align(overlay_subtitle_, LV_ALIGN_TOP_RIGHT, -10, 7);

    for (int i = 0; i < kListRows; ++i) {
        auto* row = lv_obj_create(panel_);
        lv_obj_remove_style_all(row);
        lv_obj_set_pos(row, 10, 26 + i * 18);
        lv_obj_set_size(row, 284, 16);
        lv_obj_set_style_radius(row, 4, 0);
        lv_obj_set_style_border_width(row, 1, 0);
        lv_obj_set_style_pad_all(row, 0, 0);
        lv_obj_clear_flag(row, LV_OBJ_FLAG_SCROLLABLE);
        list_rows_[i] = row;

        list_left_[i] = ui::label(row, small_bold_font_, "");
        lv_label_set_long_mode(list_left_[i], LV_LABEL_LONG_CLIP);
        lv_obj_set_width(list_left_[i], 186);
        lv_obj_align(list_left_[i], LV_ALIGN_LEFT_MID, 6, 0);

        list_right_[i] = ui::label(row, small_font_, "");
        lv_label_set_long_mode(list_right_[i], LV_LABEL_LONG_CLIP);
        lv_obj_set_width(list_right_[i], 82);
        lv_obj_set_style_text_align(list_right_[i], LV_TEXT_ALIGN_RIGHT, 0);
        lv_obj_align(list_right_[i], LV_ALIGN_RIGHT_MID, -6, 0);
    }

    for (int i = 0; i < kPowerRows; ++i) {
        auto* row = lv_obj_create(panel_);
        lv_obj_remove_style_all(row);
        lv_obj_set_pos(row, 10, 25 + i * 19);
        lv_obj_set_size(row, 284, 17);
        lv_obj_set_style_radius(row, 4, 0);
        lv_obj_set_style_border_width(row, 1, 0);
        lv_obj_set_style_pad_all(row, 0, 0);
        lv_obj_clear_flag(row, LV_OBJ_FLAG_SCROLLABLE);
        power_rows_[i] = row;

        power_caption_[i] = ui::label(row, small_bold_font_, "");
        lv_label_set_long_mode(power_caption_[i], LV_LABEL_LONG_CLIP);
        lv_obj_set_width(power_caption_[i], 142);
        lv_obj_align(power_caption_[i], LV_ALIGN_LEFT_MID, 8, 0);

        power_value_[i] = ui::label(row, body_font_, "");
        lv_label_set_long_mode(power_value_[i], LV_LABEL_LONG_CLIP);
        lv_obj_set_width(power_value_[i], 122);
        lv_obj_set_style_text_align(power_value_[i], LV_TEXT_ALIGN_RIGHT, 0);
        lv_obj_align(power_value_[i], LV_ALIGN_RIGHT_MID, -8, 0);
    }

    for (int i = 0; i < kLogicCount; ++i) {
        auto* cell = lv_obj_create(panel_);
        lv_obj_remove_style_all(cell);
        lv_obj_set_pos(cell, 10 + (i % 2) * 145, 26 + (i / 2) * 19);
        lv_obj_set_size(cell, 139, 16);
        lv_obj_set_style_radius(cell, 4, 0);
        lv_obj_set_style_border_width(cell, 1, 0);
        lv_obj_set_style_pad_all(cell, 0, 0);
        lv_obj_clear_flag(cell, LV_OBJ_FLAG_SCROLLABLE);
        logic_cells_[i] = cell;

        char name[8];
        std::snprintf(name, sizeof(name), "D%d", i);
        logic_names_[i] = ui::label(cell, small_bold_font_, name);
        lv_obj_align(logic_names_[i], LV_ALIGN_LEFT_MID, 6, 0);

        logic_value_[i] = ui::label(cell, small_bold_font_, "0");
        lv_obj_set_width(logic_value_[i], 18);
        lv_obj_set_style_text_align(logic_value_[i], LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_align(logic_value_[i], LV_ALIGN_LEFT_MID, 32, 0);

        logic_eye_[i] = ui::label(cell, eye_font_ ? eye_font_ : small_font_, ICON_EYE);
        lv_obj_align(logic_eye_[i], LV_ALIGN_RIGHT_MID, -6, 0);
    }

    overlay_hint_ = ui::label(panel_, small_font_, "");
    lv_label_set_long_mode(overlay_hint_, LV_LABEL_LONG_CLIP);
    lv_obj_set_size(overlay_hint_, 288, 13);
    lv_obj_set_style_text_align(overlay_hint_, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(overlay_hint_, 8, 104);

    reactive::observe_obj(content, view_model().ppk2_rev_subject(), rev_observer_cb, this);
    reactive::observe_obj(content, view_model().dark_mode_subject(), theme_observer_cb, this);
    refresh();
}

void Ppk2Screen::rev_observer_cb(lv_observer_t* observer, lv_subject_t*) {
    auto* self = static_cast<Ppk2Screen*>(lv_observer_get_user_data(observer));
    if (self) {
        self->refresh();
    }
}

void Ppk2Screen::theme_observer_cb(lv_observer_t* observer, lv_subject_t*) {
    auto* self = static_cast<Ppk2Screen*>(lv_observer_get_user_data(observer));
    if (self) {
        self->refresh();
    }
}

uint8_t Ppk2Screen::displayed_logic() {
    auto& vm = view_model();
    if (vm.ppk2_viewing_log()) {
        const std::size_t count = vm.ppk2_point_count();
        if (count > 0) {
            return vm.ppk2_point_at(count - 1).logic;
        }
        return 0;
    }
    return vm.ppk2_live_logic();
}

double Ppk2Screen::displayed_live_ua(bool* has_value) {
    auto& vm = view_model();
    if (has_value) {
        *has_value = false;
    }
    if (vm.ppk2_viewing_log()) {
        const std::size_t count = vm.ppk2_point_count();
        const std::size_t scan = std::min<std::size_t>(count, 256);
        for (std::size_t i = 0; i < scan; ++i) {
            const auto& p = vm.ppk2_point_at(count - 1 - i);
            if (model::ppk2_point_valid(p)) {
                if (has_value) {
                    *has_value = true;
                }
                return static_cast<double>(p.current_ua);
            }
        }
        return 0.0;
    }
    const auto& stats = vm.ppk2_stats();
    if (stats.samples > 0) {
        if (has_value) {
            *has_value = true;
        }
        return vm.ppk2_live_ua();
    }
    return 0.0;
}

void Ppk2Screen::refresh() {
    auto& vm = view_model();
    const bool dark = vm.is_dark_mode();
    const auto pal = palette(dark);
    const std::size_t count = vm.ppk2_point_count();
    const bool empty = count == 0 && !vm.ppk2_stats().has_data;
    const bool chart_mode = vm.ppk2_chart_mode();

    refresh_status(dark, pal);

    const bool show_simple = !empty && !chart_mode;
    const bool show_chart = !empty && chart_mode;

    ui::show(hero_card_, show_simple);
    for (int i = 0; i < kStatCount; ++i) {
        ui::show(stat_cards_[i], show_simple);
    }
    ui::show(logic_card_, show_simple);
    ui::show(chart_card_, show_chart);
    ui::show(footer_, show_chart);
    ui::show(empty_box_, empty);

    if (show_simple) {
        refresh_simple(dark, pal);
    }
    if (show_chart) {
        refresh_chart(dark, pal);
    }
    if (empty) {
        refresh_empty(dark, pal);
    }
    refresh_overlay(dark, pal);
}

void Ppk2Screen::refresh_status(bool dark, const view::ThemePalette& pal) {
    auto& vm = view_model();
    const bool viewing = vm.ppk2_viewing_log();
    const bool logging = vm.ppk2_logging();
    const lv_color_t muted = ui::muted_color(pal, dark);

    lv_color_t dot = muted;
    if (viewing) {
        dot = pal.info;
    }
    else {
        switch (vm.ppk2_phase()) {
            case viewmodel::Ppk2Phase::Streaming:
                dot = pal.success;
                break;
            case viewmodel::Ppk2Phase::Idle:
                dot = pal.warning;
                break;
            case viewmodel::Ppk2Phase::Connecting:
                dot = pal.info;
                break;
            case viewmodel::Ppk2Phase::Error:
                dot = pal.error;
                break;
            case viewmodel::Ppk2Phase::Disconnected:
            default:
                dot = muted;
                break;
        }
    }
    ui::set_bg_color(status_dot_, dot);

    std::string status;
    if (viewing) {
        status = std::string(i18n::tr("日志", "Log")) + " · " + vm.ppk2_viewed_name();
    }
    else if (vm.ppk2_phase() == viewmodel::Ppk2Phase::Error && !vm.ppk2_error().empty()) {
        status = vm.ppk2_phase_label() + " · " + vm.ppk2_error();
    }
    else {
        status = vm.ppk2_phase_label() + " · " + vm.ppk2_port_name();
    }
    ui::set_text(status_label_, ui::ellipsize(status, small_bold_font_, 134));
    ui::set_text_color(status_label_,
                       vm.ppk2_phase() == viewmodel::Ppk2Phase::Error && !viewing
                           ? pal.error
                           : pal.text);

    auto style_chip = [&](lv_obj_t* chip, const std::string& text, lv_color_t color) {
        ui::set_text(chip, text);
        ui::set_bg_color(chip, color);
        ui::set_bg_opa(chip, LV_OPA_20);
        ui::set_text_color(chip, color);
    };

    const bool smu = vm.ppk2_smu();
    style_chip(mode_chip_, smu ? "SMU" : "AMP", smu ? pal.primary : pal.info);

    if (smu) {
        style_chip(vdd_chip_, format_volts_compact(vm.ppk2_vdd_mv()),
                   vm.ppk2_output_on() ? pal.success : muted);
    }
    else {
        style_chip(vdd_chip_, i18n::tr("外部", "EXT"), muted);
    }

    style_chip(rate_chip_, vm.ppk2_rate_text(), muted);

    if (viewing) {
        style_chip(store_chip_, "LOG", pal.info);
    }
    else if (logging) {
        style_chip(store_chip_, "REC", pal.error);
    }
    else if (vm.ppk2_storage().available()) {
        style_chip(store_chip_, "APP", pal.success);
    }
    else {
        style_chip(store_chip_, "APP", muted);
    }
}

void Ppk2Screen::refresh_simple(bool dark, const view::ThemePalette& pal) {
    auto& vm = view_model();
    const lv_color_t muted = ui::muted_color(pal, dark);

    ui::style_card(hero_card_, pal, dark, 6);
    bool has_value = false;
    const double live_ua = displayed_live_ua(&has_value);
    ui::set_text(big_value_, has_value ? format_current(live_ua) : std::string("--"));
    ui::set_text_color(big_value_, has_value ? pal.text : muted);

    std::string caption;
    if (vm.ppk2_viewing_log()) {
        caption = i18n::tr("日志最后值", "Last logged value");
    }
    else {
        caption = i18n::tr("实时电流", "Live current");
        if (vm.ppk2_dropped() > 0) {
            caption += std::string(" · ") + i18n::tr("丢样 ", "dropped ") +
                       std::to_string(vm.ppk2_dropped());
        }
    }
    ui::set_text(live_caption_, caption);
    ui::set_text_color(live_caption_, muted);
    draw_sparkline(dark, pal);

    const auto& stats = vm.ppk2_stats();
    const char* captions_zh[4] = {"平均", "峰值", "电荷", "时长"};
    const char* captions_en[4] = {"AVG", "PEAK", "CHARGE", "TIME"};
    const std::string values[4] = {
        stats.has_data ? format_current(stats.avg_ua) : std::string("--"),
        stats.has_data ? format_current(stats.max_ua) : std::string("--"),
        stats.has_data ? format_charge(stats.charge_uah) : std::string("--"),
        stats.samples > 0 ? format_duration(stats.duration_s) : std::string("--"),
    };
    for (int i = 0; i < kStatCount; ++i) {
        ui::style_card(stat_cards_[i], pal, dark, 5);
        ui::set_text(stat_caption_[i], i18n::tr(captions_zh[i], captions_en[i]));
        ui::set_text_color(stat_caption_[i], muted);
        ui::set_text(stat_value_[i], values[i]);
        ui::set_text_color(stat_value_[i], pal.text);
    }

    ui::style_card(logic_card_, pal, dark, 4);
    const uint8_t logic = displayed_logic();
    char pill_text[12];
    for (int i = 0; i < kLogicCount; ++i) {
        const bool high = ((logic >> i) & 0x01U) != 0;
        std::snprintf(pill_text, sizeof(pill_text), "D%d %d", i, high ? 1 : 0);
        ui::set_text(logic_pills_[i], pill_text);
        ui::set_bg_color(logic_pills_[i], high ? pal.primary : pal.border);
        ui::set_bg_opa(logic_pills_[i], high ? LV_OPA_20 : LV_OPA_TRANSP);
        ui::set_text_color(logic_pills_[i], high ? pal.primary : muted);
    }
}

void Ppk2Screen::draw_sparkline(bool dark, const view::ThemePalette& pal) {
    auto& vm = view_model();
    if (spark_buf_.size() != static_cast<std::size_t>(kSparkW * kSparkH)) {
        return;
    }
    const uint32_t bg = rgb_of(ui::card_color(pal, dark));
    const uint32_t grid = mix_rgb(bg, rgb_of(pal.border), 0.65);
    const uint32_t wave = rgb_of(pal.primary);

    const std::size_t count = vm.ppk2_point_count();
    const std::size_t take = std::min<std::size_t>(count, 120);
    const std::size_t start = count - take;

    uint32_t sig = 2166136261U;
    sig = mix_hash(sig, bg);
    sig = mix_hash(sig, grid);
    sig = mix_hash(sig, wave);
    sig = hash_size(sig, take);
    for (std::size_t i = 0; i < take; ++i) {
        sig = hash_float(sig, vm.ppk2_point_at(start + i).current_ua);
    }
    if (spark_has_sig_ && sig == spark_sig_) {
        return;
    }
    spark_sig_ = sig;
    spark_has_sig_ = true;

    std::fill(spark_buf_.begin(), spark_buf_.end(), argb_of(bg));

    // Baseline for orientation
    for (int x = 0; x < kSparkW; ++x) {
        put_pixel(spark_buf_, kSparkW, kSparkH, x, kSparkH - 3, grid);
    }

    if (count == 0) {
        lv_obj_invalidate(spark_canvas_);
        return;
    }

    double min_ua = 0.0;
    double max_ua = 0.0;
    bool any = false;
    for (std::size_t i = 0; i < take; ++i) {
        const auto& p = vm.ppk2_point_at(start + i);
        if (!model::ppk2_point_valid(p)) {
            continue;
        }
        const double v = p.current_ua;
        if (!any) {
            min_ua = v;
            max_ua = v;
            any = true;
        }
        else {
            min_ua = std::min(min_ua, v);
            max_ua = std::max(max_ua, v);
        }
    }
    if (!any) {
        lv_obj_invalidate(spark_canvas_);
        return;
    }
    double range = max_ua - min_ua;
    if (range < 1e-9) {
        const double base = std::max(std::abs(max_ua), 1e-3);
        min_ua -= base * 0.1;
        max_ua += base * 0.1;
        range = max_ua - min_ua;
    }
    else {
        min_ua -= range * 0.08;
        max_ua += range * 0.08;
        range = max_ua - min_ua;
    }

    const int top = 2;
    const int bottom = kSparkH - 5;
    const int usable = std::max(1, bottom - top);
    auto y_of = [&](double ua) {
        const double t = (ua - min_ua) / range;
        int y = bottom - static_cast<int>(std::lround(std::clamp(t, 0.0, 1.0) * usable));
        return std::clamp(y, top, bottom);
    };

    int prev_x = -1;
    int prev_y = 0;
    bool prev_valid = false;
    for (std::size_t i = 0; i < take; ++i) {
        const auto& p = vm.ppk2_point_at(start + i);
        const int x = take == 1
                          ? kSparkW / 2
                          : static_cast<int>(static_cast<uint64_t>(i) * (kSparkW - 1) /
                                             (take - 1));
        if (!model::ppk2_point_valid(p)) {
            prev_valid = false;
            continue;
        }
        const int y = y_of(p.current_ua);
        if (prev_valid) {
            draw_line(spark_buf_, kSparkW, kSparkH, prev_x, prev_y, x, y, wave);
        }
        else {
            fill_rect(spark_buf_, kSparkW, kSparkH, x, y, x, y, wave);
        }
        prev_x = x;
        prev_y = y;
        prev_valid = true;
    }
    lv_obj_invalidate(spark_canvas_);
}

void Ppk2Screen::refresh_chart(bool dark, const view::ThemePalette& pal) {
    auto& vm = view_model();
    const lv_color_t muted = ui::muted_color(pal, dark);
    const lv_color_t card_bg = ui::card_color(pal, dark);

    ui::style_card(chart_card_, pal, dark, 6);
    for (lv_obj_t* label : {chart_max_label_, chart_min_label_, chart_info_label_}) {
        ui::set_bg_color(label, card_bg);
        ui::set_bg_opa(label, LV_OPA_COVER);
        ui::set_text_color(label, muted);
    }

    const std::size_t total = vm.ppk2_point_count();
    std::size_t start = 0;
    std::size_t end = total;
    compute_chart_window(total, vm.ppk2_zoom(), vm.ppk2_pan(), start, end);
    const std::size_t window = end > start ? end - start : 0;
    const double rate = std::max(1.0, vm.ppk2_point_rate_hz());
    const double span_s = static_cast<double>(window) / rate;

    std::string info;
    if (vm.ppk2_zoom() == 0) {
        info = std::string(i18n::tr("全览 ", "Fit ")) + format_duration(span_s);
    }
    else {
        info = std::string(i18n::tr("缩放 ", "Zoom ")) + std::to_string(vm.ppk2_zoom()) +
               "x " + std::to_string(std::clamp(vm.ppk2_pan(), 0, 1000) / 10) + "%";
    }
    const int y_pan = std::clamp(vm.ppk2_y_pan(), -80, 80);
    if (y_pan != 0) {
        info += y_pan > 0 ? " Y+" : " Y";
        info += std::to_string(y_pan) + "%";
    }
    ui::set_text(chart_info_label_, info);

    draw_chart(dark, pal);

    ui::set_text(footer_,
                 vm.ppk2_viewing_log()
                     ? i18n::tr("←→平移 ↑↓缩放 W/S Y轴 F全览 ENTER实时",
                                "←→ Pan ↑↓ Zoom W/S Y F Fit ENTER Live")
                     : i18n::tr("←→平移 ↑↓缩放 W/S Y轴 F全览 DEL清空 ENTER运行/停止",
                                "←→ Pan ↑↓ Zoom W/S Y F Fit DEL Clear ENTER Run/Stop"));
    ui::set_text_color(footer_, muted);
}

void Ppk2Screen::draw_chart(bool dark, const view::ThemePalette& pal) {
    auto& vm = view_model();
    if (chart_buf_.size() != static_cast<std::size_t>(kChartW * kChartH)) {
        return;
    }
    if (chart_cols_.size() != static_cast<std::size_t>(kChartW)) {
        chart_cols_.assign(static_cast<std::size_t>(kChartW), ChartColumn{});
    }
    const uint32_t bg = rgb_of(ui::card_color(pal, dark));
    const uint32_t text_rgb = rgb_of(pal.text);
    const uint32_t primary_rgb = rgb_of(pal.primary);
    const uint32_t info_rgb = rgb_of(pal.info);
    const uint32_t grid = mix_rgb(bg, text_rgb, 0.15);
    const uint32_t axis = mix_rgb(bg, text_rgb, 0.28);
    const uint32_t wave_env = mix_rgb(bg, primary_rgb, 0.62);
    const uint32_t wave = primary_rgb;
    const uint32_t lane_on = mix_rgb(bg, info_rgb, 0.92);
    const uint32_t lane_off = mix_rgb(bg, text_rgb, 0.22);
    const uint32_t digit_color = mix_rgb(bg, text_rgb, 0.72);

    const std::size_t total = vm.ppk2_point_count();
    std::size_t start = 0;
    std::size_t end = total;
    compute_chart_window(total, vm.ppk2_zoom(), vm.ppk2_pan(), start, end);
    const std::size_t n = end > start ? end - start : 0;
    const uint8_t visible_lanes_mask = vm.ppk2_logic_visible();
    const int y_pan = std::clamp(vm.ppk2_y_pan(), -80, 80);
    const bool dense = n > static_cast<std::size_t>(kChartW);

    double min_ua = 0.0;
    double max_ua = 0.0;
    bool any = false;
    if (n > 0) {
        for (int x = 0; x < kChartW; ++x) {
            chart_cols_[static_cast<std::size_t>(x)] = ChartColumn{};
        }
        auto add_point = [](ChartColumn& col, const model::Ppk2Point& p) {
            col.logic |= p.logic;
            if (!model::ppk2_point_valid(p)) {
                return;
            }
            const double v = static_cast<double>(p.current_ua);
            if (col.count == 0) {
                col.mn = v;
                col.mx = v;
            }
            else {
                col.mn = std::min(col.mn, v);
                col.mx = std::max(col.mx, v);
            }
            col.sum += v;
            col.count++;
        };
        if (!dense) {
            for (std::size_t i = 0; i < n; ++i) {
                const int x = n == 1
                                  ? kChartW / 2
                                  : static_cast<int>(static_cast<uint64_t>(i) * (kChartW - 1) /
                                                     (n - 1));
                add_point(chart_cols_[static_cast<std::size_t>(x)],
                          vm.ppk2_point_at(start + i));
            }
        }
        else {
            // Dynamic sampling: visit at most kChartColSampleBudget evenly spaced points per
            // pixel column (all of them when the column is sparse) and build the column
            // envelope/avg/logic from those samples in a single pass.
            for (int x = 0; x < kChartW; ++x) {
                const std::size_t p0 =
                    start + static_cast<std::size_t>(static_cast<uint64_t>(x) * n / kChartW);
                std::size_t p1 =
                    start + static_cast<std::size_t>(static_cast<uint64_t>(x + 1) * n / kChartW);
                if (p1 <= p0) {
                    p1 = p0 + 1;
                }
                if (p0 >= end) {
                    break;
                }
                p1 = std::min(p1, end);
                const std::size_t span = p1 - p0;
                const std::size_t stride =
                    span > kChartColSampleBudget
                        ? (span + kChartColSampleBudget - 1) / kChartColSampleBudget
                        : 1;
                auto& col = chart_cols_[static_cast<std::size_t>(x)];
                for (std::size_t i = p0; i < p1; i += stride) {
                    add_point(col, vm.ppk2_point_at(i));
                }
                if ((span - 1) % stride != 0) {
                    add_point(col, vm.ppk2_point_at(p1 - 1));
                }
            }
        }
        for (int x = 0; x < kChartW; ++x) {
            const auto& col = chart_cols_[static_cast<std::size_t>(x)];
            if (col.count == 0) {
                continue;
            }
            if (!any) {
                min_ua = col.mn;
                max_ua = col.mx;
                any = true;
            }
            else {
                min_ua = std::min(min_ua, col.mn);
                max_ua = std::max(max_ua, col.mx);
            }
        }
    }

    uint32_t sig = 2166136261U;
    sig = mix_hash(sig, bg);
    sig = mix_hash(sig, text_rgb);
    sig = mix_hash(sig, primary_rgb);
    sig = mix_hash(sig, info_rgb);
    sig = mix_hash(sig, visible_lanes_mask);
    sig = mix_hash(sig, static_cast<uint32_t>(y_pan + 128));
    sig = hash_size(sig, total);
    sig = hash_size(sig, start);
    sig = hash_size(sig, end);
    sig = mix_hash(sig, dense ? 1U : 0U);
    if (n > 0) {
        for (int x = 0; x < kChartW; ++x) {
            const auto& col = chart_cols_[static_cast<std::size_t>(x)];
            const float avg =
                col.count > 0 ? static_cast<float>(col.sum / static_cast<double>(col.count))
                              : 0.0f;
            sig = mix_hash(sig, col.logic);
            sig = mix_hash(sig, static_cast<uint32_t>(col.count));
            sig = hash_float(sig, static_cast<float>(col.mn));
            sig = hash_float(sig, static_cast<float>(col.mx));
            sig = hash_float(sig, avg);
        }
    }
    if (chart_has_sig_ && sig == chart_sig_) {
        return;
    }
    chart_sig_ = sig;
    chart_has_sig_ = true;

    std::fill(chart_buf_.begin(), chart_buf_.end(), argb_of(bg));

    if (total == 0 || n == 0) {
        lv_obj_invalidate(chart_canvas_);
        return;
    }

    if (!any) {
        ui::set_text(chart_max_label_, "--");
        ui::set_text(chart_min_label_, "--");
        if (chart_min_label_y_ != 76) {
            lv_obj_set_pos(chart_min_label_, 5, 76);
            chart_min_label_y_ = 76;
        }
        lv_obj_invalidate(chart_canvas_);
        return;
    }

    double y_min = min_ua;
    double y_max = max_ua;
    const double raw_span = max_ua - min_ua;
    if (raw_span < 1e-9) {
        const double base = std::max(std::abs(max_ua), 1e-3);
        y_min -= base * 0.05;
        y_max += base * 0.05;
    }
    else {
        y_min -= raw_span * 0.08;
        y_max += raw_span * 0.08;
    }
    if (min_ua >= 0.0 && y_min < 0.0) {
        y_min = 0.0;
    }
    const double fit_span = std::max(y_max - y_min, 1e-12);
    const double y_shift = fit_span * static_cast<double>(y_pan) / 100.0;
    const double view_min = y_min + y_shift;
    const double view_max = y_max + y_shift;
    const double y_range = std::max(view_max - view_min, 1e-12);

    int lane_count = 0;
    for (int bit = 0; bit < 8; ++bit) {
        if (visible_lanes_mask & (1U << bit)) {
            lane_count++;
        }
    }
    const int lane_block = lane_count * 5;
    const int plot_top = 2;
    const int plot_bottom = std::max(plot_top + 8, kChartH - lane_block - 3);
    const int plot_h = plot_bottom - plot_top + 1;

    // Grid inside the analog plot area
    for (int k = 1; k < 4; ++k) {
        const int y = plot_top + (plot_h * k) / 4;
        for (int x = 0; x < kChartW; ++x) {
            put_pixel(chart_buf_, kChartW, kChartH, x, y, grid);
        }
    }
    for (int k = 1; k < 6; ++k) {
        const int x = (kChartW * k) / 6;
        for (int y = plot_top; y < plot_bottom; ++y) {
            put_pixel(chart_buf_, kChartW, kChartH, x, y, grid);
        }
    }
    for (int x = 0; x < kChartW; ++x) {
        put_pixel(chart_buf_, kChartW, kChartH, x, plot_bottom, axis);
    }

    auto y_of = [&](double ua) {
        const double t = (ua - view_min) / y_range;
        int y = plot_bottom -
                static_cast<int>(std::lround(std::clamp(t, 0.0, 1.0) * (plot_h - 1)));
        return std::clamp(y, plot_top, plot_bottom);
    };

    if (!dense) {
        int prev_x = -1;
        int prev_y = 0;
        bool prev_valid = false;
        for (std::size_t i = 0; i < n; ++i) {
            const auto& p = vm.ppk2_point_at(start + i);
            const int x = n == 1
                              ? kChartW / 2
                              : static_cast<int>(static_cast<uint64_t>(i) * (kChartW - 1) /
                                                 (n - 1));
            if (!model::ppk2_point_valid(p)) {
                prev_valid = false;
                continue;
            }
            const int y = y_of(p.current_ua);
            if (prev_valid) {
                draw_line(chart_buf_, kChartW, kChartH, prev_x, prev_y, x, y, wave);
            }
            else {
                fill_rect(chart_buf_, kChartW, kChartH, x, y, x, y, wave);
            }
            prev_x = x;
            prev_y = y;
            prev_valid = true;
        }
    }
    else {
        int prev_x = -1;
        int prev_y = 0;
        bool prev_valid = false;
        for (int x = 0; x < kChartW; ++x) {
            const auto& col = chart_cols_[static_cast<std::size_t>(x)];
            if (col.count == 0) {
                prev_valid = false;
                continue;
            }
            const int y_top = y_of(col.mx);
            const int y_bot = y_of(col.mn);
            fill_rect(chart_buf_, kChartW, kChartH, x, y_top, x, y_bot, wave_env);
            const int y_avg = y_of(col.sum / static_cast<double>(col.count));
            if (prev_valid) {
                draw_line(chart_buf_, kChartW, kChartH, prev_x, prev_y, x, y_avg, wave);
            }
            prev_x = x;
            prev_y = y_avg;
            prev_valid = true;
        }
    }

    // Logic analyzer lanes at the bottom (digital inputs D0-D7)
    if (lane_count > 0) {
        const int logic_top = kChartH - lane_block;
        int lane_row = 0;
        for (int bit = 0; bit < 8; ++bit) {
            const uint8_t bit_mask = static_cast<uint8_t>(1U << bit);
            if (!(visible_lanes_mask & bit_mask)) {
                continue;
            }
            const int top = logic_top + lane_row * 5;
            draw_tiny_digit(chart_buf_, kChartW, kChartH, 1, top, bit, digit_color);
            for (int x = 10; x < kChartW; ++x) {
                put_pixel(chart_buf_, kChartW, kChartH, x, top + 4, lane_off);
                if (chart_cols_[static_cast<std::size_t>(x)].logic & bit_mask) {
                    fill_rect(chart_buf_, kChartW, kChartH, x, top, x, top + 2, lane_on);
                }
            }
            lane_row++;
        }
    }

    ui::set_text(chart_max_label_, format_current(view_max));
    ui::set_text(chart_min_label_, format_current(view_min));
    const int min_y = std::clamp(3 + plot_bottom - 12, 16, kChartH - 6);
    const int label_y = std::min(min_y, 80);
    if (chart_min_label_y_ != label_y) {
        lv_obj_set_pos(chart_min_label_, 5, label_y);
        chart_min_label_y_ = label_y;
    }

    lv_obj_invalidate(chart_canvas_);
}

void Ppk2Screen::refresh_empty(bool dark, const view::ThemePalette& pal) {
    auto& vm = view_model();
    const lv_color_t muted = ui::muted_color(pal, dark);
    ui::style_card(empty_box_, pal, dark, 6);

    const auto phase = vm.ppk2_phase();
    std::string title;
    std::string hint;
    const char* icon = ICON_PLUG;
    lv_color_t icon_color = pal.primary;
    lv_color_t title_color = pal.text;

    if (phase == viewmodel::Ppk2Phase::Connecting) {
        title = i18n::tr("正在连接 PPK2…", "Connecting to PPK2...");
        hint = i18n::tr("正在读取设备信息并启动采样", "Reading device metadata and starting capture");
        icon = ICON_PLUG;
        icon_color = pal.info;
    }
    else if (phase == viewmodel::Ppk2Phase::Error) {
        title = vm.ppk2_error().empty() ? std::string(i18n::tr("连接失败", "Connection failed"))
                                        : vm.ppk2_error();
        hint = i18n::tr("按 5 选择串口重试 · 6 电源设置 · R 刷新",
                        "Press 5 for ports · 6 power · R refresh");
        icon = ICON_WARNING;
        icon_color = pal.error;
        title_color = pal.error;
    }
    else if (phase == viewmodel::Ppk2Phase::Disconnected) {
        if (vm.ppk2_ports().empty()) {
            title = i18n::tr("未发现 PPK2", "No PPK2 detected");
            hint = i18n::tr("插入 PPK2 后按 5 刷新串口", "Plug in a PPK2, then press 5 to refresh");
        }
        else {
            title = i18n::tr("未连接 PPK2", "PPK2 not connected");
            hint = i18n::tr("按 5 选择串口 · 自动检测 Nordic PPK2",
                            "Press 5 for ports · auto-detects Nordic PPK2");
        }
        icon = ICON_PLUG;
        icon_color = pal.primary;
    }
    else if (vm.ppk2_streaming()) {
        title = i18n::tr("等待采样数据…", "Waiting for samples...");
        hint = i18n::tr("ENTER 暂停/继续 · L 记录日志", "ENTER pause/resume · L log");
        icon = ICON_CIRCLE_NOTCH;
        icon_color = pal.primary;
    }
    else {
        title = i18n::tr("已暂停", "Paused");
        hint = i18n::tr("ENTER 开始采样 · L 记录日志", "ENTER to sample · L to log");
        icon = ICON_PAUSE;
        icon_color = pal.warning;
    }

    ui::set_text(empty_icon_, icon);
    ui::set_text_color(empty_icon_, icon_color);
    ui::set_text(empty_title_, ui::ellipsize(title, title_font_, 288));
    ui::set_text_color(empty_title_, title_color);
    ui::set_text(empty_hint_, hint);
    ui::set_text_color(empty_hint_, muted);
}

void Ppk2Screen::refresh_overlay(bool dark, const view::ThemePalette& pal) {
    auto& vm = view_model();
    const auto overlay = vm.ppk2_overlay();
    if (overlay == viewmodel::Ppk2Overlay::None) {
        ui::show(overlay_, false);
        return;
    }
    ui::show(overlay_, true);

    const lv_color_t muted = ui::muted_color(pal, dark);
    const lv_color_t card_bg = ui::card_color(pal, dark);
    ui::set_bg_color(panel_, card_bg);
    ui::set_border_color(panel_, pal.border);
    ui::set_shadow_color(panel_, lv_color_black());
    ui::set_text_color(overlay_title_, pal.text);
    ui::set_text_color(overlay_subtitle_, muted);
    ui::set_text_color(overlay_hint_, muted);

    for (int i = 0; i < kListRows; ++i) {
        ui::show(list_rows_[i], false);
    }
    for (int i = 0; i < kPowerRows; ++i) {
        ui::show(power_rows_[i], false);
    }
    for (int i = 0; i < kLogicCount; ++i) {
        ui::show(logic_cells_[i], false);
    }

    switch (overlay) {
        case viewmodel::Ppk2Overlay::Ports: {
            ui::set_text(overlay_title_,
                         ui::ellipsize(i18n::tr("选择 PPK2 串口", "Select PPK2 port"),
                                       title_font_, 148));
            ui::set_text(overlay_subtitle_,
                         ui::ellipsize(vm.ppk2_port_name(), small_font_, 134));
            ui::set_text(overlay_hint_,
                         i18n::tr("↑↓ 选择 · ENTER 连接 · R 刷新 · ESC 取消",
                                  "↑↓ Select · ENTER Connect · R Refresh · ESC Cancel"));
            refresh_ports_list(pal, dark);
            break;
        }
        case viewmodel::Ppk2Overlay::Power: {
            ui::set_text(overlay_title_,
                         ui::ellipsize(i18n::tr("电源与采样", "Power & sampling"),
                                       title_font_, 148));
            ui::set_text(overlay_subtitle_,
                         ui::ellipsize(vm.ppk2_port_name(), small_font_, 134));
            ui::set_text(overlay_hint_,
                         i18n::tr("↑↓ 行 · ←→ 调整 · ENTER 应用 · ESC 取消",
                                  "↑↓ Row · ←→ Adjust · ENTER Apply · ESC Cancel"));
            refresh_power_overlay(pal, dark);
            break;
        }
        case viewmodel::Ppk2Overlay::Log: {
            ui::set_text(overlay_title_,
                         ui::ellipsize(i18n::tr("应用空间日志", "App space logs"),
                                       title_font_, 148));
            std::string sub;
            if (vm.ppk2_loading_log()) {
                sub = i18n::tr("载入中…", "Loading...");
            }
            else if (vm.ppk2_storage().available()) {
                sub = vm.ppk2_storage().label.empty()
                          ? std::string(i18n::tr("应用空间", "App space"))
                          : vm.ppk2_storage().label;
                sub += " · " + format_size(vm.ppk2_storage().free_bytes) +
                       std::string(i18n::tr(" 可用", " free"));
            }
            else if (vm.ppk2_storage().present) {
                sub = i18n::tr("存储只读", "Storage read-only");
            }
            else {
                sub = i18n::tr("应用空间不可用", "App space unavailable");
            }
            ui::set_text(overlay_subtitle_, ui::ellipsize(sub, small_font_, 134));
            ui::set_text(
                overlay_hint_,
                i18n::tr("↑↓ 选择 · ENTER 打开 · L 记录 · R 刷新 · ESC 关闭",
                         "↑↓ Sel · ENTER Open · L Rec · R Refresh · ESC Back"));
            refresh_logs_list(pal, dark);
            break;
        }
        case viewmodel::Ppk2Overlay::Logic: {
            ui::set_text(overlay_title_,
                         ui::ellipsize(i18n::tr("逻辑输入 D0–D7", "Logic inputs D0-D7"),
                                       title_font_, 148));
            ui::set_text(overlay_subtitle_,
                         ui::ellipsize(i18n::tr("仅输入，非输出", "Inputs only, not outputs"),
                                       small_font_, 134));
            ui::set_text(overlay_hint_,
                         i18n::tr("↑↓ 选择 · ENTER 显示/隐藏 · A 全部显示 · ESC 返回",
                                  "↑↓ Sel · ENTER Show/Hide · A Show all · ESC Back"));
            refresh_logic_overlay(pal, dark);
            break;
        }
        case viewmodel::Ppk2Overlay::None:
        default:
            break;
    }
}

void Ppk2Screen::refresh_ports_list(const view::ThemePalette& pal, bool dark) {
    auto& vm = view_model();
    const lv_color_t muted = ui::muted_color(pal, dark);
    const auto& ports = vm.ppk2_ports();
    const int count = static_cast<int>(ports.size());

    auto style_row = [&](lv_obj_t* row, bool selected, bool empty_row) {
        ui::set_bg_color(row, pal.primary);
        ui::set_bg_opa(row, selected ? LV_OPA_20 : LV_OPA_TRANSP);
        ui::set_border_color(row, empty_row ? pal.border : pal.primary);
        ui::set_border_opa(row, selected ? LV_OPA_COVER : LV_OPA_TRANSP);
    };

    if (count == 0) {
        ui::show(list_rows_[0], true);
        style_row(list_rows_[0], false, true);
        const std::string msg =
            vm.ppk2_ports_scanning()
                ? i18n::tr("正在扫描串口…", "Scanning ports...")
                : i18n::tr("未发现串口，按 R 刷新", "No serial ports — press R to refresh");
        ui::set_text(list_left_[0], ui::ellipsize(msg, small_bold_font_, 186));
        ui::set_text_color(list_left_[0], muted);
        ui::set_text(list_right_[0], "");
        return;
    }

    const int selected = std::clamp(vm.ppk2_port_row(), 0, count - 1);
    int top = 0;
    if (selected >= kListRows) {
        top = selected - (kListRows - 1);
    }
    top = std::clamp(top, 0, std::max(0, count - kListRows));

    for (int i = 0; i < kListRows; ++i) {
        const int idx = top + i;
        if (idx >= count) {
            ui::show(list_rows_[i], false);
            continue;
        }
        ui::show(list_rows_[i], true);
        const bool is_selected = idx == selected;
        style_row(list_rows_[i], is_selected, false);

        const auto& port = ports[static_cast<std::size_t>(idx)];
        std::string name = port.short_label.empty()
                               ? (port.label.empty() ? port.device : port.label)
                               : port.short_label;
        ui::set_text(list_left_[i], ui::ellipsize(name, small_bold_font_, 186));
        ui::set_text_color(list_left_[i], pal.text);

        const bool is_ppk2 = vm.ppk2_port_is_device(idx);
        ui::set_text(list_right_[i], is_ppk2 ? "PPK2" : i18n::tr("串口", "Serial"));
        ui::set_text_color(list_right_[i], is_ppk2 ? pal.primary : muted);
    }
}

void Ppk2Screen::refresh_logs_list(const view::ThemePalette& pal, bool dark) {
    auto& vm = view_model();
    const lv_color_t muted = ui::muted_color(pal, dark);
    const auto& storage = vm.ppk2_storage();
    const auto& logs = vm.ppk2_logs();
    const int count = static_cast<int>(logs.size());

    auto style_row = [&](lv_obj_t* row, bool selected, bool empty_row) {
        ui::set_bg_color(row, pal.primary);
        ui::set_bg_opa(row, selected ? LV_OPA_20 : LV_OPA_TRANSP);
        ui::set_border_color(row, empty_row ? pal.border : pal.primary);
        ui::set_border_opa(row, selected ? LV_OPA_COVER : LV_OPA_TRANSP);
    };

    if (!storage.present) {
        ui::show(list_rows_[0], true);
        style_row(list_rows_[0], false, true);
        ui::set_text(list_left_[0],
                     ui::ellipsize(i18n::tr("应用空间不可用", "App space unavailable"),
                                   small_bold_font_, 186));
        ui::set_text_color(list_left_[0], muted);
        ui::set_text(list_right_[0], "");
        return;
    }
    if (!storage.writable) {
        ui::show(list_rows_[0], true);
        style_row(list_rows_[0], false, true);
        ui::set_text(list_left_[0],
                     ui::ellipsize(i18n::tr("存储只读，无法记录或保存",
                                            "Storage is read-only — cannot record"),
                                   small_bold_font_, 186));
        ui::set_text_color(list_left_[0], muted);
        ui::set_text(list_right_[0], "");
        return;
    }
    if (count == 0) {
        ui::show(list_rows_[0], true);
        style_row(list_rows_[0], false, true);
        std::string msg;
        if (vm.ppk2_loading_log()) {
            msg = i18n::tr("载入中…", "Loading...");
        }
        else if (vm.ppk2_logging()) {
            msg = i18n::tr("正在记录…", "Recording...");
        }
        else {
            msg = i18n::tr("暂无日志，按 L 开始记录", "No logs yet — press L to record");
        }
        ui::set_text(list_left_[0], ui::ellipsize(msg, small_bold_font_, 186));
        ui::set_text_color(list_left_[0], muted);
        ui::set_text(list_right_[0], "");
        return;
    }

    const int selected = std::clamp(vm.ppk2_log_row(), 0, count - 1);
    int top = 0;
    if (selected >= kListRows) {
        top = selected - (kListRows - 1);
    }
    top = std::clamp(top, 0, std::max(0, count - kListRows));

    for (int i = 0; i < kListRows; ++i) {
        const int idx = top + i;
        if (idx >= count) {
            ui::show(list_rows_[i], false);
            continue;
        }
        ui::show(list_rows_[i], true);
        const bool is_selected = idx == selected;
        style_row(list_rows_[i], is_selected, false);

        const auto& entry = logs[static_cast<std::size_t>(idx)];
        ui::set_text(list_left_[i], ui::ellipsize(entry.name, small_bold_font_, 186));
        ui::set_text_color(list_left_[i], entry.valid ? pal.text : muted);
        if (!entry.valid) {
            ui::set_text(list_right_[i], i18n::tr("无效", "Invalid"));
            ui::set_text_color(list_right_[i], pal.error);
        }
        else {
            const std::string meta =
                format_duration_row(entry.duration_s) + " · " +
                format_size_compact(entry.size_bytes);
            ui::set_text(list_right_[i], meta);
            ui::set_text_color(list_right_[i], muted);
        }
    }
}

void Ppk2Screen::refresh_power_overlay(const view::ThemePalette& pal, bool dark) {
    auto& vm = view_model();
    const lv_color_t muted = ui::muted_color(pal, dark);
    const bool smu = vm.ppk2_draft_smu() != 0;
    const bool output = vm.ppk2_draft_output() != 0;
    const int selected = std::clamp(vm.ppk2_power_row(), 0, kPowerRows - 1);

    const char* captions_zh[4] = {"电源模式", "DUT 输出", "稳压 0.8-5V", "采样率"};
    const char* captions_en[4] = {"Power mode", "DUT output", "Regulator 0.8-5V", "Sample rate"};
    const std::string values[4] = {
        smu ? std::string(i18n::tr("源表 SMU", "SMU source"))
            : std::string(i18n::tr("安培表", "Ampere meter")),
        !smu ? std::string(i18n::tr("外部供电", "External"))
             : std::string(output ? i18n::tr("开", "On") : i18n::tr("关", "Off")),
        format_volts(vm.ppk2_draft_vdd_mv()),
        model::ppk2_rate_label(
            model::kPpk2SampleRates[std::clamp(vm.ppk2_draft_rate_index(), 0,
                                               viewmodel::BaseViewModel::kPpk2RateCount - 1)]),
    };

    for (int i = 0; i < kPowerRows; ++i) {
        ui::show(power_rows_[i], true);
        const bool is_selected = i == selected;
        const bool disabled = (i == 1 && !smu);
        ui::set_bg_color(power_rows_[i], pal.primary);
        ui::set_bg_opa(power_rows_[i], is_selected ? LV_OPA_20 : LV_OPA_TRANSP);
        ui::set_border_color(power_rows_[i], pal.primary);
        ui::set_border_opa(power_rows_[i], is_selected ? LV_OPA_COVER : LV_OPA_TRANSP);

        ui::set_text(power_caption_[i], i18n::tr(captions_zh[i], captions_en[i]));
        ui::set_text(power_value_[i], values[i]);
        ui::set_text_color(power_caption_[i], disabled ? pal.text_disabled : pal.text);
        lv_color_t value_color = disabled ? pal.text_disabled : pal.text;
        if (i == 1 && smu && output) {
            value_color = pal.success;
        }
        else if (is_selected && !disabled) {
            value_color = pal.primary;
        }
        ui::set_text_color(power_value_[i], value_color);
    }
    (void)muted;
}

void Ppk2Screen::refresh_logic_overlay(const view::ThemePalette& pal, bool dark) {
    auto& vm = view_model();
    const lv_color_t muted = ui::muted_color(pal, dark);
    (void)dark;
    const uint8_t logic = displayed_logic();
    const uint8_t visible = vm.ppk2_logic_visible();
    const int selected = std::clamp(vm.ppk2_logic_row(), 0, kLogicCount - 1);

    for (int i = 0; i < kLogicCount; ++i) {
        ui::show(logic_cells_[i], true);
        const bool is_selected = i == selected;
        const uint8_t bit_mask = static_cast<uint8_t>(1U << i);
        const bool high = (logic & bit_mask) != 0;
        const bool shown = (visible & bit_mask) != 0;

        ui::set_bg_color(logic_cells_[i], is_selected ? pal.primary : pal.border);
        ui::set_bg_opa(logic_cells_[i], is_selected ? LV_OPA_20 : LV_OPA_TRANSP);
        ui::set_border_color(logic_cells_[i], is_selected ? pal.primary : pal.border);
        ui::set_border_opa(logic_cells_[i], LV_OPA_COVER);

        ui::set_text_color(logic_names_[i], pal.text);
        ui::set_text(logic_value_[i], high ? "1" : "0");
        ui::set_text_color(logic_value_[i], high ? pal.primary : muted);
        ui::set_text(logic_eye_[i], shown ? ICON_EYE : ICON_EYE_SLASH);
        ui::set_text_color(logic_eye_[i], shown ? pal.primary : pal.text_disabled);
    }
}

} // namespace screen
