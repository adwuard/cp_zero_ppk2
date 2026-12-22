/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include "base_model.h"
#include "subjects.h"

#include "ppk2_protocol.h"
#include "ppk2_settings.h"
#include "ppk2_storage.h"
#include "serial_ports.h"
#include "serial_session.h"

#include "lvgl.h"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace viewmodel {

enum class ToastTone {
    Default,
    Success,
    Warning,
    Error,
};

struct NavItem {
    const char* label{""};
    bool enabled{false};
    bool active{false};
};

enum class Ppk2Phase {
    Disconnected = 0,
    Connecting   = 1,
    Idle         = 2,
    Streaming    = 3,
    Error        = 4,
};

enum class Ppk2Overlay {
    None   = 0,
    Ports  = 1,
    Power  = 2,
    Log    = 3,
    Output = 4,
};

using ToastHandler = void (*)(void*,
                              const std::string& message,
                              ToastTone tone,
                              uint32_t duration_ms,
                              bool persistent);

class BaseViewModel {
public:
    BaseViewModel();
    ~BaseViewModel();

    BaseViewModel(const BaseViewModel&) = delete;
    BaseViewModel& operator=(const BaseViewModel&) = delete;

    // ----- subjects -----
    lv_subject_t* title_subject();
    lv_subject_t* dark_mode_subject();
    lv_subject_t* current_page_subject();
    lv_subject_t* quit_requested_subject();
    lv_subject_t* nav_rev_subject();
    lv_subject_t* ppk2_rev_subject();

    bool is_dark_mode() const;
    void set_dark_mode(bool enabled);
    void toggle_dark_mode();

    model::AppPage current_page() const;
    void request_quit();

    // ----- lifecycle -----
    void start();
    void set_toast_handler(ToastHandler handler, void* user_data);

    // ----- navigation / keys -----
    NavItem nav_item(int index) const;
    void on_nav_click(int index);
    void nav_action(int index);
    bool handle_key(uint32_t key, bool long_pressed);
    bool is_key_modal() const;

    // ----- ppk2 power profiler -----
    static constexpr int kPpk2RateCount = 5;
    static constexpr int kPpk2ConfigCount = 7;
    uint32_t ppk2_revision() const;
    Ppk2Phase ppk2_phase() const;
    std::string ppk2_phase_label() const;
    const std::string& ppk2_error() const;
    const std::string& ppk2_hw() const;
    bool ppk2_connected() const;
    bool ppk2_streaming() const;
    bool ppk2_smu() const;
    bool ppk2_output_on() const;
    int ppk2_vdd_mv() const;
    int ppk2_rate_index() const;
    int ppk2_rate_hz() const;
    std::string ppk2_rate_text() const;
    const std::vector<model::SerialPort>& ppk2_ports() const;
    bool ppk2_ports_scanning() const;
    int ppk2_port_index() const;
    std::string ppk2_port_name() const;
    bool ppk2_port_is_device(int index) const;
    std::size_t ppk2_point_count() const;
    const model::Ppk2Point& ppk2_point_at(std::size_t index) const;
    const model::Ppk2Stats& ppk2_stats() const;
    double ppk2_live_ua() const;
    uint8_t ppk2_live_logic() const;
    uint64_t ppk2_dropped() const;
    bool ppk2_viewing_log() const;
    const std::string& ppk2_viewed_name() const;
    double ppk2_point_rate_hz() const;
    bool ppk2_logging() const;
    const std::string& ppk2_log_path() const;
    const std::string& ppk2_log_error() const;
    uint64_t ppk2_log_samples() const;
    const model::Ppk2StorageInfo& ppk2_storage() const;
    const std::vector<model::Ppk2LogEntry>& ppk2_logs() const;
    bool ppk2_loading_log() const;
    bool ppk2_chart_mode() const;
    int ppk2_zoom() const;
    int ppk2_pan() const;
    int ppk2_y_pan() const;
    Ppk2Overlay ppk2_overlay() const;
    int ppk2_port_row() const;
    int ppk2_power_row() const;
    int ppk2_draft_smu() const;
    int ppk2_draft_output() const;
    int ppk2_draft_vdd_mv() const;
    int ppk2_draft_rate_index() const;
    int ppk2_draft_language() const;
    int ppk2_draft_theme() const;
    int ppk2_draft_autoconnect() const;
    bool ppk2_auto_connect() const;
    int ppk2_log_row() const;
    bool ppk2_log_delete_confirm() const;
    int ppk2_log_delete_option() const;
    const std::string& ppk2_log_delete_name() const;
    int ppk2_confirm_option() const;
    void ppk2_open();
    void ppk2_refresh_ports();
    void ppk2_toggle_connect();
    void ppk2_toggle_output();
    void ppk2_open_port_overlay();
    void ppk2_open_power_overlay();
    void ppk2_open_log_overlay();
    void ppk2_close_overlay();
    void ppk2_toggle_view_mode();
    void ppk2_toggle_stream();
    void ppk2_clear_live();
    void ppk2_reset_device();
    void ppk2_disconnect();
    void ppk2_toggle_logging();
    void ppk2_cycle_rate(int delta);
    void ppk2_chart_zoom(int delta);
    void ppk2_chart_pan(int delta);
    void ppk2_chart_y_scroll(int delta);
    void ppk2_chart_fit();
    void ppk2_refresh_storage();
    void ppk2_load_selected_log();
    void ppk2_request_delete_log();
    void ppk2_exit_log_view();


private:
    // async plumbing
    void enqueue(std::function<void()> job);
    void post_ui(std::function<void()> job);
    void worker_loop();
    void drain_ui();
    static void async_timer_cb(lv_timer_t* timer);

