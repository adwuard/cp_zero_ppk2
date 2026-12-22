/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "app.h"

#include "i18n.h"

int main() {
    i18n::init_from_system();
    app::Application application;
    return application.run();
}
