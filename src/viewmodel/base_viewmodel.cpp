/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "base_viewmodel.h"

#include "i18n.h"
#include "serial_ports.h"
#include "serial_session.h"

#include "logger.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <memory>

namespace viewmodel {
namespace {

constexpr uint32_t kUiDrainMs = 20;

int wrap_index(int value, int count) {
    if (count <= 0) {
        return 0;
    }
    value %= count;
    if (value < 0) {
        value += count;
    }
    return value;
}

// The CardputerZero Fn layer puts Up/Down/Left/Right on F/X/Z/C; treat those base-layer
// keys as arrows so the arrow layer works without holding or locking Fn.
uint32_t normalize_arrow_key(uint32_t key) {
    switch (key) {
        case 'f':
        case 'F':
            return LV_KEY_UP;
        case 'x':
        case 'X':
            return LV_KEY_DOWN;
        case 'z':
        case 'Z':
            return LV_KEY_LEFT;
        case 'c':
        case 'C':
            return LV_KEY_RIGHT;
        default:
            return key;
    }
}

} // namespace

BaseViewModel::BaseViewModel()
    : title_subject_(model_.app_title()),
      dark_mode_subject_(model_.dark_mode()),
      current_page_subject_(static_cast<int32_t>(model::AppPage::Ppk2)),
      quit_requested_subject_(false),
      nav_rev_subject_(0),
      ppk2_rev_subject_(0) {}

BaseViewModel::~BaseViewModel() {
    shutting_down_.store(true);
    stop_ppk2_storage_timer();
    ppk2_stop_.store(true);
    ppk2_cmd_cv_.notify_all();
    if (ppk2_thread_.joinable()) {
        ppk2_thread_.join();
    }
    if (async_timer_) {
        lv_timer_delete(async_timer_);
        async_timer_ = nullptr;
    }
    {
        std::lock_guard<std::mutex> lock(job_mutex_);
        worker_stop_ = true;
    }
    job_cv_.notify_all();
    if (worker_.joinable()) {
        worker_.join();
    }
    {
        std::lock_guard<std::mutex> lock(ui_mutex_);
        ui_jobs_.clear();
    }
}

// ---------------------------------------------------------------------------
// subjects & simple state
// ---------------------------------------------------------------------------

lv_subject_t* BaseViewModel::title_subject() {
    return title_subject_.native();
}

lv_subject_t* BaseViewModel::dark_mode_subject() {
    return dark_mode_subject_.native();
}

lv_subject_t* BaseViewModel::current_page_subject() {
    return current_page_subject_.native();
}

lv_subject_t* BaseViewModel::quit_requested_subject() {
    return quit_requested_subject_.native();
}

lv_subject_t* BaseViewModel::nav_rev_subject() {
    return nav_rev_subject_.native();
}

lv_subject_t* BaseViewModel::ppk2_rev_subject() {
    return ppk2_rev_subject_.native();
}

bool BaseViewModel::is_dark_mode() const {
    return model_.dark_mode();
}

void BaseViewModel::set_dark_mode(bool enabled) {
    model_.set_dark_mode(enabled);
    dark_mode_subject_.set(enabled);
}

void BaseViewModel::toggle_dark_mode() {
    model_.toggle_dark_mode();
    dark_mode_subject_.set(model_.dark_mode());
}

model::AppPage BaseViewModel::current_page() const {
    return static_cast<model::AppPage>(current_page_subject_.value());
}

void BaseViewModel::request_quit() {
    quit_requested_subject_.set(true);
}

// ---------------------------------------------------------------------------
// async plumbing
// ---------------------------------------------------------------------------

void BaseViewModel::enqueue(std::function<void()> job) {
    {
        std::lock_guard<std::mutex> lock(job_mutex_);
        if (worker_stop_) {
            return;
        }
        jobs_.push_back(std::move(job));
    }
    job_cv_.notify_one();
}

void BaseViewModel::post_ui(std::function<void()> job) {
    if (shutting_down_.load()) {
        return;
    }
    std::lock_guard<std::mutex> lock(ui_mutex_);
    if (shutting_down_.load()) {
        return;
    }
    ui_jobs_.push_back(std::move(job));
}

void BaseViewModel::worker_loop() {
    for (;;) {
        std::function<void()> job;
        {
            std::unique_lock<std::mutex> lock(job_mutex_);
            job_cv_.wait(lock, [this] { return worker_stop_ || !jobs_.empty(); });
            if (worker_stop_) {
                return;
            }
            job = std::move(jobs_.front());
            jobs_.pop_front();
        }
        if (job) {
            job();
        }
    }
}

void BaseViewModel::drain_ui() {
    constexpr std::size_t kMaxJobsPerTick = 24;
    constexpr auto kMaxTimePerTick = std::chrono::milliseconds(8);
    const auto started = std::chrono::steady_clock::now();
    for (std::size_t processed = 0; processed < kMaxJobsPerTick; ++processed) {
        std::function<void()> job;
        {
            std::lock_guard<std::mutex> lock(ui_mutex_);
            if (ui_jobs_.empty()) {
                return;
            }
            job = std::move(ui_jobs_.front());
            ui_jobs_.pop_front();
        }
        if (shutting_down_.load()) {
            return;
        }
        if (job) {
            job();
        }
        if (std::chrono::steady_clock::now() - started >= kMaxTimePerTick) {
            return;
        }
    }
}

void BaseViewModel::async_timer_cb(lv_timer_t* timer) {
    auto* self = static_cast<BaseViewModel*>(lv_timer_get_user_data(timer));
    if (self) {
        self->drain_ui();
        self->ppk2_tick_batch_bump();
    }
}

// ---------------------------------------------------------------------------
// lifecycle
// ---------------------------------------------------------------------------

void BaseViewModel::start() {
    if (started_) {
        return;
    }
    started_ = true;
    worker_ = std::thread(&BaseViewModel::worker_loop, this);
    ppk2_thread_ = std::thread(&BaseViewModel::ppk2_worker_loop, this);
    async_timer_ = lv_timer_create(async_timer_cb, kUiDrainMs, this);
    ppk2_load_settings();
    ppk2_open();
    bump_nav();
}

void BaseViewModel::set_toast_handler(ToastHandler handler, void* user_data) {
    toast_handler_ = handler;
    toast_user_data_ = user_data;
}

// ---------------------------------------------------------------------------
// common helpers
// ---------------------------------------------------------------------------

void BaseViewModel::bump_nav() {
    nav_rev_subject_.set(nav_rev_subject_.value() + 1);
}

void BaseViewModel::bump_ppk2() {
    ppk2_rev_subject_.set(ppk2_rev_subject_.value() + 1);
}

void BaseViewModel::ppk2_tick_batch_bump() {
    if (!ppk2_batch_bump_pending_) {
        return;
    }
    const auto now = std::chrono::steady_clock::now();
    if (now - ppk2_last_batch_bump_ < std::chrono::milliseconds(100)) {
        return;
    }
    ppk2_batch_bump_pending_ = false;
    ppk2_last_batch_bump_ = now;
    bump_ppk2();
}

void BaseViewModel::toast(const std::string& message, ToastTone tone, uint32_t duration_ms) {
    if (toast_handler_) {
        toast_handler_(toast_user_data_, message, tone, duration_ms, false);
    }
}

void BaseViewModel::update_title() {
    title_subject_.set(model_.app_title());
}

void BaseViewModel::set_page(model::AppPage page) {
    model_.set_current_page(page);
    current_page_subject_.set(static_cast<int32_t>(page));
    update_title();
    bump_nav();
}

// ---------------------------------------------------------------------------
// navigation & keys
// ---------------------------------------------------------------------------

NavItem BaseViewModel::nav_item(int index) const {
    NavItem item{"", false, false};
    switch (index) {
        case 0:
            if (ppk2_viewing_log_) {
                item.label = "Exit";
                item.enabled = true;
                item.active = false;
            }
            else {
                item.label = "Out";
                item.enabled = true;
                item.active = ppk2_connected() && ppk2_output_on_;
            }
            break;
        case 1:
            item.label = "Device";
            item.enabled = true;
            break;
        case 2:
            item.label = "Config";
            item.enabled = true;
            break;
        case 3:
            item.label = "View";
            item.enabled = true;
            item.active = ppk2_chart_mode_;
            break;
        case 4:
            item.label = "Logs";
            item.enabled = true;
            break;
        default:
            break;
    }
    return item;
}

void BaseViewModel::on_nav_click(int index) {
    if (index < 0 || index >= 5) {
        return;
    }
    nav_action(index);
}

void BaseViewModel::nav_action(int index) {
    switch (index) {
        case 0:
            if (ppk2_viewing_log_) {
                ppk2_exit_log_view();
            }
            else {
                ppk2_toggle_output();
            }
            break;
        case 1:
            ppk2_toggle_connect();
            break;
        case 2:
            ppk2_open_power_overlay();
            break;
        case 3:
            ppk2_toggle_view_mode();
            break;
        case 4:
            ppk2_open_log_overlay();
            break;
        default:
            break;
    }
}

bool BaseViewModel::is_key_modal() const {
    return ppk2_overlay_ != Ppk2Overlay::None;
}

bool BaseViewModel::handle_key(uint32_t key, bool long_pressed) {
    if (long_pressed) {
        return true;
    }
    if (ppk2_overlay_ != Ppk2Overlay::None) {
        return handle_ppk2_overlay_key(key);
    }
    return handle_ppk2_page_key(key);
}

// ---------------------------------------------------------------------------
// ppk2 power profiler
// ---------------------------------------------------------------------------
namespace {

constexpr std::size_t kPpk2LiveCap = 240000;
constexpr std::size_t kPpk2LoadMaxPoints = 600000;
// Live preview (not logging) drops point resolution to this rate; recording keeps the full
// selected rate and the chart renderer samples it dynamically instead.
constexpr double kPpk2PreviewMaxRateHz = 2000.0;

bool ppk2_write_raw(model::SerialSession* session,
                    const uint8_t* data,
                    std::size_t length,
                    std::string& error) {
    if (!session || !session->is_open()) {
        error = "设备未打开";
        return false;
    }
    error.clear();
    const ssize_t n = session->write_all(data, length, 250, error);
    if (n < 0 || static_cast<std::size_t>(n) != length) {
        if (error.empty()) {
            error = "写入串口失败";
        }
        return false;
    }
    return true;
}

int ppk2_clamp_rate_index(int index) {
    return std::clamp(index, 0, viewmodel::BaseViewModel::kPpk2RateCount - 1);
}

int ppk2_rate_hz_for_index(int index) {
    return model::kPpk2SampleRates[ppk2_clamp_rate_index(index)];
}

bool ppk2_stats_equal_free(const model::Ppk2StorageInfo& a, const model::Ppk2StorageInfo& b) {
    return a.present == b.present && a.writable == b.writable &&
           a.mount_point == b.mount_point && a.log_dir == b.log_dir && a.label == b.label &&
           a.error == b.error;
}

bool ppk2_logs_equal(const std::vector<model::Ppk2LogEntry>& a,
                     const std::vector<model::Ppk2LogEntry>& b) {
    if (a.size() != b.size()) {
        return false;
    }
    for (std::size_t i = 0; i < a.size(); ++i) {
        if (a[i].path != b[i].path || a[i].size_bytes != b[i].size_bytes ||
            a[i].samples != b[i].samples || a[i].mtime_unix != b[i].mtime_unix) {
            return false;
        }
    }
    return true;
}

} // namespace

void BaseViewModel::ppk2_load_settings() {
    ppk2_auto_connect_ = true;
    model::Ppk2Settings settings;
    std::string error;
    if (!model::load_ppk2_settings(settings, error)) {
        LOG_WARN("failed to load ppk2 settings: {}", error);
        ppk2_set_language(i18n::is_chinese() ? 1 : 0);
    }
    else {
        ppk2_vdd_mv_ = std::clamp(settings.vdd_mv, 800, 5000);
        ppk2_rate_index_ = ppk2_clamp_rate_index(settings.rate_index);
        ppk2_draft_vdd_mv_ = ppk2_vdd_mv_;
        ppk2_draft_rate_index_ = ppk2_rate_index_;
        ppk2_auto_connect_ = settings.auto_connect != 0;
        if (settings.dark_mode >= 0) {
            const bool dark = settings.dark_mode != 0;
            if (dark != is_dark_mode()) {
                set_dark_mode(dark);
            }
        }
        ppk2_set_language(settings.language >= 0 ? settings.language
                                                 : (i18n::is_chinese() ? 1 : 0));
    }
    ppk2_language_orig_ = ppk2_language_;
    ppk2_draft_language_ = ppk2_language_;
    ppk2_theme_orig_ = is_dark_mode() ? 1 : 0;
    ppk2_draft_theme_ = ppk2_theme_orig_;
    ppk2_draft_autoconnect_ = ppk2_auto_connect_ ? 1 : 0;
}

void BaseViewModel::ppk2_save_settings() {
    model::Ppk2Settings settings;
    settings.vdd_mv = ppk2_vdd_mv_;
    settings.rate_index = ppk2_rate_index_;
    settings.dark_mode = is_dark_mode() ? 1 : 0;
    settings.language = ppk2_language_;
    settings.auto_connect = ppk2_auto_connect_ ? 1 : 0;
    std::string error;
    if (!model::save_ppk2_settings(settings, error)) {
        LOG_WARN("failed to save ppk2 settings: {}", error);
    }
}

void BaseViewModel::ppk2_set_language(int language) {
    ppk2_language_ = language != 0 ? 1 : 0;
    i18n::set_language(ppk2_language_ != 0 ? i18n::Language::Chinese : i18n::Language::English);
    update_title();
    bump_nav();
    bump_ppk2();
}

uint32_t BaseViewModel::ppk2_revision() const {
    return static_cast<uint32_t>(ppk2_rev_subject_.value());
}

Ppk2Phase BaseViewModel::ppk2_phase() const {
    return ppk2_phase_;
}

std::string BaseViewModel::ppk2_phase_label() const {
    switch (ppk2_phase_) {
        case Ppk2Phase::Connecting:
            return i18n::tr("连接中…", "Connecting...");
        case Ppk2Phase::Idle:
            return i18n::tr("已连接 · 暂停", "Connected · Paused");
        case Ppk2Phase::Streaming:
            return ppk2_viewing_log_ ? i18n::tr("日志", "Log")
                                     : i18n::tr("采集中", "Sampling");
        case Ppk2Phase::Error:
            return i18n::tr("连接失败", "Connection error");
        case Ppk2Phase::Disconnected:
        default:
            return i18n::tr("未连接", "Disconnected");
    }
}

const std::string& BaseViewModel::ppk2_error() const {
    return ppk2_error_;
}

const std::string& BaseViewModel::ppk2_hw() const {
    return ppk2_hw_;
}

bool BaseViewModel::ppk2_connected() const {
    return ppk2_phase_ == Ppk2Phase::Idle || ppk2_phase_ == Ppk2Phase::Streaming;
}

bool BaseViewModel::ppk2_streaming() const {
    return ppk2_streaming_;
}

bool BaseViewModel::ppk2_smu() const {
    return ppk2_smu_;
}

bool BaseViewModel::ppk2_output_on() const {
    return ppk2_output_on_;
}

int BaseViewModel::ppk2_vdd_mv() const {
    return ppk2_vdd_mv_;
}

int BaseViewModel::ppk2_rate_index() const {
    return ppk2_rate_index_;
}

int BaseViewModel::ppk2_rate_hz() const {
    return ppk2_rate_hz_for_index(ppk2_rate_index_);
}

std::string BaseViewModel::ppk2_rate_text() const {
    return model::ppk2_rate_label(ppk2_rate_hz());
}

const std::vector<model::SerialPort>& BaseViewModel::ppk2_ports() const {
    return ppk2_ports_;
}

bool BaseViewModel::ppk2_ports_scanning() const {
    return ppk2_ports_scan_inflight_;
}

int BaseViewModel::ppk2_port_index() const {
    return ppk2_port_index_;
}

std::string BaseViewModel::ppk2_port_name() const {
    if (ppk2_port_index_ >= 0 && ppk2_port_index_ < static_cast<int>(ppk2_ports_.size())) {
        const auto& port = ppk2_ports_[ppk2_port_index_];
        if (!port.short_label.empty()) {
            return port.short_label;
        }
        return port.label.empty() ? port.device : port.label;
    }
    return i18n::tr("未发现串口", "No serial port");
}

bool BaseViewModel::ppk2_port_is_device(int index) const {
    if (index < 0 || index >= static_cast<int>(ppk2_ports_.size())) {
        return false;
    }
    return model::is_ppk2_port(ppk2_ports_[index]);
}

std::size_t BaseViewModel::ppk2_point_count() const {
    if (ppk2_viewing_log_ && ppk2_loaded_) {
        return ppk2_loaded_->points.size();
    }
    return ppk2_live_points_.size();
}

const model::Ppk2Point& BaseViewModel::ppk2_point_at(std::size_t index) const {
    static const model::Ppk2Point kEmpty{model::kPpk2InvalidSample, 0};
    if (ppk2_viewing_log_ && ppk2_loaded_) {
        if (index < ppk2_loaded_->points.size()) {
            return ppk2_loaded_->points[index];
        }
        return kEmpty;
    }
    if (index < ppk2_live_points_.size()) {
        return ppk2_live_points_[index];
    }
    return kEmpty;
}

const model::Ppk2Stats& BaseViewModel::ppk2_stats() const {
    if (ppk2_viewing_log_ && ppk2_loaded_) {
        return ppk2_loaded_->stats;
    }
    return ppk2_live_stats_;
}

double BaseViewModel::ppk2_live_ua() const {
    return ppk2_live_ua_;
}

uint8_t BaseViewModel::ppk2_live_logic() const {
    return ppk2_live_logic_;
}

uint64_t BaseViewModel::ppk2_dropped() const {
    return ppk2_dropped_;
}

bool BaseViewModel::ppk2_viewing_log() const {
    return ppk2_viewing_log_;
}

const std::string& BaseViewModel::ppk2_viewed_name() const {
    return ppk2_viewed_name_;
}

double BaseViewModel::ppk2_point_rate_hz() const {
    if (ppk2_viewing_log_ && ppk2_loaded_) {
        return ppk2_loaded_->point_rate_hz();
    }
    if (ppk2_live_rate_hz_ > 0.0) {
        return ppk2_live_rate_hz_;
    }
    return static_cast<double>(ppk2_rate_hz());
}

bool BaseViewModel::ppk2_logging() const {
    return ppk2_logging_;
}

const std::string& BaseViewModel::ppk2_log_path() const {
    return ppk2_log_path_;
}

const std::string& BaseViewModel::ppk2_log_error() const {
    return ppk2_log_error_;
}

uint64_t BaseViewModel::ppk2_log_samples() const {
    return ppk2_log_samples_;
}

const model::Ppk2StorageInfo& BaseViewModel::ppk2_storage() const {
    return ppk2_storage_;
}

const std::vector<model::Ppk2LogEntry>& BaseViewModel::ppk2_logs() const {
    return ppk2_logs_;
}

bool BaseViewModel::ppk2_loading_log() const {
    return ppk2_loading_log_;
}

bool BaseViewModel::ppk2_chart_mode() const {
    return ppk2_chart_mode_;
}

int BaseViewModel::ppk2_zoom() const {
    return ppk2_zoom_;
}

int BaseViewModel::ppk2_pan() const {
    return ppk2_pan_;
}

int BaseViewModel::ppk2_y_pan() const {
    return ppk2_y_pan_;
}

Ppk2Overlay BaseViewModel::ppk2_overlay() const {
    return ppk2_overlay_;
}

int BaseViewModel::ppk2_port_row() const {
    return ppk2_port_row_;
}

int BaseViewModel::ppk2_power_row() const {
    return ppk2_power_row_;
}

int BaseViewModel::ppk2_draft_smu() const {
    return ppk2_draft_smu_;
}

int BaseViewModel::ppk2_draft_output() const {
    return ppk2_draft_output_;
}

int BaseViewModel::ppk2_draft_vdd_mv() const {
    return ppk2_draft_vdd_mv_;
}

int BaseViewModel::ppk2_draft_rate_index() const {
    return ppk2_draft_rate_index_;
}

int BaseViewModel::ppk2_draft_language() const {
    return ppk2_draft_language_;
}

int BaseViewModel::ppk2_draft_theme() const {
    return ppk2_draft_theme_;
}

int BaseViewModel::ppk2_draft_autoconnect() const {
    return ppk2_draft_autoconnect_;
}

bool BaseViewModel::ppk2_auto_connect() const {
    return ppk2_auto_connect_;
}

int BaseViewModel::ppk2_log_row() const {
    return ppk2_log_row_;
}

bool BaseViewModel::ppk2_log_delete_confirm() const {
    return ppk2_log_delete_confirm_;
}

int BaseViewModel::ppk2_log_delete_option() const {
    return ppk2_log_delete_option_;
}

const std::string& BaseViewModel::ppk2_log_delete_name() const {
    return ppk2_log_delete_name_;
}

int BaseViewModel::ppk2_confirm_option() const {
    return ppk2_confirm_option_;
}

void BaseViewModel::ppk2_request_ports_scan(bool autoconnect) {
    if (autoconnect && ppk2_auto_connect_) {
        ppk2_ports_autoconnect_ = true;
    }
    if (ppk2_ports_scan_inflight_) {
        bump_ppk2();
        return;
    }
    ppk2_ports_scan_inflight_ = true;
    const uint32_t pgen = ++ppk2_ports_gen_;
    bump_ppk2();
    enqueue([this, pgen] {
        auto ports = model::list_serial_ports();
        post_ui([this, pgen, ports = std::move(ports)]() mutable {
            ppk2_apply_ports(std::move(ports), pgen);
        });
    });
}

void BaseViewModel::ppk2_apply_ports(std::vector<model::SerialPort> ports, uint32_t gen) {
    ppk2_ports_scan_inflight_ = false;
    if (gen != ppk2_ports_gen_ || shutting_down_.load()) {
        return;
    }
    std::string wanted;
    if (ppk2_port_index_ >= 0 && ppk2_port_index_ < static_cast<int>(ppk2_ports_.size())) {
        wanted = ppk2_ports_[ppk2_port_index_].device;
    }
    ppk2_ports_ = std::move(ports);
    int chosen = -1;
    if (!ppk2_last_good_device_.empty()) {
        for (int i = 0; i < static_cast<int>(ppk2_ports_.size()); ++i) {
            if (ppk2_ports_[i].device == ppk2_last_good_device_) {
                chosen = i;
                break;
            }
        }
    }
    if (chosen < 0 && !wanted.empty()) {
        for (int i = 0; i < static_cast<int>(ppk2_ports_.size()); ++i) {
            if (ppk2_ports_[i].device == wanted) {
                chosen = i;
                break;
            }
        }
    }
    if (chosen < 0) {
        for (int i = 0; i < static_cast<int>(ppk2_ports_.size()); ++i) {
            if (model::is_ppk2_port(ppk2_ports_[i])) {
                chosen = i;
                break;
            }
        }
    }
    ppk2_port_index_ = chosen < 0 ? 0 : chosen;
    if (ppk2_overlay_ == Ppk2Overlay::Ports && !ppk2_ports_.empty()) {
        ppk2_port_row_ = ppk2_port_index_;
    }
    if (ppk2_ports_toast_) {
        ppk2_ports_toast_ = false;
        bool has_ppk2 = false;
        for (int i = 0; i < static_cast<int>(ppk2_ports_.size()); ++i) {
            if (ppk2_port_is_device(i)) {
                has_ppk2 = true;
                break;
            }
        }
        if (ppk2_ports_.empty()) {
            toast(i18n::tr("未发现串口设备", "No serial device found"), ToastTone::Warning, 1600);
        }
        else if (has_ppk2) {
            toast(i18n::tr("已发现 Nordic PPK2", "Nordic PPK2 detected"), ToastTone::Success, 1600);
        }
        else {
            toast(i18n::tr("已刷新串口列表", "Serial port list refreshed"), ToastTone::Default,
                  1400);
        }
    }
    if (ppk2_ports_autoconnect_) {
        ppk2_ports_autoconnect_ = false;
        if (model_.current_page() == model::AppPage::Ppk2 &&
            (ppk2_phase_ == Ppk2Phase::Disconnected || ppk2_phase_ == Ppk2Phase::Error) &&
            !ppk2_viewing_log_) {
            int target = -1;
            if (ppk2_port_index_ >= 0 &&
                ppk2_port_index_ < static_cast<int>(ppk2_ports_.size()) &&
                model::is_ppk2_port(ppk2_ports_[ppk2_port_index_])) {
                target = ppk2_port_index_;
            }
            else {
                for (int i = 0; i < static_cast<int>(ppk2_ports_.size()); ++i) {
                    if (model::is_ppk2_port(ppk2_ports_[i])) {
                        target = i;
                        break;
                    }
                }
            }
            if (target >= 0) {
                ppk2_connect_index(target);
            }
        }
    }
    bump_ppk2();
}

void BaseViewModel::ppk2_refresh_ports() {
    ppk2_ports_toast_ = true;
    ppk2_request_ports_scan(false);
}

void BaseViewModel::ppk2_open_ports_picker() {
    ppk2_overlay_ = Ppk2Overlay::Ports;
    ppk2_port_row_ = ppk2_ports_.empty()
                         ? 0
                         : std::clamp(ppk2_port_index_, 0,
                                      static_cast<int>(ppk2_ports_.size()) - 1);
    ppk2_request_ports_scan(false);
    bump_ppk2();
}

void BaseViewModel::ppk2_open_port_overlay() {
    ppk2_open_ports_picker();
}

void BaseViewModel::ppk2_open() {
    set_page(model::AppPage::Ppk2);
    ppk2_overlay_ = Ppk2Overlay::None;
    ppk2_chart_mode_ = false;
    ppk2_zoom_ = 0;
    ppk2_pan_ = 0;
    ppk2_y_pan_ = 0;
    ppk2_load_gen_++;
    ppk2_loading_log_ = false;
    ppk2_viewing_log_ = false;
    ppk2_loaded_.reset();
    ppk2_viewed_name_.clear();
    ppk2_draft_vdd_mv_ = ppk2_vdd_mv_;
    ppk2_draft_rate_index_ = ppk2_rate_index_;
    ppk2_draft_language_ = ppk2_language_;
    ppk2_draft_theme_ = is_dark_mode() ? 1 : 0;
    ppk2_draft_autoconnect_ = ppk2_auto_connect_ ? 1 : 0;
    const bool want_auto = ppk2_auto_connect_ && (ppk2_phase_ == Ppk2Phase::Disconnected ||
                                                  ppk2_phase_ == Ppk2Phase::Error);
    ppk2_request_ports_scan(want_auto);
    ppk2_request_storage_scan();
    start_ppk2_storage_timer();
    bump_ppk2();
    bump_nav();
}

void BaseViewModel::ppk2_connect_index(int index) {
    if (index < 0 || index >= static_cast<int>(ppk2_ports_.size())) {
        toast(i18n::tr("未发现串口设备，按 R 刷新", "No serial port found — press R to refresh"),
              ToastTone::Warning, 1800);
        bump_ppk2();
        return;
    }
    const std::string device = ppk2_ports_[index].device;
    ppk2_port_index_ = index;
    const uint32_t gen = ++ppk2_conn_gen_;
    ppk2_epoch_.fetch_add(1);
    ppk2_phase_ = Ppk2Phase::Connecting;
    ppk2_error_.clear();
    ppk2_hw_.clear();
    ppk2_streaming_ = false;
    ppk2_output_on_ = false;
    ppk2_logging_ = false;
    ppk2_log_req_ = ++ppk2_log_seq_;
    ppk2_log_path_.clear();
    ppk2_log_error_.clear();
    ppk2_log_samples_ = 0;
    ppk2_overlay_ = Ppk2Overlay::None;
    ppk2_loading_log_ = false;
    ppk2_load_gen_++;
    ppk2_viewing_log_ = false;
    ppk2_loaded_.reset();
    ppk2_viewed_name_.clear();
    ppk2_live_points_.clear();
    ppk2_live_stats_ = model::Ppk2Stats{};
    ppk2_live_sum_ua_ = 0.0;
    ppk2_live_valid_dt_ = 0.0;
    ppk2_live_rate_hz_ = 0.0;
    ppk2_live_ua_ = 0.0;
    ppk2_live_logic_ = 0;
    ppk2_dropped_ = 0;

    Ppk2Command cmd;
    cmd.type = Ppk2Command::Type::Connect;
    cmd.gen = gen;
    cmd.value = ppk2_smu_ ? 1 : 0;
    cmd.vdd_mv = ppk2_vdd_mv_;
    cmd.rate_index = ppk2_rate_index_;
    cmd.device = device;
    for (int i = 0; i < static_cast<int>(ppk2_ports_.size()); ++i) {
        if (i == index) {
            continue;
        }
        if (model::is_ppk2_port(ppk2_ports_[i])) {
            cmd.alternates.push_back(ppk2_ports_[i].device);
        }
    }
    ppk2_push(std::move(cmd));
    bump_ppk2();
    bump_nav();
}

void BaseViewModel::ppk2_disconnect() {
    const bool was_logging = ppk2_logging_;
    ppk2_conn_gen_++;
    ppk2_epoch_.fetch_add(1);
    ppk2_log_req_ = ++ppk2_log_seq_;
    ppk2_phase_ = Ppk2Phase::Disconnected;
    ppk2_error_.clear();
    ppk2_hw_.clear();
    ppk2_streaming_ = false;
    ppk2_output_on_ = false;
    ppk2_logging_ = false;
    ppk2_log_error_.clear();
    ppk2_overlay_ = Ppk2Overlay::None;
    Ppk2Command cmd;
    cmd.type = Ppk2Command::Type::Disconnect;
    cmd.gen = ppk2_conn_gen_;
    ppk2_push(std::move(cmd));
    if (was_logging) {
        ppk2_request_storage_scan();
    }
    bump_ppk2();
    bump_nav();
}

void BaseViewModel::ppk2_toggle_connect() {
    if (ppk2_phase_ == Ppk2Phase::Idle || ppk2_phase_ == Ppk2Phase::Streaming ||
        ppk2_phase_ == Ppk2Phase::Connecting) {
        ppk2_disconnect();
        return;
    }
    ppk2_open_ports_picker();
}

void BaseViewModel::ppk2_toggle_output() {
    if (!ppk2_connected()) {
        toast(i18n::tr("请先连接 PPK2", "Connect a PPK2 first"), ToastTone::Warning, 1600);
        return;
    }
    if (ppk2_output_on_) {
        ppk2_apply_output(false);
        return;
    }
    if (!ppk2_smu_) {
        toast(i18n::tr("安培表模式无法开关输出，按 Config 切回 SMU",
                       "Amp meter mode — switch to SMU in Config"),
              ToastTone::Warning, 2200);
        return;
    }
    ppk2_confirm_option_ = 1;
    ppk2_overlay_ = Ppk2Overlay::Output;
    bump_ppk2();
}

void BaseViewModel::ppk2_apply_output(bool on) {
    if (!ppk2_connected() || !ppk2_smu_) {
        bump_ppk2();
        bump_nav();
        return;
    }
    if (on == ppk2_output_on_) {
        bump_ppk2();
        bump_nav();
        return;
    }
    Ppk2Command cmd;
    cmd.type = Ppk2Command::Type::SetOutput;
    cmd.gen = ppk2_conn_gen_;
    cmd.value = on ? 1 : 0;
    ppk2_push(std::move(cmd));
    ppk2_output_on_ = on;
    ppk2_draft_smu_ = 1;
    ppk2_draft_output_ = on ? 1 : 0;
    ppk2_draft_vdd_mv_ = ppk2_vdd_mv_;
    ppk2_draft_rate_index_ = ppk2_rate_index_;
    toast(on ? std::string(i18n::tr("DUT 输出已开启", "DUT output ON"))
             : std::string(i18n::tr("DUT 输出已关闭", "DUT output OFF")),
          on ? ToastTone::Success : ToastTone::Default, 1600);
    bump_ppk2();
    bump_nav();
}

void BaseViewModel::ppk2_push(Ppk2Command command) {
    {
        std::lock_guard<std::mutex> lock(ppk2_cmd_mutex_);
        if (ppk2_stop_.load()) {
            return;
        }
        ppk2_cmds_.push_back(std::move(command));
    }
    ppk2_cmd_cv_.notify_one();
}

void BaseViewModel::ppk2_open_power_overlay() {
    ppk2_draft_smu_ = ppk2_smu_ ? 1 : 0;
    ppk2_draft_output_ = ppk2_output_on_ ? 1 : 0;
    ppk2_draft_vdd_mv_ = ppk2_vdd_mv_;
    ppk2_draft_rate_index_ = ppk2_rate_index_;
    ppk2_draft_language_ = ppk2_language_;
    ppk2_language_orig_ = ppk2_language_;
    ppk2_draft_theme_ = is_dark_mode() ? 1 : 0;
    ppk2_theme_orig_ = ppk2_draft_theme_;
    ppk2_draft_autoconnect_ = ppk2_auto_connect_ ? 1 : 0;
    ppk2_power_row_ = 0;
    ppk2_overlay_ = Ppk2Overlay::Power;
    bump_ppk2();
    bump_nav();
}

void BaseViewModel::ppk2_open_log_overlay() {
    ppk2_overlay_ = Ppk2Overlay::Log;
    ppk2_cancel_log_delete();
    if (!ppk2_logs_.empty()) {
        ppk2_log_row_ =
            std::clamp(ppk2_log_row_, 0, static_cast<int>(ppk2_logs_.size()) - 1);
    }
    else {
        ppk2_log_row_ = 0;
    }
    ppk2_request_storage_scan();
    bump_ppk2();
}

void BaseViewModel::ppk2_close_overlay() {
    ppk2_overlay_ = Ppk2Overlay::None;
    ppk2_cancel_log_delete();
    bump_ppk2();
}

void BaseViewModel::ppk2_toggle_view_mode() {
    ppk2_chart_mode_ = !ppk2_chart_mode_;
    bump_ppk2();
    bump_nav();
}

void BaseViewModel::ppk2_toggle_stream() {
    if (ppk2_viewing_log_) {
        ppk2_exit_log_view();
        return;
    }
    if (!ppk2_connected()) {
        ppk2_open_ports_picker();
        return;
    }
    Ppk2Command cmd;
    cmd.gen = ppk2_conn_gen_;
    if (ppk2_streaming_) {
        if (ppk2_logging_) {
            ppk2_stop_logging_async();
        }
        cmd.type = Ppk2Command::Type::StopStream;
        ppk2_streaming_ = false;
        ppk2_phase_ = Ppk2Phase::Idle;
    }
    else {
        cmd.type = Ppk2Command::Type::StartStream;
        ppk2_streaming_ = true;
        ppk2_phase_ = Ppk2Phase::Streaming;
    }
    ppk2_push(std::move(cmd));
    bump_ppk2();
    bump_nav();
}

void BaseViewModel::ppk2_clear_live() {
    if (ppk2_viewing_log_) {
        ppk2_exit_log_view();
        return;
    }
    ppk2_epoch_.fetch_add(1);
    ppk2_live_points_.clear();
    ppk2_live_stats_ = model::Ppk2Stats{};
    ppk2_live_sum_ua_ = 0.0;
    ppk2_live_valid_dt_ = 0.0;
    ppk2_live_rate_hz_ = 0.0;
    ppk2_live_ua_ = 0.0;
    ppk2_live_logic_ = 0;
    ppk2_dropped_ = 0;
    bump_ppk2();
}

void BaseViewModel::ppk2_reset_device() {
    if (!ppk2_connected()) {
        ppk2_refresh_ports();
        return;
    }
    if (ppk2_port_index_ < 0 || ppk2_port_index_ >= static_cast<int>(ppk2_ports_.size())) {
        toast(i18n::tr("未找到设备串口", "Device port not found"), ToastTone::Error, 1800);
        return;
    }
    const std::string device = ppk2_ports_[ppk2_port_index_].device;
    if (ppk2_logging_) {
        ppk2_log_req_ = ++ppk2_log_seq_;
        ppk2_logging_ = false;
    }
    ppk2_epoch_.fetch_add(1);
    ppk2_live_points_.clear();
    ppk2_live_stats_ = model::Ppk2Stats{};
    ppk2_live_sum_ua_ = 0.0;
    ppk2_live_valid_dt_ = 0.0;
    ppk2_live_rate_hz_ = 0.0;
    ppk2_live_ua_ = 0.0;
    ppk2_live_logic_ = 0;
    ppk2_dropped_ = 0;
    ppk2_viewing_log_ = false;
    ppk2_loaded_.reset();
    ppk2_viewed_name_.clear();
    ppk2_loading_log_ = false;
    ppk2_load_gen_++;
    ppk2_overlay_ = Ppk2Overlay::None;
    ppk2_phase_ = Ppk2Phase::Connecting;
    ppk2_error_.clear();
    ppk2_hw_.clear();
    ppk2_streaming_ = false;
    ppk2_output_on_ = false;
    Ppk2Command cmd;
    cmd.type = Ppk2Command::Type::Reset;
    cmd.gen = ppk2_conn_gen_;
    cmd.value = ppk2_smu_ ? 1 : 0;
    cmd.vdd_mv = ppk2_vdd_mv_;
    cmd.rate_index = ppk2_rate_index_;
    cmd.device = device;
    for (int i = 0; i < static_cast<int>(ppk2_ports_.size()); ++i) {
        if (i == ppk2_port_index_) {
            continue;
        }
        if (model::is_ppk2_port(ppk2_ports_[i])) {
            cmd.alternates.push_back(ppk2_ports_[i].device);
        }
    }
    ppk2_push(std::move(cmd));
    bump_ppk2();
    bump_nav();
}

void BaseViewModel::ppk2_stop_logging_async() {
    const uint32_t req = ++ppk2_log_seq_;
    ppk2_log_req_ = req;
    ppk2_logging_ = false;
    Ppk2Command cmd;
    cmd.type = Ppk2Command::Type::StopLog;
    cmd.gen = ppk2_conn_gen_;
    cmd.req = req;
    ppk2_push(std::move(cmd));
}

void BaseViewModel::ppk2_toggle_logging() {
    if (ppk2_logging_) {
        ppk2_stop_logging_async();
        bump_ppk2();
        return;
    }
    if (!ppk2_connected()) {
        toast(i18n::tr("请先连接 PPK2", "Connect a PPK2 first"), ToastTone::Warning, 1600);
        return;
    }
    if (!ppk2_storage_.available()) {
        const std::string reason =
            ppk2_storage_.present
                ? std::string(i18n::tr("存储目录只读或无法写入", "Storage is read-only or not writable"))
                : std::string(i18n::tr("应用空间不可用", "App space unavailable"));
        toast(reason, ToastTone::Error, 2200);
        ppk2_request_storage_scan();
        return;
    }
    if (ppk2_viewing_log_) {
        ppk2_exit_log_view();
    }
    if (!ppk2_streaming_) {
        ppk2_streaming_ = true;
        ppk2_phase_ = Ppk2Phase::Streaming;
        Ppk2Command stream_cmd;
        stream_cmd.type = Ppk2Command::Type::StartStream;
        stream_cmd.gen = ppk2_conn_gen_;
        ppk2_push(std::move(stream_cmd));
    }
    const uint32_t req = ++ppk2_log_seq_;
    ppk2_log_req_ = req;
    ppk2_logging_ = true;
    ppk2_log_path_.clear();
    ppk2_log_error_.clear();
    ppk2_log_samples_ = 0;
    Ppk2Command cmd;
    cmd.type = Ppk2Command::Type::StartLog;
    cmd.gen = ppk2_conn_gen_;
    cmd.req = req;
    cmd.log_dir = ppk2_storage_.log_dir;
    ppk2_push(std::move(cmd));
    bump_ppk2();
    bump_nav();
}

void BaseViewModel::ppk2_cycle_rate(int delta) {
    const int next = std::clamp(ppk2_rate_index_ + delta, 0, kPpk2RateCount - 1);
    if (next == ppk2_rate_index_) {
        return;
    }
    if (!ppk2_connected()) {
        ppk2_rate_index_ = next;
        ppk2_draft_rate_index_ = next;
        ppk2_save_settings();
        bump_ppk2();
        return;
    }
    if (ppk2_logging_) {
        ppk2_stop_logging_async();
    }
    ppk2_epoch_.fetch_add(1);
    ppk2_live_points_.clear();
    ppk2_live_stats_ = model::Ppk2Stats{};
    ppk2_live_sum_ua_ = 0.0;
    ppk2_live_valid_dt_ = 0.0;
    ppk2_live_rate_hz_ = 0.0;
    ppk2_live_ua_ = 0.0;
    ppk2_live_logic_ = 0;
    ppk2_dropped_ = 0;
    ppk2_rate_index_ = next;
    ppk2_draft_rate_index_ = next;
    Ppk2Command cmd;
    cmd.type = Ppk2Command::Type::SetRate;
    cmd.gen = ppk2_conn_gen_;
    cmd.value = next;
    ppk2_push(std::move(cmd));
    ppk2_save_settings();
    toast(std::string(i18n::tr("采样率 ", "Rate ")) + ppk2_rate_text(), ToastTone::Default, 1200);
    bump_ppk2();
}

void BaseViewModel::ppk2_apply_power_drafts() {
    ppk2_overlay_ = Ppk2Overlay::None;
    const bool new_smu = ppk2_draft_smu_ != 0;
    const int new_output = new_smu ? (ppk2_draft_output_ != 0 ? 1 : 0) : 0;
    const int new_vdd = std::clamp(ppk2_draft_vdd_mv_, 800, 5000);
    const int new_rate = std::clamp(ppk2_draft_rate_index_, 0, kPpk2RateCount - 1);
    const bool new_auto_connect = ppk2_draft_autoconnect_ != 0;

    if ((ppk2_draft_theme_ != 0) != is_dark_mode()) {
        set_dark_mode(ppk2_draft_theme_ != 0);
    }
    if (ppk2_draft_language_ != ppk2_language_) {
        ppk2_set_language(ppk2_draft_language_);
    }
    const bool auto_connect_changed = new_auto_connect != ppk2_auto_connect_;
    ppk2_auto_connect_ = new_auto_connect;
    const bool auto_connect_requested =
        auto_connect_changed && ppk2_auto_connect_ && !ppk2_connected() && !ppk2_viewing_log_;

    if (!ppk2_connected()) {
        ppk2_smu_ = new_smu;
        ppk2_output_on_ = false;
        ppk2_vdd_mv_ = new_vdd;
        ppk2_rate_index_ = new_rate;
        ppk2_draft_vdd_mv_ = new_vdd;
        ppk2_draft_rate_index_ = new_rate;
        ppk2_save_settings();
        if (auto_connect_requested) {
            ppk2_request_ports_scan(true);
        }
        toast(i18n::tr("设置已保存", "Settings saved"), ToastTone::Success, 1500);
        bump_ppk2();
        bump_nav();
        return;
    }

    const bool mode_changed = new_smu != ppk2_smu_;
    const bool output_changed =
        new_smu && !mode_changed && (new_output != (ppk2_output_on_ ? 1 : 0));
    const bool vdd_changed = new_vdd != ppk2_vdd_mv_;
    const bool rate_changed = new_rate != ppk2_rate_index_;

    if (ppk2_logging_ && (mode_changed || vdd_changed || rate_changed)) {
        ppk2_stop_logging_async();
    }
    if (mode_changed) {
        Ppk2Command cmd;
        cmd.type = Ppk2Command::Type::SetMode;
        cmd.gen = ppk2_conn_gen_;
        cmd.value = new_smu ? 1 : 0;
        ppk2_push(std::move(cmd));
    }
    if (new_smu && (mode_changed ? new_output != 0 : output_changed)) {
        Ppk2Command cmd;
        cmd.type = Ppk2Command::Type::SetOutput;
        cmd.gen = ppk2_conn_gen_;
        cmd.value = new_output;
        ppk2_push(std::move(cmd));
    }
    if (vdd_changed) {
        Ppk2Command cmd;
        cmd.type = Ppk2Command::Type::SetRegulator;
        cmd.gen = ppk2_conn_gen_;
        cmd.value = new_vdd;
        ppk2_push(std::move(cmd));
    }
    if (rate_changed) {
        ppk2_epoch_.fetch_add(1);
        ppk2_live_points_.clear();
        ppk2_live_stats_ = model::Ppk2Stats{};
        ppk2_live_sum_ua_ = 0.0;
        ppk2_live_valid_dt_ = 0.0;
        ppk2_live_rate_hz_ = 0.0;
        ppk2_live_ua_ = 0.0;
        ppk2_live_logic_ = 0;
        ppk2_dropped_ = 0;
        Ppk2Command cmd;
        cmd.type = Ppk2Command::Type::SetRate;
        cmd.gen = ppk2_conn_gen_;
        cmd.value = new_rate;
        ppk2_push(std::move(cmd));
    }

    ppk2_smu_ = new_smu;
    ppk2_output_on_ = new_smu && (new_output != 0);
    ppk2_vdd_mv_ = new_vdd;
    ppk2_rate_index_ = new_rate;
    ppk2_draft_vdd_mv_ = new_vdd;
    ppk2_draft_rate_index_ = new_rate;
    ppk2_save_settings();
    toast(i18n::tr("设置已应用", "Settings applied"), ToastTone::Success, 1600);
    bump_ppk2();
    bump_nav();
}

void BaseViewModel::ppk2_chart_zoom(int delta) {
    if (delta == 0) {
        return;
    }
    const int next = std::clamp(ppk2_zoom_ + delta, 0, 5);
    if (next == ppk2_zoom_) {
        return;
    }
    ppk2_zoom_ = next;
    if (next == 0) {
        ppk2_pan_ = 0;
        ppk2_y_pan_ = 0;
    }
    else if (!ppk2_viewing_log_) {
        ppk2_pan_ = 1000;
    }
    bump_ppk2();
}

void BaseViewModel::ppk2_chart_pan(int delta) {
    if (ppk2_zoom_ <= 0 || delta == 0) {
        return;
    }
    const int next = std::clamp(ppk2_pan_ + delta * 80, 0, 1000);
    if (next == ppk2_pan_) {
        return;
    }
    ppk2_pan_ = next;
    bump_ppk2();
}

void BaseViewModel::ppk2_chart_y_scroll(int delta) {
    if (delta == 0) {
        return;
    }
    const int next = std::clamp(ppk2_y_pan_ + delta * 20, -80, 80);
    if (next == ppk2_y_pan_) {
        return;
    }
    ppk2_y_pan_ = next;
    bump_ppk2();
}

void BaseViewModel::ppk2_chart_fit() {
    if (ppk2_zoom_ == 0 && ppk2_pan_ == 0 && ppk2_y_pan_ == 0) {
        return;
    }
    ppk2_zoom_ = 0;
    ppk2_pan_ = 0;
    ppk2_y_pan_ = 0;
    bump_ppk2();
}

void BaseViewModel::ppk2_exit_log_view() {
    if (!ppk2_viewing_log_) {
        return;
    }
    ppk2_viewing_log_ = false;
    ppk2_loaded_.reset();
    ppk2_viewed_name_.clear();
    bump_ppk2();
    bump_nav();
}

void BaseViewModel::ppk2_request_storage_scan() {
    if (ppk2_scan_inflight_) {
        ppk2_scan_pending_ = true;
        return;
    }
    ppk2_scan_inflight_ = true;
    ppk2_scan_pending_ = false;
    const uint32_t sgen = ++ppk2_storage_gen_;
    enqueue([this, sgen] {
        model::Ppk2StorageInfo info = model::detect_ppk2_storage();
        std::vector<model::Ppk2LogEntry> logs;
        if (info.present) {
            logs = model::list_ppk2_logs(info.log_dir);
        }
        post_ui([this, sgen, info, logs = std::move(logs)]() mutable {
            ppk2_scan_inflight_ = false;
            if (shutting_down_.load()) {
                return;
            }
            if (sgen == ppk2_storage_gen_ && model_.current_page() == model::AppPage::Ppk2) {
                ppk2_apply_storage(info, logs);
            }
            if (ppk2_scan_pending_) {
                ppk2_scan_pending_ = false;
                ppk2_request_storage_scan();
            }
        });
    });
}

void BaseViewModel::ppk2_refresh_storage() {
    ppk2_request_storage_scan();
    bump_ppk2();
}

void BaseViewModel::ppk2_apply_storage(const model::Ppk2StorageInfo& info,
                                       const std::vector<model::Ppk2LogEntry>& logs) {
    const bool changed = !ppk2_stats_equal_free(ppk2_storage_, info) ||
                         !ppk2_logs_equal(ppk2_logs_, logs);
    ppk2_storage_ = info;
    ppk2_logs_ = logs;
    if (!ppk2_logs_.empty()) {
        ppk2_log_row_ = std::clamp(ppk2_log_row_, 0, static_cast<int>(ppk2_logs_.size()) - 1);
    }
    else {
        ppk2_log_row_ = 0;
    }
    if (ppk2_log_delete_confirm_) {
        const bool still_present =
            std::any_of(ppk2_logs_.begin(), ppk2_logs_.end(), [this](const model::Ppk2LogEntry& e) {
                return e.path == ppk2_log_delete_path_;
            });
        if (!still_present) {
            ppk2_cancel_log_delete();
        }
    }
    if (ppk2_logging_ && !info.available()) {
        toast(i18n::tr("存储不可用，已停止记录", "Storage unavailable, logging stopped"),
              ToastTone::Error, 2600);
        ppk2_stop_logging_async();
        bump_ppk2();
        return;
    }
    if (changed) {
        bump_ppk2();
    }
}

void BaseViewModel::ppk2_load_selected_log() {
    if (ppk2_loading_log_) {
        return;
    }
    if (ppk2_logging_) {
        toast(i18n::tr("正在记录，请先按 L 停止", "Logging — press L to stop first"),
              ToastTone::Warning, 2000);
        return;
    }
    if (ppk2_logs_.empty()) {
        toast(i18n::tr("暂无可读取的日志", "No logs to open yet"), ToastTone::Default, 1500);
        return;
    }
    const int idx = std::clamp(ppk2_log_row_, 0, static_cast<int>(ppk2_logs_.size()) - 1);
    const model::Ppk2LogEntry entry = ppk2_logs_[idx];
    if (!entry.valid) {
        toast(i18n::tr("日志文件无效", "Invalid log file"), ToastTone::Error, 1800);
        return;
    }
    const uint32_t lgen = ++ppk2_load_gen_;
    ppk2_loading_log_ = true;
    bump_ppk2();
    enqueue([this, lgen, path = entry.path, name = entry.name] {
        auto data = std::make_shared<model::Ppk2LogData>();
        std::string error;
        const bool ok = model::load_ppk2_log(path, *data, error, kPpk2LoadMaxPoints);
        if (!ok) {
            data.reset();
        }
        post_ui([this, lgen, ok, data, name, error] {
            ppk2_apply_loaded(lgen, ok, data, name, error);
        });
    });
}

void BaseViewModel::ppk2_request_delete_log() {
    if (ppk2_logging_) {
        toast(i18n::tr("正在记录，请先按 L 停止", "Logging — press L to stop first"),
              ToastTone::Warning, 2000);
        return;
    }
    if (ppk2_logs_.empty()) {
        toast(i18n::tr("暂无可删除的日志", "No logs to delete yet"), ToastTone::Default, 1500);
        return;
    }
    const int idx = std::clamp(ppk2_log_row_, 0, static_cast<int>(ppk2_logs_.size()) - 1);
    const model::Ppk2LogEntry& entry = ppk2_logs_[idx];
    ppk2_log_delete_path_ = entry.path;
    ppk2_log_delete_name_ = entry.name;
    ppk2_log_delete_option_ = 0;
    ppk2_log_delete_confirm_ = true;
    bump_ppk2();
}

void BaseViewModel::ppk2_cancel_log_delete() {
    ppk2_log_delete_confirm_ = false;
    ppk2_log_delete_option_ = 0;
    ppk2_log_delete_path_.clear();
    ppk2_log_delete_name_.clear();
}

void BaseViewModel::ppk2_confirm_delete_log() {
    const std::string path = ppk2_log_delete_path_;
    const std::string name = ppk2_log_delete_name_;
    ppk2_cancel_log_delete();
    if (path.empty()) {
        bump_ppk2();
        return;
    }
    enqueue([this, path, name] {
        std::string error;
        const bool ok = model::delete_ppk2_log(path, error);
        post_ui([this, ok, path, name, error] {
            if (shutting_down_.load()) {
                return;
            }
            if (ok) {
                auto& logs = ppk2_logs_;
                logs.erase(std::remove_if(logs.begin(), logs.end(),
                                          [&path](const model::Ppk2LogEntry& e) {
                                              return e.path == path;
                                          }),
                           logs.end());
                if (!logs.empty()) {
                    ppk2_log_row_ =
                        std::clamp(ppk2_log_row_, 0, static_cast<int>(logs.size()) - 1);
                }
                else {
                    ppk2_log_row_ = 0;
                }
                if (ppk2_viewing_log_ && ppk2_viewed_name_ == name) {
                    ppk2_exit_log_view();
                }
                toast(std::string(i18n::tr("已删除 ", "Deleted ")) + name, ToastTone::Success,
                      1600);
            }
            else {
                toast(std::string(i18n::tr("删除失败：", "Delete failed: ")) +
                          (error.empty() ? std::string(i18n::tr("未知错误", "Unknown error"))
                                         : error),
                      ToastTone::Error, 2200);
            }
            ppk2_request_storage_scan();
            bump_ppk2();
        });
    });
}

void BaseViewModel::ppk2_apply_loaded(uint32_t load_gen,
                                      bool ok,
                                      std::shared_ptr<model::Ppk2LogData> data,
                                      const std::string& name,
                                      const std::string& error) {
    if (load_gen != ppk2_load_gen_ || shutting_down_.load()) {
        return;
    }
    ppk2_loading_log_ = false;
    if (!ok || !data) {
        toast(std::string(i18n::tr("载入日志失败：", "Failed to open log: ")) +
                  (error.empty() ? std::string(i18n::tr("未知错误", "Unknown error")) : error),
              ToastTone::Error, 2400);
        bump_ppk2();
        return;
    }
    ppk2_loaded_ = std::move(data);
    ppk2_viewing_log_ = true;
    ppk2_viewed_name_ = name;
    ppk2_chart_mode_ = true;
    ppk2_zoom_ = 0;
    ppk2_pan_ = 0;
    ppk2_y_pan_ = 0;
    ppk2_overlay_ = Ppk2Overlay::None;
    ppk2_cancel_log_delete();
    toast(std::string(i18n::tr("已载入日志 ", "Loaded log ")) + name, ToastTone::Success, 1800);
    bump_ppk2();
    bump_nav();
}

void BaseViewModel::start_ppk2_storage_timer() {
    if (ppk2_storage_timer_) {
        return;
    }
    ppk2_storage_timer_ = lv_timer_create(ppk2_storage_timer_cb, 2500, this);
}

void BaseViewModel::stop_ppk2_storage_timer() {
    if (ppk2_storage_timer_) {
        lv_timer_delete(ppk2_storage_timer_);
        ppk2_storage_timer_ = nullptr;
    }
}

void BaseViewModel::ppk2_storage_timer_cb(lv_timer_t* timer) {
    auto* self = static_cast<BaseViewModel*>(lv_timer_get_user_data(timer));
    if (!self || self->shutting_down_.load()) {
        return;
    }
    if (self->model_.current_page() != model::AppPage::Ppk2) {
        return;
    }
    self->ppk2_request_storage_scan();
}

bool BaseViewModel::handle_ppk2_overlay_key(uint32_t key) {
    key = normalize_arrow_key(key);
    switch (ppk2_overlay_) {
        case Ppk2Overlay::Ports: {
            const int count = static_cast<int>(ppk2_ports_.size());
            if (key == LV_KEY_UP) {
                if (count > 0) {
                    ppk2_port_row_ = wrap_index(ppk2_port_row_ - 1, count);
                }
                bump_ppk2();
                return true;
            }
            if (key == LV_KEY_DOWN) {
                if (count > 0) {
                    ppk2_port_row_ = wrap_index(ppk2_port_row_ + 1, count);
                }
                bump_ppk2();
                return true;
            }
            if (key == 'r' || key == 'R' || key == '5') {
                ppk2_request_ports_scan(false);
                return true;
            }
            if (key == LV_KEY_ENTER) {
                if (count > 0) {
                    ppk2_connect_index(
                        std::clamp(ppk2_port_row_, 0, static_cast<int>(ppk2_ports_.size()) - 1));
                }
                return true;
            }
            if (key == LV_KEY_ESC) {
                ppk2_overlay_ = Ppk2Overlay::None;
                bump_ppk2();
                bump_nav();
                return true;
            }
            return true;
        }
        case Ppk2Overlay::Power: {
            if (key == LV_KEY_UP) {
                ppk2_power_row_ = wrap_index(ppk2_power_row_ - 1, kPpk2ConfigCount);
                bump_ppk2();
                return true;
            }
            if (key == LV_KEY_DOWN) {
                ppk2_power_row_ = wrap_index(ppk2_power_row_ + 1, kPpk2ConfigCount);
                bump_ppk2();
                return true;
            }
            if (key == LV_KEY_LEFT || key == LV_KEY_RIGHT) {
                const int delta = key == LV_KEY_RIGHT ? 1 : -1;
                switch (ppk2_power_row_) {
                    case 0:
                        ppk2_draft_smu_ = ppk2_draft_smu_ ? 0 : 1;
                        if (!ppk2_draft_smu_) {
                            ppk2_draft_output_ = 0;
                        }
                        break;
                    case 1:
                        if (ppk2_draft_smu_) {
                            ppk2_draft_output_ = ppk2_draft_output_ ? 0 : 1;
                        }
                        break;
                    case 2:
                        ppk2_draft_vdd_mv_ =
                            std::clamp(ppk2_draft_vdd_mv_ + delta * 100, 800, 5000);
                        break;
                    case 3:
                        ppk2_draft_rate_index_ = std::clamp(
                            ppk2_draft_rate_index_ - delta, 0, kPpk2RateCount - 1);
                        break;
                    case 4:
                        ppk2_draft_language_ = ppk2_draft_language_ ? 0 : 1;
                        ppk2_set_language(ppk2_draft_language_);
                        break;
                    case 5:
                        ppk2_draft_theme_ = ppk2_draft_theme_ ? 0 : 1;
                        set_dark_mode(ppk2_draft_theme_ != 0);
                        break;
                    case 6:
                        ppk2_draft_autoconnect_ = ppk2_draft_autoconnect_ ? 0 : 1;
                        break;
                    default:
                        break;
                }
                bump_ppk2();
                bump_nav();
                return true;
            }
            if (key == LV_KEY_ENTER) {
                ppk2_apply_power_drafts();
                return true;
            }
            if (key == LV_KEY_ESC) {
                if (ppk2_draft_theme_ != ppk2_theme_orig_) {
                    set_dark_mode(ppk2_theme_orig_ != 0);
                    ppk2_draft_theme_ = ppk2_theme_orig_;
                }
                if (ppk2_draft_language_ != ppk2_language_orig_) {
                    ppk2_set_language(ppk2_language_orig_);
                    ppk2_draft_language_ = ppk2_language_orig_;
                }
                ppk2_overlay_ = Ppk2Overlay::None;
                bump_ppk2();
                bump_nav();
                return true;
            }
            return true;
        }
        case Ppk2Overlay::Log: {
            if (ppk2_log_delete_confirm_) {
                if (key == LV_KEY_LEFT || key == LV_KEY_RIGHT) {
                    ppk2_log_delete_option_ = ppk2_log_delete_option_ ? 0 : 1;
                    bump_ppk2();
                    return true;
                }
                if (key == LV_KEY_ENTER) {
                    if (ppk2_log_delete_option_ == 1) {
                        ppk2_confirm_delete_log();
                    }
                    else {
                        ppk2_cancel_log_delete();
                        bump_ppk2();
                    }
                    return true;
                }
                if (key == LV_KEY_ESC) {
                    ppk2_cancel_log_delete();
                    bump_ppk2();
                    return true;
                }
                return true;
            }
            const int count = static_cast<int>(ppk2_logs_.size());
            if (key == LV_KEY_UP) {
                if (count > 0) {
                    ppk2_log_row_ = wrap_index(ppk2_log_row_ - 1, count);
                }
                bump_ppk2();
                return true;
            }
            if (key == LV_KEY_DOWN) {
                if (count > 0) {
                    ppk2_log_row_ = wrap_index(ppk2_log_row_ + 1, count);
                }
                bump_ppk2();
                return true;
            }
            if (key == LV_KEY_ENTER) {
                ppk2_load_selected_log();
                return true;
            }
            if (key == 'd' || key == 'D' || key == LV_KEY_BACKSPACE || key == LV_KEY_DEL) {
                ppk2_request_delete_log();
                return true;
            }
            if (key == 'l' || key == 'L') {
                ppk2_toggle_logging();
                return true;
            }
            if (key == 'r' || key == 'R') {
                ppk2_request_storage_scan();
                bump_ppk2();
                return true;
            }
            if (key == LV_KEY_ESC) {
                ppk2_overlay_ = Ppk2Overlay::None;
                ppk2_cancel_log_delete();
                bump_ppk2();
                bump_nav();
                return true;
            }
            return true;
        }
        case Ppk2Overlay::Output: {
            constexpr int kOptionCount = 3;
            if (key == LV_KEY_LEFT) {
                ppk2_confirm_option_ = wrap_index(ppk2_confirm_option_ - 1, kOptionCount);
                bump_ppk2();
                return true;
            }
            if (key == LV_KEY_RIGHT) {
                ppk2_confirm_option_ = wrap_index(ppk2_confirm_option_ + 1, kOptionCount);
                bump_ppk2();
                return true;
            }
            if (key == LV_KEY_ENTER) {
                const int option = ppk2_confirm_option_;
                ppk2_overlay_ = Ppk2Overlay::None;
                if (option == 0) {
                    ppk2_apply_output(true);
                }
                else if (option == 2) {
                    ppk2_open_power_overlay();
                    ppk2_power_row_ = 2;
                    bump_ppk2();
                    bump_nav();
                }
                else {
                    bump_ppk2();
                    bump_nav();
                }
                return true;
            }
            if (key == LV_KEY_ESC) {
                ppk2_overlay_ = Ppk2Overlay::None;
                bump_ppk2();
                bump_nav();
                return true;
            }
            return true;
        }
        case Ppk2Overlay::None:
        default:
            return false;
    }
}

bool BaseViewModel::handle_ppk2_page_key(uint32_t key) {
    key = normalize_arrow_key(key);
    if (key == LV_KEY_LEFT) {
        if (ppk2_chart_mode_) {
            ppk2_chart_pan(-1);
        }
        return true;
    }
    if (key == LV_KEY_RIGHT) {
        if (ppk2_chart_mode_) {
            ppk2_chart_pan(1);
        }
        return true;
    }
    if (key == LV_KEY_UP) {
        if (ppk2_chart_mode_) {
            ppk2_chart_zoom(1);
        }
        else {
            ppk2_cycle_rate(-1);
        }
        return true;
    }
    if (key == LV_KEY_DOWN) {
        if (ppk2_chart_mode_) {
            ppk2_chart_zoom(-1);
        }
        else {
            ppk2_cycle_rate(1);
        }
        return true;
    }
    if (key == 'w' || key == 'W') {
        if (ppk2_chart_mode_) {
            ppk2_chart_y_scroll(1);
            return true;
        }
        return false;
    }
    if (key == 's' || key == 'S') {
        if (ppk2_chart_mode_) {
            ppk2_chart_y_scroll(-1);
            return true;
        }
        return false;
    }
    if (key == LV_KEY_ENTER) {
        ppk2_toggle_stream();
        return true;
    }
    if (key == LV_KEY_BACKSPACE || key == LV_KEY_DEL) {
        ppk2_clear_live();
        return true;
    }
    if (key == 'r' || key == 'R') {
        ppk2_reset_device();
        return true;
    }
    if (key == 'l' || key == 'L') {
        ppk2_toggle_logging();
        return true;
    }
    if (key == 'a' || key == 'A') {
        ppk2_chart_fit();
        return true;
    }
    if (key == 't' || key == 'T') {
        toggle_dark_mode();
        ppk2_save_settings();
        bump_nav();
        return true;
    }
    return false;
}

void BaseViewModel::ppk2_post_connection(uint32_t gen,
                                         bool ok,
                                         const std::string& error,
                                         const std::string& hw,
                                         const std::string& device) {
    post_ui([this, gen, ok, error, hw, device] {
        ppk2_apply_connection(gen, ok, error, hw, device);
    });
}

void BaseViewModel::ppk2_apply_connection(uint32_t gen,
                                         bool ok,
                                         const std::string& error,
                                         const std::string& hw,
                                         const std::string& device) {
    if (gen != ppk2_conn_gen_ || shutting_down_.load()) {
        return;
    }
    if (ok) {
        ppk2_phase_ = Ppk2Phase::Streaming;
        ppk2_streaming_ = true;
        ppk2_output_on_ = false;
        ppk2_error_.clear();
        ppk2_hw_ = hw;
        if (!device.empty()) {
            ppk2_last_good_device_ = device;
            for (int i = 0; i < static_cast<int>(ppk2_ports_.size()); ++i) {
                if (ppk2_ports_[i].device == device) {
                    ppk2_port_index_ = i;
                    break;
                }
            }
        }
        toast(i18n::tr("已连接 PPK2", "PPK2 connected"), ToastTone::Success, 1500);
    }
    else {
        ppk2_phase_ = Ppk2Phase::Error;
        ppk2_error_ = error.empty() ? std::string(i18n::tr("连接失败", "Connection failed")) : error;
        ppk2_streaming_ = false;
        ppk2_output_on_ = false;
        ppk2_logging_ = false;
        ppk2_hw_.clear();
    }
    bump_ppk2();
    bump_nav();
}

void BaseViewModel::ppk2_post_state(uint32_t gen) {
    const bool smu = ppk2_w_smu_;
    const bool output = ppk2_w_output_;
    const int vdd = ppk2_w_vdd_mv_;
    const int rate = ppk2_w_rate_index_;
    const bool streaming = ppk2_w_streaming_;
    post_ui([this, gen, smu, output, vdd, rate, streaming] {
        ppk2_apply_state(gen, smu, output, vdd, rate, streaming);
    });
}

void BaseViewModel::ppk2_apply_state(uint32_t gen,
                                     bool smu,
                                     bool output,
                                     int vdd,
                                     int rate_index,
                                     bool streaming) {
    if (gen != ppk2_conn_gen_ || shutting_down_.load()) {
        return;
    }
    if (!ppk2_connected()) {
        return;
    }
    ppk2_smu_ = smu;
    ppk2_output_on_ = output;
    ppk2_vdd_mv_ = std::clamp(vdd, 800, 5000);
    ppk2_rate_index_ = ppk2_clamp_rate_index(rate_index);
    ppk2_streaming_ = streaming;
    ppk2_phase_ = streaming ? Ppk2Phase::Streaming : Ppk2Phase::Idle;
    bump_ppk2();
    bump_nav();
}

void BaseViewModel::ppk2_post_log(uint32_t gen,
                                  uint32_t req,
                                  bool active,
                                  const std::string& path,
                                  uint64_t samples,
                                  const std::string& error) {
    post_ui([this, gen, req, active, path, samples, error] {
        ppk2_apply_log(gen, req, active, path, samples, error);
    });
}

void BaseViewModel::ppk2_apply_log(uint32_t gen,
                                   uint32_t req,
                                   bool active,
                                   const std::string& path,
                                   uint64_t samples,
                                   const std::string& error) {
    if (gen != ppk2_conn_gen_ || req != ppk2_log_req_ || shutting_down_.load()) {
        return;
    }
    if (active) {
        ppk2_logging_ = true;
        ppk2_log_path_ = path;
        ppk2_log_samples_ = 0;
        ppk2_log_error_.clear();
        toast(i18n::tr("开始记录到应用空间", "Logging to app space"), ToastTone::Success, 1500);
    }
    else {
        ppk2_logging_ = false;
        if (!path.empty()) {
            ppk2_log_path_ = path;
        }
        ppk2_log_samples_ = samples;
        ppk2_log_error_ = error;
        if (!error.empty()) {
            toast(std::string(i18n::tr("记录失败：", "Log failed: ")) + error, ToastTone::Error,
                  2600);
        }
        else if (!path.empty()) {
            toast(i18n::tr("日志已保存到应用空间", "Log saved to app space"), ToastTone::Success,
                  1700);
        }
        ppk2_request_storage_scan();
    }
    if (active || !path.empty() || samples > 0) {
        // Preview and recording carry different point resolutions; restart the chart buffer
        // and drop in-flight batches so every chart segment shares one time base. Failed
        // StartLog requests (no path, no samples) leave the preview stream untouched.
        ppk2_epoch_.fetch_add(1);
        ppk2_live_points_.clear();
    }
    bump_ppk2();
}

void BaseViewModel::ppk2_apply_batch(const Ppk2UiBatch& batch) {
    if (batch.gen != ppk2_conn_gen_ || shutting_down_.load()) {
        return;
    }
    if (batch.epoch != ppk2_epoch_.load()) {
        return;
    }
    const double fallback_rate = static_cast<double>(std::max(1, ppk2_rate_hz()));
    const double rate = batch.rate_hz > 0.0 ? batch.rate_hz : fallback_rate;
    double batch_charge_ua = 0.0;
    for (const auto& point : batch.points) {
        ppk2_live_points_.push_back(point);
        ppk2_live_stats_.samples++;
        if (model::ppk2_point_valid(point)) {
            const double current_ua = static_cast<double>(point.current_ua);
            if (ppk2_live_stats_.valid_samples == 0) {
                ppk2_live_stats_.min_ua = current_ua;
                ppk2_live_stats_.max_ua = current_ua;
            }
            else {
                ppk2_live_stats_.min_ua = std::min(ppk2_live_stats_.min_ua, current_ua);
                ppk2_live_stats_.max_ua = std::max(ppk2_live_stats_.max_ua, current_ua);
            }
            ppk2_live_stats_.valid_samples++;
            ppk2_live_sum_ua_ += current_ua / rate;
            ppk2_live_valid_dt_ += 1.0 / rate;
            batch_charge_ua += current_ua;
            ppk2_live_stats_.has_data = true;
        }
    }
    while (ppk2_live_points_.size() > kPpk2LiveCap) {
        ppk2_live_points_.pop_front();
    }
    if (ppk2_live_valid_dt_ > 0.0) {
        ppk2_live_stats_.avg_ua = ppk2_live_sum_ua_ / ppk2_live_valid_dt_;
    }
    ppk2_live_stats_.duration_s += static_cast<double>(batch.points.size()) / rate;
    ppk2_live_stats_.charge_uah += batch_charge_ua / rate / 3600.0;
    ppk2_live_rate_hz_ = rate;
    ppk2_live_ua_ = batch.live_ua;
    ppk2_live_logic_ = batch.logic;
    ppk2_dropped_ += batch.dropped_delta;
    if (ppk2_logging_ && batch.log_req == ppk2_log_req_ && batch.log_samples > 0) {
        ppk2_log_samples_ = batch.log_samples;
    }
    if (!ppk2_viewing_log_) {
        const auto now = std::chrono::steady_clock::now();
        if (now - ppk2_last_batch_bump_ >= std::chrono::milliseconds(100)) {
            ppk2_last_batch_bump_ = now;
            ppk2_batch_bump_pending_ = false;
            bump_ppk2();
        }
        else {
            ppk2_batch_bump_pending_ = true;
        }
    }
}

void BaseViewModel::ppk2_worker_loop() {
    while (!ppk2_stop_.load()) {
        Ppk2Command command;
        bool has_command = false;
        {
            std::lock_guard<std::mutex> lock(ppk2_cmd_mutex_);
            if (!ppk2_cmds_.empty()) {
                command = std::move(ppk2_cmds_.front());
                ppk2_cmds_.pop_front();
                has_command = true;
            }
        }
        if (has_command) {
            ppk2_worker_handle_command(command);
            continue;
        }
        if (ppk2_session_ && ppk2_w_streaming_) {
            ppk2_worker_stream_step();
            continue;
        }
        std::unique_lock<std::mutex> lock(ppk2_cmd_mutex_);
        ppk2_cmd_cv_.wait_for(lock, std::chrono::milliseconds(40), [this] {
            return ppk2_stop_.load() || !ppk2_cmds_.empty();
        });
    }
    ppk2_worker_cleanup();
}

void BaseViewModel::ppk2_worker_cleanup() {
    if (ppk2_writer_.active()) {
        std::string ignored;
        ppk2_writer_.close(ignored);
    }
    ppk2_worker_close_session(true);
}

void BaseViewModel::ppk2_worker_finish_log(const std::string& error) {
    if (!ppk2_writer_.active()) {
        return;
    }
    std::string close_error;
    ppk2_writer_.close(close_error);
    ppk2_post_log(ppk2_w_gen_, ppk2_w_log_req_, false, ppk2_writer_.path(),
                  ppk2_writer_.samples(), error.empty() ? close_error : error);
}

void BaseViewModel::ppk2_worker_close_session(bool power_off) {
    if (ppk2_session_) {
        std::string ignored;
        if (ppk2_w_streaming_) {
            const uint8_t stop[1] = {0x07};
            ppk2_write_raw(ppk2_session_.get(), stop, sizeof(stop), ignored);
        }
        if (power_off && ppk2_w_smu_ && ppk2_w_output_) {
            const uint8_t off[2] = {0x0c, 0x00};
            ppk2_write_raw(ppk2_session_.get(), off, sizeof(off), ignored);
        }
        ppk2_session_->close();
        ppk2_session_.reset();
    }
    ppk2_w_streaming_ = false;
    ppk2_w_output_ = false;
}

void BaseViewModel::ppk2_worker_reset_stream_state(bool new_stream) {
    if (new_stream) {
        ppk2_decoder_.reset_stream();
    }
    else {
        ppk2_decoder_.reset_decoding();
    }
    ppk2_w_bucket_count_ = 0;
    ppk2_w_bucket_sum_ = 0.0;
    ppk2_w_bucket_valid_ = 0;
    ppk2_w_bucket_logic_ = 0;
    ppk2_w_live_ua_ = 0.0;
    ppk2_w_live_logic_ = 0;
    ppk2_w_gap_open_ = false;
    ppk2_w_batch_.clear();
    ppk2_w_last_dropped_ = 0;
    ppk2_w_hw_rate_ = 0.0;
    ppk2_w_rate_words_ = 0;
    ppk2_w_bucket_accum_ = 0.0;
    ppk2_w_last_flush_ = std::chrono::steady_clock::now();
    ppk2_w_rate_window_start_ = ppk2_w_last_flush_;
}

std::string BaseViewModel::ppk2_worker_open_and_handshake(const std::string& device,
                                                          uint32_t gen,
                                                          int smu,
                                                          int vdd_mv,
                                                          int rate_index) {
    std::string error;
    auto session = model::SerialSession::open(device, model::kPpk2Baud, error);
    if (!session) {
        return std::string(i18n::tr("无法打开串口：", "Cannot open serial port: ")) +
               (error.empty() ? device : error);
    }
    session->discard_input();

    // A PPK2 left measuring (e.g. after the app was killed mid-session) keeps streaming
    // samples and never answers the metadata request, so stop it and drain the stream first.
    // The device keeps streaming for over a second after the stop command, so wait for
    // sustained silence instead of a fixed short window.
    auto stop_and_drain = [&]() {
        const uint8_t stop[1] = {0x07};
        std::string ignored;
        ppk2_write_raw(session.get(), stop, sizeof(stop), ignored);
        char scratch[256];
        const auto drain_deadline =
            std::chrono::steady_clock::now() + std::chrono::milliseconds(3000);
        auto quiet_deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(120);
        while (std::chrono::steady_clock::now() < drain_deadline) {
            std::string read_error;
            const ssize_t n = session->read_some(scratch, sizeof(scratch), 20, read_error);
            if (n > 0) {
                quiet_deadline =
                    std::chrono::steady_clock::now() + std::chrono::milliseconds(120);
            }
            else if (n < 0 || std::chrono::steady_clock::now() >= quiet_deadline) {
                break;
            }
        }
    };

    model::Ppk2Metadata meta;
    bool cancelled = false;
    auto read_metadata = [&]() -> bool {
        error.clear();
        const uint8_t get_metadata[1] = {0x19};
        std::string write_error;
        if (!ppk2_write_raw(session.get(), get_metadata, sizeof(get_metadata), write_error)) {
            error = std::string(i18n::tr("发送设备信息请求失败：", "Metadata request failed: ")) +
                    write_error;
            return false;
        }
        std::string text;
        char buffer[256];
        const auto started = std::chrono::steady_clock::now();
        const auto hard_deadline = started + std::chrono::milliseconds(3500);
        auto deadline = started + std::chrono::milliseconds(1500);
        while (!ppk2_stop_.load() && std::chrono::steady_clock::now() < deadline) {
            std::string read_error;
            const ssize_t n = session->read_some(buffer, sizeof(buffer), 25, read_error);
            if (n > 0) {
                const std::size_t before = text.size();
                for (ssize_t i = 0; i < n; ++i) {
                    const unsigned char c = static_cast<unsigned char>(buffer[i]);
                    if (c == '\n' || c == '\r' || c == '\t' || (c >= 0x20 && c < 0x7F)) {
                        text.push_back(static_cast<char>(c));
                    }
                }
                if (text.size() != before) {
                    const auto extended =
                        std::chrono::steady_clock::now() + std::chrono::milliseconds(400);
                    deadline = extended < hard_deadline ? extended : hard_deadline;
                }
                if (text.find("END") != std::string::npos || text.size() > 8192) {
                    break;
                }
            }
            else if (n < 0) {
                error = std::string(i18n::tr("读取设备信息失败：", "Read metadata failed: ")) +
                        (read_error.empty()
                             ? std::string(i18n::tr("设备已断开", "Device disconnected"))
                             : read_error);
                return false;
            }
        }
        if (ppk2_stop_.load()) {
            cancelled = true;
            return false;
        }
        if (text.empty()) {
            error = i18n::tr("PPK2 无响应（未收到设备信息）", "PPK2 did not respond (no metadata)");
            return false;
        }
        return model::parse_ppk2_metadata(text, meta, error);
    };

    stop_and_drain();
    bool metadata_ok = read_metadata();
    if (!metadata_ok && !cancelled) {
        // Retry once in case trailing stream data raced with the first request.
        stop_and_drain();
        metadata_ok = read_metadata();
    }
    if (cancelled) {
        return "已取消";
    }
    if (!metadata_ok) {
        return error;
    }
    session->discard_input();

    const int clamped_vdd = std::clamp(vdd_mv, 800, 5000);
    const int clamped_rate = ppk2_clamp_rate_index(rate_index);
    const bool use_smu = smu != 0;

    const uint8_t regulator[3] = {0x0d, static_cast<uint8_t>((clamped_vdd >> 8) & 0xFF),
                                  static_cast<uint8_t>(clamped_vdd & 0xFF)};
    if (!ppk2_write_raw(session.get(), regulator, sizeof(regulator), error)) {
        return std::string(i18n::tr("设置稳压输出失败：", "Set regulator failed: ")) + error;
    }
    const uint8_t power_mode[2] = {0x11, static_cast<uint8_t>(use_smu ? 2 : 1)};
    if (!ppk2_write_raw(session.get(), power_mode, sizeof(power_mode), error)) {
        return std::string(i18n::tr("设置供电模式失败：", "Set power mode failed: ")) + error;
    }
    const uint8_t running[2] = {0x0c, static_cast<uint8_t>(use_smu ? 0 : 1)};
    if (!ppk2_write_raw(session.get(), running, sizeof(running), error)) {
        return std::string(i18n::tr("初始化测量失败：", "Initialize measurement failed: ")) +
               error;
    }
    const uint8_t start[1] = {0x06};
    if (!ppk2_write_raw(session.get(), start, sizeof(start), error)) {
        return std::string(i18n::tr("启动采样失败：", "Start sampling failed: ")) + error;
    }

    if (ppk2_writer_.active()) {
        std::string ignored;
        ppk2_writer_.close(ignored);
    }
    ppk2_session_ = std::move(session);
    ppk2_meta_ = meta;
    ppk2_w_gen_ = gen;
    ppk2_w_smu_ = use_smu;
    ppk2_w_output_ = false;
    ppk2_w_vdd_mv_ = clamped_vdd;
    ppk2_w_rate_index_ = clamped_rate;
    ppk2_decoder_.set_modifiers(meta.modifiers);
    ppk2_decoder_.set_vdd_mv(clamped_vdd);
    ppk2_worker_reset_stream_state(true);
    ppk2_w_streaming_ = true;
    return {};
}

void BaseViewModel::ppk2_worker_emit_point(const model::Ppk2Point& point) {
    ppk2_w_batch_.push_back(point);
    if (!ppk2_writer_.active()) {
        return;
    }
    std::string error;
    if (!ppk2_writer_.write(&point, 1, error)) {
        ppk2_worker_flush_batch();
        const std::string path = ppk2_writer_.path();
        const uint64_t samples = ppk2_writer_.samples();
        std::string ignored;
        ppk2_writer_.close(ignored);
        ppk2_post_log(ppk2_w_gen_, ppk2_w_log_req_, false, path, samples,
                      error.empty() ? std::string(i18n::tr("写入日志失败", "Log write failed"))
                                    : error);
    }
}

void BaseViewModel::ppk2_worker_process_samples(const std::vector<model::Ppk2Sample>& samples) {
    const auto now = std::chrono::steady_clock::now();
    ppk2_w_rate_words_ += samples.size();
    const double window_s =
        std::chrono::duration<double>(now - ppk2_w_rate_window_start_).count();
    if (window_s >= 0.12) {
        const double instant = static_cast<double>(ppk2_w_rate_words_) / window_s;
        ppk2_w_hw_rate_ =
            ppk2_w_hw_rate_ <= 0.0 ? instant : ppk2_w_hw_rate_ * 0.7 + instant * 0.3;
        ppk2_w_rate_words_ = 0;
        ppk2_w_rate_window_start_ = now;
    }
    // The USB path may deliver fewer words than the nominal 100 kHz hardware stream (a
    // full-speed PPK2 behind a hub gets ~27k words/s), so derive the averaging bucket from
    // the measured arrival rate; otherwise displayed time and charge run slow.
    const double target_rate =
        static_cast<double>(std::max(1, ppk2_rate_hz_for_index(ppk2_w_rate_index_)));
    const double emit_rate =
        ppk2_writer_.active() ? target_rate : std::min(target_rate, kPpk2PreviewMaxRateHz);
    const double nominal_factor = static_cast<double>(model::kPpk2HwSampleRate) / emit_rate;
    const double bucket_target =
        ppk2_w_hw_rate_ > 0.0
            ? std::clamp(ppk2_w_hw_rate_ / emit_rate, 1.0, nominal_factor)
            : nominal_factor;
    for (const auto& sample : samples) {
        ppk2_w_live_logic_ = sample.logic;
        if (!sample.valid) {
            if (ppk2_w_bucket_count_ > 0 && ppk2_w_bucket_valid_ > 0) {
                const float avg =
                    static_cast<float>(ppk2_w_bucket_sum_ / ppk2_w_bucket_valid_);
                ppk2_w_live_ua_ = avg;
                ppk2_worker_emit_point({avg, ppk2_w_bucket_logic_});
                ppk2_w_bucket_count_ = 0;
                ppk2_w_bucket_sum_ = 0.0;
                ppk2_w_bucket_valid_ = 0;
                ppk2_w_bucket_logic_ = 0;
                ppk2_w_bucket_accum_ = 0.0;
            }
            if (!ppk2_w_gap_open_) {
                ppk2_worker_emit_point({model::kPpk2InvalidSample, ppk2_w_live_logic_});
                ppk2_w_gap_open_ = true;
            }
            continue;
        }
        ppk2_w_gap_open_ = false;
        ppk2_w_bucket_sum_ += static_cast<double>(sample.current_ua);
        ppk2_w_bucket_valid_++;
        ppk2_w_bucket_count_++;
        ppk2_w_bucket_logic_ |= sample.logic;
        if (ppk2_w_bucket_valid_ > 0) {
            ppk2_w_live_ua_ = ppk2_w_bucket_sum_ / ppk2_w_bucket_valid_;
        }
        ppk2_w_bucket_accum_ += 1.0 / bucket_target;
        if (ppk2_w_bucket_accum_ >= 1.0) {
            const float avg =
                ppk2_w_bucket_valid_ > 0
                    ? static_cast<float>(ppk2_w_bucket_sum_ / ppk2_w_bucket_valid_)
                    : model::kPpk2InvalidSample;
            ppk2_w_live_ua_ = ppk2_w_bucket_valid_ > 0 ? avg : ppk2_w_live_ua_;
            ppk2_worker_emit_point({avg, ppk2_w_bucket_logic_});
            ppk2_w_bucket_count_ = 0;
            ppk2_w_bucket_sum_ = 0.0;
            ppk2_w_bucket_valid_ = 0;
            ppk2_w_bucket_logic_ = 0;
            ppk2_w_bucket_accum_ -= 1.0;
        }
    }
}

void BaseViewModel::ppk2_worker_flush_batch() {
    if (ppk2_w_batch_.empty()) {
        return;
    }
    ppk2_w_last_flush_ = std::chrono::steady_clock::now();
    if (ppk2_ui_batches_.load() >= 8) {
        ppk2_w_batch_.clear();
        return;
    }
    auto batch = std::make_shared<Ppk2UiBatch>();
    batch->gen = ppk2_w_gen_;
    batch->epoch = ppk2_epoch_.load();
    batch->log_req = ppk2_w_log_req_;
    batch->points.swap(ppk2_w_batch_);
    batch->live_ua = ppk2_w_live_ua_;
    batch->logic = ppk2_w_live_logic_;
    const uint64_t dropped_now = ppk2_decoder_.dropped_samples();
    batch->dropped_delta =
        dropped_now >= ppk2_w_last_dropped_ ? dropped_now - ppk2_w_last_dropped_ : 0;
    ppk2_w_last_dropped_ = dropped_now;
    const double target_rate =
        static_cast<double>(std::max(1, ppk2_rate_hz_for_index(ppk2_w_rate_index_)));
    const double emit_rate =
        ppk2_writer_.active() ? target_rate : std::min(target_rate, kPpk2PreviewMaxRateHz);
    batch->rate_hz = ppk2_w_hw_rate_ > 0.0 ? std::min(emit_rate, ppk2_w_hw_rate_) : emit_rate;
    batch->log_samples = ppk2_writer_.samples();
    ppk2_ui_batches_.fetch_add(1);
    post_ui([this, batch] {
        ppk2_ui_batches_.fetch_sub(1);
        ppk2_apply_batch(*batch);
    });
}

void BaseViewModel::ppk2_worker_stream_step() {
    if (!ppk2_session_ || !ppk2_w_streaming_) {
        return;
    }
    char buffer[4096];
    std::string read_error;
    const ssize_t n = ppk2_session_->read_some(buffer, sizeof(buffer), 20, read_error);
    if (n > 0) {
        std::vector<model::Ppk2Sample> samples;
        samples.reserve(static_cast<std::size_t>(n) / 4 + 2);
        ppk2_decoder_.push(reinterpret_cast<const uint8_t*>(buffer), static_cast<std::size_t>(n),
                           samples);
        if (!samples.empty()) {
            ppk2_worker_process_samples(samples);
        }
        const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
                                 std::chrono::steady_clock::now() - ppk2_w_last_flush_)
                                 .count();
        if (!ppk2_w_batch_.empty() && (ppk2_w_batch_.size() >= 4096 || elapsed >= 70)) {
            ppk2_worker_flush_batch();
        }
        return;
    }
    if (n == 0) {
        const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
                                 std::chrono::steady_clock::now() - ppk2_w_last_flush_)
                                 .count();
        if (!ppk2_w_batch_.empty() && elapsed >= 70) {
            ppk2_worker_flush_batch();
        }
        return;
    }

    ppk2_worker_flush_batch();
    const uint32_t gen = ppk2_w_gen_;
    if (ppk2_writer_.active()) {
        std::string close_error;
        ppk2_writer_.close(close_error);
        ppk2_post_log(gen, ppk2_w_log_req_, false, ppk2_writer_.path(),
                      ppk2_writer_.samples(), close_error);
    }
    ppk2_session_->close();
    ppk2_session_.reset();
    ppk2_w_streaming_ = false;
    ppk2_w_output_ = false;
    const std::string reason =
        read_error.empty()
            ? std::string(i18n::tr("设备连接已断开", "Device disconnected"))
            : std::string(i18n::tr("设备连接已断开：", "Device disconnected: ")) + read_error;
    ppk2_post_connection(gen, false, reason);
}