    // common helpers
    void bump_nav();
    void toast(const std::string& message, ToastTone tone, uint32_t duration_ms);
    void update_title();
    void set_page(model::AppPage page);

    // ppk2
    struct Ppk2Command {
        enum class Type {
            Connect,
            StartStream,
            StopStream,
            SetRate,
            SetMode,
            SetOutput,
            SetRegulator,
            Reset,
            Disconnect,
            StartLog,
            StopLog,
        };
        Type type{Type::Disconnect};
        uint32_t gen{0};
        uint32_t req{0};
        int value{0};
        int vdd_mv{3300};
        int rate_index{2};
        std::string device;
        std::vector<std::string> alternates;
        std::string log_dir;
    };
    struct Ppk2UiBatch {
        uint32_t gen{0};
        uint32_t epoch{0};
        uint32_t log_req{0};
        std::vector<model::Ppk2Point> points;
        double live_ua{0.0};
        uint8_t logic{0};
        uint64_t dropped_delta{0};
        uint64_t log_samples{0};
        double rate_hz{0.0};
    };
    void ppk2_load_settings();
    void ppk2_save_settings();
    void ppk2_set_language(int language);
    void bump_ppk2();
    void ppk2_tick_batch_bump();
    void ppk2_request_ports_scan(bool autoconnect);
    void ppk2_apply_ports(std::vector<model::SerialPort> ports, uint32_t gen);
    void ppk2_connect_index(int index);
    void ppk2_push(Ppk2Command command);
    void ppk2_worker_loop();
    void ppk2_worker_handle_command(const Ppk2Command& command);
    void ppk2_worker_cleanup();
    void ppk2_worker_close_session(bool power_off);
    std::string ppk2_worker_open_and_handshake(const std::string& device,
                                               uint32_t gen,
                                               int smu,
                                               int vdd_mv,
                                               int rate_index);
    void ppk2_worker_stream_step();
    void ppk2_worker_flush_batch();
    void ppk2_worker_reset_stream_state(bool new_stream = false);
    void ppk2_worker_process_samples(const std::vector<model::Ppk2Sample>& samples);
    void ppk2_worker_emit_point(const model::Ppk2Point& point);
    void ppk2_worker_finish_log(const std::string& error);
    void ppk2_post_connection(uint32_t gen,
                              bool ok,
                              const std::string& error,
                              const std::string& hw = {},
                              const std::string& device = {});
    void ppk2_post_state(uint32_t gen);
    void ppk2_post_log(uint32_t gen,
                       uint32_t req,
                       bool active,
                       const std::string& path,
                       uint64_t samples,
                       const std::string& error);
    void ppk2_apply_connection(uint32_t gen,
                               bool ok,
                               const std::string& error,
                               const std::string& hw = {},
                               const std::string& device = {});
    void ppk2_apply_state(uint32_t gen, bool smu, bool output, int vdd, int rate_index,
                          bool streaming);
    void ppk2_apply_log(uint32_t gen,
                        uint32_t req,
                        bool active,
                        const std::string& path,
                        uint64_t samples,
                        const std::string& error);
    void ppk2_apply_batch(const Ppk2UiBatch& batch);
    void ppk2_apply_storage(const model::Ppk2StorageInfo& info,
                            const std::vector<model::Ppk2LogEntry>& logs);
    void ppk2_apply_loaded(uint32_t load_gen,
                           bool ok,
                           std::shared_ptr<model::Ppk2LogData> data,
                           const std::string& name,
                           const std::string& error);
    void ppk2_request_storage_scan();
    void ppk2_confirm_delete_log();
    void ppk2_cancel_log_delete();
    bool handle_ppk2_overlay_key(uint32_t key);
    bool handle_ppk2_page_key(uint32_t key);
    void ppk2_apply_power_drafts();
    void ppk2_apply_output(bool on);
    void ppk2_stop_logging_async();
    void ppk2_open_ports_picker();
    void start_ppk2_storage_timer();
    void stop_ppk2_storage_timer();
    static void ppk2_storage_timer_cb(lv_timer_t* timer);

