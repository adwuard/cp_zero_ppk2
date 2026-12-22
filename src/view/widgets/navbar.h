/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include "base_widget.h"
#include "base_viewmodel.h"
#include "icon_button.h"
#include "linux_input.h"

#include <array>
#include <memory>

namespace app {
class AssetManager;
}

namespace view::widgets {

class NavBar : public BaseWidgets {
public:
    NavBar(lv_obj_t* parent, viewmodel::BaseViewModel& view_model, app::AssetManager& assets);
    ~NavBar() override;

    void build() override;

private:
    struct NavClick {
        viewmodel::BaseViewModel* view_model{nullptr};
        int index{0};
    };

    void create_icon_buttons();
    void update_icon_buttons();

    static void nav_click_cb(lv_event_t* event);
    static void update_icons_cb(lv_observer_t* observer, lv_subject_t* subject);

    viewmodel::BaseViewModel& view_model_;
    std::array<std::unique_ptr<IconButton>, platform::kNavKeyCount> icon_buttons_;
    std::array<NavClick, platform::kNavKeyCount> click_slots_{};
    const lv_font_t* label_font_{nullptr};
    lv_observer_t* page_observer_{nullptr};
    lv_observer_t* rev_observer_{nullptr};
    lv_observer_t* theme_observer_{nullptr};
};

} // namespace view::widgets
