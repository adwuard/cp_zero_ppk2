/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */



#pragma once

#include <cstdint>

namespace view {

// some font constants
constexpr const char* ICON_SIGN_OUT           = "\uE42A";
constexpr const char* ICON_TEXT_BOLD          = "\uE5BE";
constexpr const char* ICON_MOON               = "\uE330";
constexpr const char* ICON_SUN                = "\uE474";
constexpr const char* ICON_SQUARE_ARROW_LEFT  = "\uE074";
constexpr const char* ICON_SQUARE_ARROW_RIGHT = "\uE076";
constexpr const char* ICON_MINUS              = "\uE32A";
constexpr const char* ICON_PLUS               = "\uE3D4";
constexpr const char* ICON_INFO               = "\uE2CE";
constexpr const char* ICON_WIFI_NONE          = "\uE4F0";
constexpr const char* ICON_WIFI_LOW           = "\uE4EC";
constexpr const char* ICON_WIFI_MEDIUM        = "\uE4EE";
constexpr const char* ICON_WIFI_HIGH          = "\uE4EA";
constexpr const char* ICON_ETHERNET           = "\uEDDE";
constexpr const char* ICON_BAT_FULL           = "\uE7C4";
constexpr const char* ICON_BAT_HIGH           = "\uE7C2";
constexpr const char* ICON_BAT_MEDIUM         = "\uE7C0";
constexpr const char* ICON_BAT_LOW            = "\uE7BE";
constexpr const char* ICON_BAT_EMPTY          = "\uE7C6";
constexpr const char* ICON_BAT_CHARGING       = "\uE0BC";
constexpr const char* ICON_STOREFRONT         = "\uE470";
constexpr const char* ICON_CLOUD_DOWN         = "\uE1AC";
constexpr const char* ICON_CLOUD              = "\uE1AA";
constexpr const char* ICON_CLOUD_CHECK        = "\uE1B0";
constexpr const char* ICON_HEART              = "\uE2A8";
constexpr const char* ICON_HEART_BREAK        = "\uEBE8";
constexpr const char* ICON_USER               = "\uE4C2";
constexpr const char* ICON_LIGHTNING          = "\uE2DE";
constexpr const char* ICON_IMAGES             = "\uE836";
constexpr const char* ICON_IMAGE              = "\uE2CA";
constexpr const char* ICON_CPU                = "\uE610";
constexpr const char* ICON_FILE               = "\uE230";
constexpr const char* ICON_FILES              = "\uE710";
constexpr const char* ICON_ARROWS_CLOCKWISE   = "\uE094";
constexpr const char* ICON_ARROWS_LEFT_RIGHT  = "\uE0A0";
constexpr const char* ICON_CARET_LEFT         = "\uE138";
constexpr const char* ICON_CARET_RIGHT        = "\uE13A";
constexpr const char* ICON_EYE                = "\uE220";
constexpr const char* ICON_EYE_SLASH          = "\uE224";
constexpr const char* ICON_SIGN_IN            = "\uE428";
constexpr const char* ICON_STACK              = "\uE466";
constexpr const char* ICON_CHECK              = "\uE182";
constexpr const char* ICON_CHECK_CIRCLE       = "\uE184";
constexpr const char* ICON_X                  = "\uE4F6";
constexpr const char* ICON_WARNING            = "\uE4E0";
constexpr const char* ICON_CIRCLE_NOTCH       = "\uEB44";
constexpr const char* ICON_CLOCK              = "\uE19A";
constexpr const char* ICON_SHIELD_CHECK       = "\uE40C";
constexpr const char* ICON_HARD_DRIVES        = "\uE2A0";
constexpr const char* ICON_DOWNLOAD_SIMPLE    = "\uE20C";
constexpr const char* ICON_LINK               = "\uE2E2";
constexpr const char* ICON_USB                = "\uE956";
constexpr const char* ICON_TERMINAL           = "\uEAE8";
constexpr const char* ICON_KEY                = "\uE2D6";
constexpr const char* ICON_QR_CODE            = "\uE3E6";
constexpr const char* ICON_FUNNEL             = "\uE266";
constexpr const char* ICON_FUNNEL_X           = "\uE26C";
constexpr const char* ICON_SLIDERS            = "\uE434";
constexpr const char* ICON_GEAR               = "\uE270";
constexpr const char* ICON_PLAY               = "\uE3D0";
constexpr const char* ICON_PAUSE              = "\uE39E";
constexpr const char* ICON_STOP               = "\uE46C";
constexpr const char* ICON_TRASH              = "\uE4A6";
constexpr const char* ICON_BROOM              = "\uEC54";
constexpr const char* ICON_CODE               = "\uE1BC";
constexpr const char* ICON_CAMERA             = "\uE10E";
constexpr const char* ICON_SCAN               = "\uEBB6";
constexpr const char* ICON_CARET_UP           = "\uE13C";
constexpr const char* ICON_CARET_DOWN         = "\uE136";
constexpr const char* ICON_PENCIL             = "\uE3B4";
constexpr const char* ICON_KEYBOARD           = "\uE2D8";
constexpr const char* ICON_BACKSPACE          = "\uE0AE";
constexpr const char* ICON_PLUG               = "\uE946";
constexpr const char* ICON_PLUGS              = "\uEB56";
constexpr const char* ICON_PLUGS_CONNECTED    = "\uEB5A";
constexpr const char* ICON_SHIELD             = "\uE40C";

namespace color {

// Naive UI common color tokens, flattened to solid RGB values for LVGL.
namespace light {
constexpr uint32_t kPrimary      = 0x18a058;
constexpr uint32_t kInfo         = 0x2080f0;
constexpr uint32_t kSuccess      = 0x18a058;
constexpr uint32_t kWarning      = 0xf0a020;
constexpr uint32_t kError        = 0xd03050;
constexpr uint32_t kBody         = 0xffffff;
constexpr uint32_t kCard         = 0xffffff;
constexpr uint32_t kAction       = 0xfafafc;
constexpr uint32_t kButton       = 0xf5f5f5;
constexpr uint32_t kBorder       = 0xe0e0e6;
constexpr uint32_t kTextPrimary  = 0x1f2225;
constexpr uint32_t kTextDisabled = 0xc2c2c2;
} // namespace light

namespace dark {
constexpr uint32_t kPrimary      = 0x63e2b7;
constexpr uint32_t kInfo         = 0x70c0e8;
constexpr uint32_t kSuccess      = 0x63e2b7;
constexpr uint32_t kWarning      = 0xf2c97d;
constexpr uint32_t kError        = 0xe88080;
constexpr uint32_t kBody         = 0x101014;
constexpr uint32_t kCard         = 0x18181c;
constexpr uint32_t kAction       = 0x0f0f0f;
constexpr uint32_t kButton       = 0x141414;
constexpr uint32_t kBorder       = 0x3d3d3d;
constexpr uint32_t kTextPrimary  = 0xe6e6e6;
constexpr uint32_t kTextDisabled = 0x616161;
} // namespace dark

} // namespace color

} // namespace view