    model::BaseModel model_;

    reactive::StringSubject<40> title_subject_;
    reactive::BoolSubject dark_mode_subject_;
    reactive::IntSubject current_page_subject_;
    reactive::BoolSubject quit_requested_subject_;
    reactive::IntSubject nav_rev_subject_;
    reactive::IntSubject ppk2_rev_subject_;

    // async
    std::thread worker_;
    std::mutex job_mutex_;
    std::condition_variable job_cv_;
    std::deque<std::function<void()>> jobs_;
    bool worker_stop_{false};
    std::mutex ui_mutex_;
    std::deque<std::function<void()>> ui_jobs_;
    std::atomic<bool> shutting_down_{false};
    lv_timer_t* async_timer_{nullptr};
    bool started_{false};


    // handlers
    ToastHandler toast_handler_{nullptr};
    void* toast_user_data_{nullptr};

    // ppk2 state (UI thread)
    Ppk2Phase ppk2_phase_{Ppk2Phase::Disconnected};
    std::string ppk2_error_;
    std::string ppk2_hw_;
    bool ppk2_smu_{true};
    bool ppk2_output_on_{false};
    bool ppk2_streaming_{false};
    int ppk2_vdd_mv_{3300};
    int ppk2_rate_index_{2};
    std::vector<model::SerialPort> ppk2_ports_;
    bool ppk2_ports_scan_inflight_{false};
    uint32_t ppk2_ports_gen_{0};
    bool ppk2_ports_autoconnect_{false};
    bool ppk2_ports_toast_{false};
    std::string ppk2_last_good_device_;
    int ppk2_port_index_{0};
    uint32_t ppk2_conn_gen_{0};
    std::atomic<uint32_t> ppk2_epoch_{0};
    std::atomic<int> ppk2_ui_batches_{0};
    bool ppk2_batch_bump_pending_{false};
    std::chrono::steady_clock::time_point ppk2_last_batch_bump_{};
    std::deque<model::Ppk2Point> ppk2_live_points_;
    model::Ppk2Stats ppk2_live_stats_;
    double ppk2_live_sum_ua_{0.0};
    double ppk2_live_valid_dt_{0.0};
    double ppk2_live_rate_hz_{0.0};
    double ppk2_live_ua_{0.0};
    uint8_t ppk2_live_logic_{0};
    uint64_t ppk2_dropped_{0};
    bool ppk2_logging_{false};
    uint32_t ppk2_log_req_{0};
    uint32_t ppk2_log_seq_{0};
    std::string ppk2_log_path_;
    std::string ppk2_log_error_;
    uint64_t ppk2_log_samples_{0};
    model::Ppk2StorageInfo ppk2_storage_;
    std::vector<model::Ppk2LogEntry> ppk2_logs_;
    uint32_t ppk2_storage_gen_{0};
    bool ppk2_scan_inflight_{false};
    bool ppk2_scan_pending_{false};
    lv_timer_t* ppk2_storage_timer_{nullptr};
    std::shared_ptr<model::Ppk2LogData> ppk2_loaded_;
    bool ppk2_viewing_log_{false};
    std::string ppk2_viewed_name_;
    bool ppk2_loading_log_{false};
    uint32_t ppk2_load_gen_{0};
    bool ppk2_chart_mode_{false};
    int ppk2_zoom_{0};
    int ppk2_pan_{0};
    int ppk2_y_pan_{0};
    Ppk2Overlay ppk2_overlay_{Ppk2Overlay::None};
    int ppk2_port_row_{0};
    int ppk2_power_row_{0};
    int ppk2_draft_smu_{1};
    int ppk2_draft_output_{0};
    int ppk2_draft_vdd_mv_{3300};
    int ppk2_draft_rate_index_{2};
    int ppk2_draft_language_{0};
    int ppk2_draft_theme_{0};
    int ppk2_draft_autoconnect_{1};
    int ppk2_language_{0};
    int ppk2_language_orig_{0};
    int ppk2_theme_orig_{0};
    bool ppk2_auto_connect_{true};
    int ppk2_log_row_{0};
    bool ppk2_log_delete_confirm_{false};
    int ppk2_log_delete_option_{0};
    std::string ppk2_log_delete_path_;
    std::string ppk2_log_delete_name_;
    int ppk2_confirm_option_{1};