void BaseViewModel::ppk2_worker_handle_command(const Ppk2Command& command) {
    using Type = Ppk2Command::Type;
    if (command.type == Type::Connect) {
        ppk2_worker_flush_batch();
        if (ppk2_writer_.active()) {
            std::string ignored;
            ppk2_writer_.close(ignored);
        }
        ppk2_worker_close_session(true);
        ppk2_w_gen_ = 0;
        ppk2_w_log_req_ = 0;
        std::vector<std::string> candidates;
        auto add_candidate = [&candidates](const std::string& dev) {
            if (dev.empty()) {
                return;
            }
            for (const auto& existing : candidates) {
                if (existing == dev) {
                    return;
                }
            }
            candidates.push_back(dev);
        };
        add_candidate(command.device);
        for (const auto& alt : command.alternates) {
            add_candidate(alt);
        }
        std::string error;
        std::string used_device;
        for (const auto& candidate : candidates) {
            if (ppk2_stop_.load()) {
                return;
            }
            error = ppk2_worker_open_and_handshake(candidate, command.gen, command.value,
                                                   command.vdd_mv, command.rate_index);
            if (error.empty()) {
                used_device = candidate;
                break;
            }
            if (error == "已取消") {
                break;
            }
        }
        if (ppk2_stop_.load()) {
            return;
        }
        if (!used_device.empty()) {
            ppk2_post_connection(command.gen, true, {}, ppk2_meta_.hw, used_device);
            ppk2_post_state(command.gen);
        }
        else {
            ppk2_post_connection(command.gen, false,
                                 error.empty() ? std::string(i18n::tr("未选择串口设备", "No serial port selected"))
                                               : error);
        }
        return;
    }

    auto handle_write_failure = [&](const std::string& error) {
        if (ppk2_writer_.active()) {
            ppk2_worker_flush_batch();
            std::string close_error;
            ppk2_writer_.close(close_error);
            ppk2_post_log(command.gen, ppk2_w_log_req_, false, ppk2_writer_.path(),
                          ppk2_writer_.samples(),
                          error.empty() ? close_error : error);
        }
        ppk2_worker_close_session(false);
        ppk2_post_connection(command.gen, false,
                             std::string(i18n::tr("设备连接已断开：", "Device disconnected: ")) +
                                 (error.empty() ? std::string(i18n::tr("写入失败", "Write failed"))
                                                : error));
    };

    switch (command.type) {
        case Type::Connect:
            break;
        case Type::StartStream: {
            if (ppk2_session_ && !ppk2_w_streaming_) {
                std::string error;
                const uint8_t start[1] = {0x06};
                if (!ppk2_write_raw(ppk2_session_.get(), start, sizeof(start), error)) {
                    handle_write_failure(error);
                    break;
                }
                ppk2_worker_reset_stream_state();
                ppk2_w_streaming_ = true;
            }
            ppk2_post_state(command.gen);
            break;
        }
        case Type::StopStream: {
            if (ppk2_session_ && ppk2_w_streaming_) {
                ppk2_worker_flush_batch();
                std::string error;
                const uint8_t stop[1] = {0x07};
                if (!ppk2_write_raw(ppk2_session_.get(), stop, sizeof(stop), error)) {
                    handle_write_failure(error);
                    break;
                }
                ppk2_w_streaming_ = false;
            }
            ppk2_post_state(command.gen);
            break;
        }
        case Type::SetRate: {
            const int idx = ppk2_clamp_rate_index(command.value);
            ppk2_w_rate_index_ = idx;
            ppk2_worker_reset_stream_state();
            ppk2_post_state(command.gen);
            break;
        }
        case Type::SetMode: {
            const bool want_smu = command.value != 0;
            if (ppk2_session_) {
                const bool was_streaming = ppk2_w_streaming_;
                std::string error;
                if (ppk2_w_streaming_) {
                    ppk2_worker_flush_batch();
                    const uint8_t stop[1] = {0x07};
                    if (!ppk2_write_raw(ppk2_session_.get(), stop, sizeof(stop), error)) {
                        handle_write_failure(error);
                        break;
                    }
                    ppk2_w_streaming_ = false;
                }
                if (ppk2_w_smu_ && ppk2_w_output_) {
                    const uint8_t off[2] = {0x0c, 0x00};
                    if (!ppk2_write_raw(ppk2_session_.get(), off, sizeof(off), error)) {
                        handle_write_failure(error);
                        break;
                    }
                    ppk2_w_output_ = false;
                }
                const uint8_t mode[2] = {0x11, static_cast<uint8_t>(want_smu ? 2 : 1)};
                if (!ppk2_write_raw(ppk2_session_.get(), mode, sizeof(mode), error)) {
                    handle_write_failure(error);
                    break;
                }
                ppk2_w_smu_ = want_smu;
                ppk2_w_output_ = false;
                if (!want_smu) {
                    const uint8_t run[2] = {0x0c, 0x01};
                    if (!ppk2_write_raw(ppk2_session_.get(), run, sizeof(run), error)) {
                        handle_write_failure(error);
                        break;
                    }
                }
                ppk2_worker_reset_stream_state();
                if (was_streaming) {
                    const uint8_t start[1] = {0x06};
                    if (!ppk2_write_raw(ppk2_session_.get(), start, sizeof(start), error)) {
                        handle_write_failure(error);
                        break;
                    }
                    ppk2_w_streaming_ = true;
                }
            }
            else {
                ppk2_w_smu_ = want_smu;
                ppk2_w_output_ = false;
            }
            ppk2_post_state(command.gen);
            break;
        }
        case Type::SetOutput: {
            if (ppk2_session_ && ppk2_w_smu_) {
                std::string error;
                const uint8_t run[2] = {0x0c, static_cast<uint8_t>(command.value ? 1 : 0)};
                if (!ppk2_write_raw(ppk2_session_.get(), run, sizeof(run), error)) {
                    handle_write_failure(error);
                    break;
                }
                ppk2_w_output_ = command.value != 0;
            }
            ppk2_post_state(command.gen);
            break;
        }
        case Type::SetRegulator: {
            const int vdd = std::clamp(command.value, 800, 5000);
            if (ppk2_session_) {
                std::string error;
                const uint8_t regulator[3] = {0x0d, static_cast<uint8_t>((vdd >> 8) & 0xFF),
                                              static_cast<uint8_t>(vdd & 0xFF)};
                if (!ppk2_write_raw(ppk2_session_.get(), regulator, sizeof(regulator), error)) {
                    handle_write_failure(error);
                    break;
                }
            }
            ppk2_w_vdd_mv_ = vdd;
            ppk2_decoder_.set_vdd_mv(vdd);
            ppk2_post_state(command.gen);
            break;
        }
        case Type::Reset: {
            ppk2_worker_flush_batch();
            if (ppk2_writer_.active()) {
                std::string ignored;
                ppk2_writer_.close(ignored);
            }
            if (ppk2_session_) {
                std::string ignored;
                if (ppk2_w_streaming_) {
                    ppk2_worker_flush_batch();
                    const uint8_t stop[1] = {0x07};
                    ppk2_write_raw(ppk2_session_.get(), stop, sizeof(stop), ignored);
                    ppk2_w_streaming_ = false;
                }
                if (ppk2_w_smu_ && ppk2_w_output_) {
                    const uint8_t off[2] = {0x0c, 0x00};
                    ppk2_write_raw(ppk2_session_.get(), off, sizeof(off), ignored);
                }
                const uint8_t rst[1] = {0x20};
                ppk2_write_raw(ppk2_session_.get(), rst, sizeof(rst), ignored);
                ppk2_session_->close();
                ppk2_session_.reset();
            }
            ppk2_w_streaming_ = false;
            ppk2_w_output_ = false;

            std::vector<std::string> candidates;
            auto add_candidate = [&candidates](const std::string& dev) {
                if (dev.empty()) {
                    return;
                }
                for (const auto& existing : candidates) {
                    if (existing == dev) {
                        return;
                    }
                }
                candidates.push_back(dev);
            };
            add_candidate(command.device);
            for (const auto& alt : command.alternates) {
                add_candidate(alt);
            }
            std::string last_error;
            std::string used_device;
            const auto deadline =
                std::chrono::steady_clock::now() + std::chrono::milliseconds(3200);
            while (!ppk2_stop_.load() && std::chrono::steady_clock::now() < deadline &&
                   used_device.empty()) {
                const auto slice_end =
                    std::chrono::steady_clock::now() + std::chrono::milliseconds(250);
                while (!ppk2_stop_.load() &&
                       std::chrono::steady_clock::now() < slice_end) {
                    std::this_thread::sleep_for(std::chrono::milliseconds(25));
                }
                if (ppk2_stop_.load()) {
                    return;
                }
                for (const auto& candidate : candidates) {
                    if (ppk2_stop_.load()) {
                        return;
                    }
                    if (std::chrono::steady_clock::now() >= deadline) {
                        break;
                    }
                    last_error = ppk2_worker_open_and_handshake(
                        candidate, command.gen, command.value, command.vdd_mv,
                        command.rate_index);
                    if (last_error.empty()) {
                        used_device = candidate;
                        break;
                    }
                    if (last_error == "已取消") {
                        break;
                    }
                }
            }
            if (ppk2_stop_.load()) {
                return;
            }
            if (!used_device.empty()) {
                ppk2_post_connection(command.gen, true, {}, ppk2_meta_.hw, used_device);
                ppk2_post_state(command.gen);
            }
            else {
                ppk2_post_connection(
                    command.gen, false,
                    last_error.empty()
                        ? std::string(i18n::tr("设备重置后未重新出现", "Device did not return after reset"))
                        : last_error);
            }
            break;
        }
        case Type::Disconnect: {
            ppk2_worker_flush_batch();
            if (ppk2_writer_.active()) {
                std::string ignored;
                ppk2_writer_.close(ignored);
            }
            ppk2_worker_close_session(true);
            ppk2_w_gen_ = 0;
            ppk2_w_log_req_ = 0;
            break;
        }
        case Type::StartLog: {
            ppk2_w_log_req_ = command.req;
            if (!ppk2_session_) {
                ppk2_post_log(command.gen, command.req, false, {}, 0,
                              i18n::tr("设备未连接", "Device not connected"));
                break;
            }
            if (ppk2_writer_.active()) {
                ppk2_post_log(command.gen, command.req, false, ppk2_writer_.path(),
                              ppk2_writer_.samples(),
                              i18n::tr("已在记录中", "Already logging"));
                break;
            }
            // Each batch carries one rate_hz; flush pending points before the emit rate
            // switches between preview resolution and full recording resolution.
            ppk2_worker_flush_batch();
            const auto now_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                                    std::chrono::system_clock::now().time_since_epoch())
                                    .count();
            int log_rate = ppk2_rate_hz_for_index(ppk2_w_rate_index_);
            if (ppk2_w_hw_rate_ > 0.0) {
                const double effective =
                    std::min(static_cast<double>(log_rate), ppk2_w_hw_rate_);
                log_rate = std::clamp(static_cast<int>(std::lround(effective)), 1, log_rate);
            }
            std::string path;
            std::string error;
            const bool ok = ppk2_writer_.open(
                command.log_dir, log_rate, ppk2_w_vdd_mv_,
                ppk2_w_smu_ ? 2 : 1, static_cast<int64_t>(now_ms), path, error);
            if (ok) {
                ppk2_post_log(command.gen, command.req, true, path, 0, {});
            }
            else {
                ppk2_post_log(command.gen, command.req, false, {}, 0,
                              error.empty() ? std::string(i18n::tr("无法创建日志", "Cannot create log"))
                                            : error);
            }
            break;
        }
        case Type::StopLog: {
            if (ppk2_writer_.active()) {
                ppk2_worker_flush_batch();
                std::string error;
                ppk2_writer_.close(error);
                ppk2_post_log(command.gen, command.req, false, ppk2_writer_.path(),
                              ppk2_writer_.samples(), error);
            }
            else {
                ppk2_post_log(command.gen, command.req, false, ppk2_writer_.path(),
                              ppk2_writer_.samples(), {});
            }
            break;
        }
    }
}

} // namespace viewmodel
