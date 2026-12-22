/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include "base_screen.h"
#include "theme.h"

#include <cstdint>
#include <string>
#include <vector>

namespace screen {

class Ppk2Screen : public BaseScreen {
public:
    Ppk2Screen(viewmodel::BaseViewModel& view_model, app::AssetManager& assets);
    ~Ppk2Screen() override;

protected:
    void build_content(lv_obj_t* content) override;

private:
    static constexpr int kChartW = 306;
    static constexpr int kChartH = 88;
    static constexpr int kSparkW = 102;
    static constexpr int kSparkH = 40;
    static constexpr int kStatCount = 4;
    static constexpr int kLogicCount = 8;
    static constexpr int kListRows = 4;
    static constexpr int kPowerRows = 4;
    static constexpr int kConfirmOptions = 3;

    void refresh();
    void refresh_status(bool dark, const view::ThemePalette& pal);
    void refresh_simple(bool dark, const view::ThemePalette& pal);
    void refresh_chart(bool dark, const view::ThemePalette& pal);
    void refresh_empty(bool dark, const view::ThemePalette& pal);
    void refresh_overlay(bool dark, const view::ThemePalette& pal);
    void refresh_ports_list(const view::ThemePalette& pal, bool dark);
    void refresh_logs_list(const view::ThemePalette& pal, bool dark);
    void refresh_log_delete_confirm(const view::ThemePalette& pal, bool dark);
    void refresh_power_overlay(const view::ThemePalette& pal, bool dark);
    void refresh_output_confirm(const view::ThemePalette& pal, bool dark);

    void draw_sparkline(bool dark, const view::ThemePalette& pal);
    void draw_chart(bool dark, const view::ThemePalette& pal);

    uint8_t displayed_logic();
    double displayed_live_ua(bool* has_value);

    static void rev_observer_cb(lv_observer_t* observer, lv_subject_t* subject);
    static void theme_observer_cb(lv_observer_t* observer, lv_subject_t* subject);

    // top status strip
    lv_obj_t* status_dot_{nullptr};
    lv_obj_t* status_label_{nullptr};
    lv_obj_t* chips_box_{nullptr};
    lv_obj_t* mode_chip_{nullptr};
    lv_obj_t* vdd_chip_{nullptr};
    lv_obj_t* rate_chip_{nullptr};
    lv_obj_t* store_chip_{nullptr};

    // simple mode
    lv_obj_t* hero_card_{nullptr};
    lv_obj_t* big_value_{nullptr};
    lv_obj_t* live_caption_{nullptr};
    lv_obj_t* spark_canvas_{nullptr};
    lv_obj_t* stat_cards_[kStatCount]{};
    lv_obj_t* stat_caption_[kStatCount]{};
    lv_obj_t* stat_value_[kStatCount]{};
    lv_obj_t* logic_card_{nullptr};
    lv_obj_t* logic_pills_[kLogicCount]{};

    // chart mode
    lv_obj_t* chart_card_{nullptr};
    lv_obj_t* chart_canvas_{nullptr};
    lv_obj_t* chart_max_label_{nullptr};
    lv_obj_t* chart_min_label_{nullptr};
    lv_obj_t* chart_info_label_{nullptr};
    lv_obj_t* footer_{nullptr};

    // empty / disconnected state
    lv_obj_t* empty_box_{nullptr};
    lv_obj_t* empty_icon_{nullptr};
    lv_obj_t* empty_title_{nullptr};
    lv_obj_t* empty_hint_{nullptr};

    // overlays
    lv_obj_t* overlay_{nullptr};
    lv_obj_t* panel_{nullptr};
    lv_obj_t* overlay_title_{nullptr};
    lv_obj_t* overlay_subtitle_{nullptr};
    lv_obj_t* overlay_hint_{nullptr};
    lv_obj_t* list_rows_[kListRows]{};
    lv_obj_t* list_left_[kListRows]{};
    lv_obj_t* list_right_[kListRows]{};
    lv_obj_t* power_rows_[kPowerRows]{};
    lv_obj_t* power_caption_[kPowerRows]{};
    lv_obj_t* power_value_[kPowerRows]{};
    lv_obj_t* config_scroll_track_{nullptr};
    lv_obj_t* config_scroll_thumb_{nullptr};
    int power_scroll_top_{0};
    lv_obj_t* confirm_text_{nullptr};
    lv_obj_t* confirm_note_{nullptr};
    lv_obj_t* confirm_buttons_[kConfirmOptions]{};
    lv_obj_t* confirm_labels_[kConfirmOptions]{};

    const lv_font_t* value_font_{nullptr};
    const lv_font_t* title_font_{nullptr};
    const lv_font_t* body_font_{nullptr};
    const lv_font_t* small_font_{nullptr};
    const lv_font_t* small_bold_font_{nullptr};
    const lv_font_t* icon_font_{nullptr};

    struct ChartColumn {
        double mn{0.0};
        double mx{0.0};
        double sum{0.0};
        int count{0};
    };

    std::vector<uint32_t> chart_buf_;
    std::vector<uint32_t> spark_buf_;
    std::vector<ChartColumn> chart_cols_;
    bool spark_has_sig_{false};
    uint32_t spark_sig_{0};
    bool chart_has_sig_{false};
    uint32_t chart_sig_{0};
    int32_t chart_min_label_y_{-1};
};

} // namespace screen