    // ppk2 worker (thread-owned)
    std::thread ppk2_thread_;
    std::mutex ppk2_cmd_mutex_;
    std::condition_variable ppk2_cmd_cv_;
    std::deque<Ppk2Command> ppk2_cmds_;
    std::atomic<bool> ppk2_stop_{false};
    std::unique_ptr<model::SerialSession> ppk2_session_;
    model::Ppk2Decoder ppk2_decoder_;
    model::Ppk2LogWriter ppk2_writer_;
    model::Ppk2Metadata ppk2_meta_;
    uint32_t ppk2_w_gen_{0};
    uint32_t ppk2_w_log_req_{0};
    bool ppk2_w_smu_{true};
    bool ppk2_w_output_{false};
    bool ppk2_w_streaming_{false};
    int ppk2_w_vdd_mv_{3300};
    int ppk2_w_rate_index_{2};
    double ppk2_w_hw_rate_{0.0};
    uint64_t ppk2_w_rate_words_{0};
    std::chrono::steady_clock::time_point ppk2_w_rate_window_start_{};
    double ppk2_w_bucket_accum_{0.0};
    int ppk2_w_bucket_count_{0};
    double ppk2_w_bucket_sum_{0.0};
    int ppk2_w_bucket_valid_{0};
    uint8_t ppk2_w_bucket_logic_{0};
    double ppk2_w_live_ua_{0.0};
    uint8_t ppk2_w_live_logic_{0};
    bool ppk2_w_gap_open_{false};
    uint64_t ppk2_w_last_dropped_{0};
    std::vector<model::Ppk2Point> ppk2_w_batch_;
    std::chrono::steady_clock::time_point ppk2_w_last_flush_{};
};

} // namespace viewmodel
