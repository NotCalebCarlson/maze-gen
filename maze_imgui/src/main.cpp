#include "maze.hpp"
#include "renderer.hpp"

#include "imgui.h"
#include "imgui_impl_glfw.h"
#include "imgui_impl_opengl3.h"

#include <GLFW/glfw3.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <deque>
#include <iostream>
#include <mutex>
#include <random>
#include <string>
#include <thread>
#include <vector>

namespace {

int run_headless_tests() {
    using namespace maze;

    std::cout << "Running C++ Maze + Renderer headless tests...\n";

    // 1. Multi-seed generation, structural checks, and iterative solver
    for (uint32_t seed = 0; seed < 25; ++seed) {
        MazeConfig cfg;
        cfg.width = 201;
        cfg.height = 151;
        cfg.min_path_length = 50;
        cfg.allow_orphans = false;
        cfg.seed = seed;

        MazeGenerator gen;
        gen.generate_all(cfg);
        MazeGrid& grid = gen.grid();
        if (grid.width() != 201 || grid.height() != 151) {
            std::cerr << "Unexpected grid dimensions\n";
            return 1;
        }
        for (int32_t x = 0; x < grid.width(); ++x) {
            if (grid.at(x, 0).type != CellType::Wall || grid.at(x, grid.height() - 1).type != CellType::Wall) {
                std::cerr << "Border wall missing on top/bottom\n";
                return 1;
            }
        }
        for (int32_t y = 0; y < grid.height(); ++y) {
            if (grid.at(0, y).type != CellType::Wall || grid.at(grid.width() - 1, y).type != CellType::Wall) {
                std::cerr << "Border wall missing on left/right\n";
                return 1;
            }
        }

        int32_t trace_len = 0;
        if (!trace_solution_iterative(grid, trace_len) || trace_len <= 0) {
            std::cerr << "Iterative solver failed on seed " << seed << "\n";
            return 1;
        }
    }

    // 2. Verify wave stepping grows all branches in lockstep
    {
        MazeConfig cfg;
        cfg.width = 61;
        cfg.height = 41;
        cfg.min_path_length = 10;
        cfg.seed = 7;

        MazeGenerator gen;
        gen.begin(cfg);
        std::vector<CellRegion> dirty;
        for (int wave = 0; wave < 5; ++wave) {
            dirty.clear();
            size_t expected_tips = gen.queue_size();
            gen.step_waves(1, dirty);
            if (dirty.size() != expected_tips) {
                std::cerr << "Wave " << wave << " advanced " << dirty.size() << " tips, expected " << expected_tips << "\n";
                return 1;
            }
        }
    }

    // 3. Large 4K maze generation + iterative solve
    {
        auto t0 = std::chrono::steady_clock::now();
        MazeConfig cfg;
        cfg.width = 1920 * 2;
        cfg.height = 1080 * 2;
        cfg.seed = 42;
        MazeGenerator gen;
        gen.generate_all(cfg);
        int32_t trace_len = 0;
        if (!trace_solution_iterative(gen.grid(), trace_len) || trace_len <= 0) {
            std::cerr << "Iterative solver failed on 3841x2161 maze\n";
            return 1;
        }
        double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        std::cout << "  3841x2161 generated & solved in " << secs << "s (trace len=" << trace_len << ")\n";
    }

    // 4. Unsolvable maze test
    {
        MazeGrid blocked(5, 5);
        for (int32_t x = 0; x < 5; ++x) {
            for (int32_t y = 0; y < 5; ++y) {
                blocked.at(x, y).type = CellType::Wall;
            }
        }
        blocked.at(1, 1).type = CellType::Start;
        blocked.at(3, 3).type = CellType::End;
        int32_t trace_len = 0;
        if (trace_solution_iterative(blocked, trace_len)) {
            std::cerr << "Expected unsolvable maze to return false\n";
            return 1;
        }
    }

    // 5. Dirty-region rendering parity vs full redraw (including wall_width=0 and path_length coloring)
    for (int test_case = 0; test_case < 2; ++test_case) {
        MazeConfig cfg;
        cfg.width = 61;
        cfg.height = 41;
        cfg.seed = 100 + static_cast<uint32_t>(test_case);

        RenderSettings settings;
        if (test_case == 0) {
            settings.wall_width = 2;
            settings.hall_width = 2;
            settings.offset = 3;
            settings.color_halls_by_length = false;
        } else {
            settings.wall_width = 0;
            settings.hall_width = 1;
            settings.offset = 0;
            settings.color_halls_by_length = true;
            settings.length_color_scale = 3.0f;
        }

        MazeGenerator gen;
        gen.begin(cfg);

        MazeRenderer partial;
        partial.reset(gen.grid(), settings, false);

        std::vector<CellRegion> dirty;
        while (gen.step_waves(1, dirty)) {
            partial.draw_regions(gen.grid(), dirty, false);
            dirty.clear();
        }
        partial.draw_regions(gen.grid(), dirty, false);

        MazeRenderer full;
        full.reset(gen.grid(), settings, false);
        full.draw_full(gen.grid(), false);

        if (partial.pixels() != full.pixels()) {
            std::cerr << "Dirty-region pixel mismatch in test_case " << test_case << "\n";
            return 1;
        }
    }

    std::cout << "ALL C++ HEADLESS TESTS PASSED\n";
    return 0;
}

struct WorkerStats {
    int32_t grid_w = 0;
    int32_t grid_h = 0;
    int32_t pixel_w = 0;
    int32_t pixel_h = 0;
    int32_t steps_done = 0;
    size_t queue_size = 0;
    int32_t orphans_connected = 0;
    int32_t encased_count = 0;
    bool is_finished = true;
    bool is_recording = false;
    bool solved = false;
    int32_t trace_length = 0;
    std::string status_message;
};

class MazeWorker {
public:
    enum class CommandType {
        GenerateAnimated,
        GenerateInstant,
        StepOnce,
        Solve,
        ClearTrace,
        SavePng,
        SaveTxt,
        StopRecording,
    };

    struct Command {
        CommandType type;
        maze::MazeConfig config;
        std::string path;
        bool record = false;
        int32_t fps = 60;
    };

    MazeWorker() = default;
    ~MazeWorker() { stop(); }

    void start(const maze::MazeConfig& initial_cfg, const maze::RenderSettings& initial_render) {
        {
            std::lock_guard lock(mtx_);
            pending_render_settings_ = initial_render;
            render_settings_dirty_ = false;
            running_animation_ = true;
            cmd_queue_.push_back({CommandType::GenerateAnimated, initial_cfg, "", false, 60});
        }
        thread_ = std::thread(&MazeWorker::run, this);
    }

    void stop() {
        {
            std::lock_guard lock(mtx_);
            quit_ = true;
        }
        cv_.notify_all();
        if (thread_.joinable()) {
            thread_.join();
        }
    }

    void post_command(Command cmd) {
        {
            std::lock_guard lock(mtx_);
            cmd_queue_.push_back(std::move(cmd));
        }
        cv_.notify_one();
    }

    void set_render_settings(const maze::RenderSettings& settings) {
        {
            std::lock_guard lock(mtx_);
            pending_render_settings_ = settings;
            render_settings_dirty_ = true;
        }
        cv_.notify_one();
    }

    void set_playback(bool running, bool wave_mode, int32_t waves_per_tick, int32_t steps_per_tick, int32_t tick_delay_ms) {
        {
            std::lock_guard lock(mtx_);
            running_animation_ = running;
            wave_mode_ = wave_mode;
            waves_per_tick_ = std::max(1, waves_per_tick);
            steps_per_tick_ = std::max(1, steps_per_tick);
            tick_delay_ms_ = std::clamp(tick_delay_ms, 0, 500);
        }
        cv_.notify_one();
    }

    void consume_updates(
        WorkerStats& out_stats,
        bool& out_has_full,
        int32_t& out_w,
        int32_t& out_h,
        std::vector<uint8_t>& out_full_pixels,
        std::vector<maze::DirtyPatch>& out_patches
    ) {
        std::lock_guard lock(mtx_);
        out_stats = stats_;
        out_has_full = has_full_frame_;
        if (has_full_frame_) {
            out_w = full_w_;
            out_h = full_h_;
            out_full_pixels.swap(full_pixels_);
            has_full_frame_ = false;
            pending_patches_.clear();
            out_patches.clear();
        } else {
            out_patches.swap(pending_patches_);
        }
    }

private:
    void publish_full_locked() {
        full_w_ = cpu_renderer_.pixel_width();
        full_h_ = cpu_renderer_.pixel_height();
        full_pixels_ = cpu_renderer_.pixels();
        has_full_frame_ = true;
        pending_patches_.clear();
        sync_stats_locked();
    }

    void publish_patches_locked(std::vector<maze::DirtyPatch>& patches) {
        if (has_full_frame_ || pending_patches_.size() + patches.size() > 4096) {
            publish_full_locked();
            return;
        }
        pending_patches_.insert(
            pending_patches_.end(),
            std::make_move_iterator(patches.begin()),
            std::make_move_iterator(patches.end())
        );
        sync_stats_locked();
    }

    void sync_stats_locked() {
        stats_.grid_w = generator_.grid().width();
        stats_.grid_h = generator_.grid().height();
        stats_.pixel_w = cpu_renderer_.pixel_width();
        stats_.pixel_h = cpu_renderer_.pixel_height();
        stats_.steps_done = generator_.steps_done();
        stats_.queue_size = generator_.queue_size();
        stats_.orphans_connected = generator_.orphans_connected();
        stats_.encased_count = generator_.encased_count();
        stats_.is_finished = generator_.is_finished();
        stats_.is_recording = cpu_renderer_.is_recording();
        stats_.solved = solved_;
        stats_.trace_length = trace_length_;
        stats_.status_message = status_message_;
    }

    void run() {
        maze::RenderSettings active_render;
        {
            std::lock_guard lock(mtx_);
            active_render = pending_render_settings_;
        }

        std::vector<maze::CellRegion> dirty;
        auto next_tick = std::chrono::steady_clock::now();

        while (true) {
            Command cmd{};
            bool has_cmd = false;
            bool apply_render = false;
            bool do_step = false;
            bool wave_mode = true;
            int32_t waves_per_tick = 1;
            int32_t steps_per_tick = 24;
            int32_t tick_delay_ms = 16;

            {
                std::unique_lock lock(mtx_);
                auto has_work = [&] {
                    return quit_ || !cmd_queue_.empty() || render_settings_dirty_ ||
                           (running_animation_ && !generator_.is_finished());
                };

                if (!has_work()) {
                    cv_.wait(lock, has_work);
                } else if (cmd_queue_.empty() && !render_settings_dirty_ &&
                           running_animation_ && !generator_.is_finished() && tick_delay_ms_ > 0) {
                    cv_.wait_until(lock, next_tick, [&] {
                        return quit_ || !cmd_queue_.empty() || render_settings_dirty_ || !running_animation_;
                    });
                }

                if (quit_) break;

                if (!cmd_queue_.empty()) {
                    cmd = std::move(cmd_queue_.front());
                    cmd_queue_.pop_front();
                    has_cmd = true;
                } else if (render_settings_dirty_) {
                    active_render = pending_render_settings_;
                    render_settings_dirty_ = false;
                    apply_render = true;
                } else if (running_animation_ && !generator_.is_finished()) {
                    do_step = true;
                    wave_mode = wave_mode_;
                    waves_per_tick = waves_per_tick_;
                    steps_per_tick = steps_per_tick_;
                    tick_delay_ms = tick_delay_ms_;
                }
            }

            if (has_cmd) {
                handle_command(cmd, active_render);
                next_tick = std::chrono::steady_clock::now();
                continue;
            }

            if (apply_render) {
                cpu_renderer_.update_settings(generator_.grid(), active_render, false);
                std::lock_guard lock(mtx_);
                publish_full_locked();
                continue;
            }

            if (do_step) {
                dirty.clear();
                bool still_running = wave_mode
                                         ? generator_.step_waves(waves_per_tick, dirty)
                                         : generator_.step(steps_per_tick, dirty);

                if (!still_running) {
                    cpu_renderer_.draw_full(generator_.grid(), false);
                    if (cpu_renderer_.is_recording()) {
                        cpu_renderer_.record_frame();
                        cpu_renderer_.stop_recording();
                        status_message_ = std::string("Saved video to ") + cpu_renderer_.video_path();
                    } else {
                        status_message_ = "Generation finished.";
                    }
                    std::lock_guard lock(mtx_);
                    running_animation_ = false;
                    publish_full_locked();
                } else if (!dirty.empty()) {
                    auto patches = cpu_renderer_.draw_regions_collect(generator_.grid(), dirty);
                    if (cpu_renderer_.is_recording()) {
                        cpu_renderer_.record_frame();
                    }
                    std::lock_guard lock(mtx_);
                    publish_patches_locked(patches);
                }

                if (tick_delay_ms > 0) {
                    auto now = std::chrono::steady_clock::now();
                    next_tick += std::chrono::milliseconds(tick_delay_ms);
                    if (next_tick < now) {
                        next_tick = now;
                    }
                }
            }
        }

        cpu_renderer_.stop_recording();
    }

    void handle_command(const Command& cmd, maze::RenderSettings& active_render) {
        {
            std::lock_guard lock(mtx_);
            if (render_settings_dirty_) {
                active_render = pending_render_settings_;
                render_settings_dirty_ = false;
            }
        }

        switch (cmd.type) {
            case CommandType::GenerateAnimated: {
                cpu_renderer_.stop_recording();
                solved_ = false;
                trace_length_ = 0;
                status_message_.clear();
                generator_.begin(cmd.config);
                cpu_renderer_.reset(generator_.grid(), active_render, false);
                if (cmd.record) {
                    if (cpu_renderer_.start_recording(cmd.path, cmd.fps)) {
                        status_message_ = std::string("Recording ") + cmd.path;
                    } else {
                        status_message_ = "Failed to start ffmpeg recording.";
                    }
                }
                std::lock_guard lock(mtx_);
                running_animation_ = true;
                publish_full_locked();
                break;
            }
            case CommandType::GenerateInstant: {
                cpu_renderer_.stop_recording();
                solved_ = false;
                trace_length_ = 0;
                generator_.generate_all(cmd.config);
                cpu_renderer_.reset(generator_.grid(), active_render, false);
                status_message_ = "Generated instantly.";
                std::lock_guard lock(mtx_);
                running_animation_ = false;
                publish_full_locked();
                break;
            }
            case CommandType::StepOnce: {
                if (generator_.is_finished()) break;
                std::vector<maze::CellRegion> dirty;
                bool wave_mode = true;
                {
                    std::lock_guard lock(mtx_);
                    wave_mode = wave_mode_;
                }
                bool still = wave_mode
                                 ? generator_.step_waves(1, dirty)
                                 : generator_.step(1, dirty);
                if (!still) {
                    cpu_renderer_.draw_full(generator_.grid(), false);
                    if (cpu_renderer_.is_recording()) {
                        cpu_renderer_.record_frame();
                        cpu_renderer_.stop_recording();
                        status_message_ = std::string("Saved video to ") + cpu_renderer_.video_path();
                    } else {
                        status_message_ = "Generation finished.";
                    }
                    std::lock_guard lock(mtx_);
                    publish_full_locked();
                } else {
                    auto patches = cpu_renderer_.draw_regions_collect(generator_.grid(), dirty);
                    if (cpu_renderer_.is_recording()) {
                        cpu_renderer_.record_frame();
                    }
                    std::lock_guard lock(mtx_);
                    publish_patches_locked(patches);
                }
                break;
            }
            case CommandType::Solve: {
                maze::clear_trace(generator_.grid());
                solved_ = maze::trace_solution_iterative(generator_.grid(), trace_length_);
                cpu_renderer_.draw_full(generator_.grid(), false);
                status_message_ = solved_
                                      ? ("Solved! Trace cells: " + std::to_string(trace_length_))
                                      : "No solution found!";
                std::lock_guard lock(mtx_);
                publish_full_locked();
                break;
            }
            case CommandType::ClearTrace: {
                maze::clear_trace(generator_.grid());
                solved_ = false;
                trace_length_ = 0;
                cpu_renderer_.draw_full(generator_.grid(), false);
                status_message_.clear();
                std::lock_guard lock(mtx_);
                publish_full_locked();
                break;
            }
            case CommandType::SavePng: {
                status_message_ = cpu_renderer_.save_png(cmd.path)
                                      ? (std::string("Saved ") + cmd.path)
                                      : "Failed to save PNG (is ffmpeg installed?).";
                std::lock_guard lock(mtx_);
                sync_stats_locked();
                break;
            }
            case CommandType::SaveTxt: {
                status_message_ = maze::save_maze(generator_.grid(), cmd.path)
                                      ? (std::string("Saved ") + cmd.path)
                                      : "Failed to save TXT.";
                std::lock_guard lock(mtx_);
                sync_stats_locked();
                break;
            }
            case CommandType::StopRecording: {
                cpu_renderer_.stop_recording();
                status_message_ = "Stopped recording.";
                std::lock_guard lock(mtx_);
                sync_stats_locked();
                break;
            }
        }
    }

    std::thread thread_;
    std::mutex mtx_;
    std::condition_variable cv_;

    bool quit_ = false;
    std::deque<Command> cmd_queue_;
    maze::RenderSettings pending_render_settings_;
    bool render_settings_dirty_ = false;

    bool running_animation_ = true;
    bool wave_mode_ = true;
    int32_t waves_per_tick_ = 1;
    int32_t steps_per_tick_ = 24;
    int32_t tick_delay_ms_ = 16;

    maze::MazeGenerator generator_;
    maze::MazeRenderer cpu_renderer_;
    bool solved_ = false;
    int32_t trace_length_ = 0;
    std::string status_message_;

    WorkerStats stats_;
    bool has_full_frame_ = false;
    int32_t full_w_ = 0;
    int32_t full_h_ = 0;
    std::vector<uint8_t> full_pixels_;
    std::vector<maze::DirtyPatch> pending_patches_;
};

struct AppState {
    maze::MazeConfig config;
    maze::RenderSettings render_settings;
    maze::GlTexture gl_texture;
    MazeWorker worker;
    WorkerStats stats;

    bool running_animation = true;
    bool wave_mode = true;
    int32_t waves_per_tick = 1;
    int32_t steps_per_tick = 24;
    int32_t tick_delay_ms = 16;

    bool show_ui = true;
    bool fullscreen = true;
    int32_t windowed_x = 100;
    int32_t windowed_y = 100;
    int32_t windowed_w = 1280;
    int32_t windowed_h = 800;

    bool fit_to_window = true;
    float zoom = 1.0f;
    ImVec2 pan{0.0f, 0.0f};

    bool record_on_generate = false;
    char video_path_buf[256] = "maze_cpp.webm";
    int32_t video_fps = 60;
    char png_path_buf[256] = "maze_cpp.png";
    char txt_path_buf[256] = "maze_cpp.txt";

    std::array<float, 3> wall_col_f{100.f / 255.f, 100.f / 255.f, 100.f / 255.f};
    std::array<float, 3> hall_col_f{0.f, 0.f, 0.f};
    std::array<float, 3> trace_col_f{1.f, 80.f / 255.f, 80.f / 255.f};
    std::array<float, 3> start_col_f{60.f / 255.f, 220.f / 255.f, 100.f / 255.f};
    std::array<float, 3> end_col_f{80.f / 255.f, 160.f / 255.f, 1.f};
};

void sync_colors(AppState& app) {
    auto to_u8 = [](const std::array<float, 3>& f) -> std::array<uint8_t, 3> {
        return {
            static_cast<uint8_t>(std::clamp(f[0] * 255.0f, 0.0f, 255.0f)),
            static_cast<uint8_t>(std::clamp(f[1] * 255.0f, 0.0f, 255.0f)),
            static_cast<uint8_t>(std::clamp(f[2] * 255.0f, 0.0f, 255.0f)),
        };
    };
    app.render_settings.wall_color = to_u8(app.wall_col_f);
    app.render_settings.hall_color = to_u8(app.hall_col_f);
    app.render_settings.trace_color = to_u8(app.trace_col_f);
    app.render_settings.start_color = to_u8(app.start_col_f);
    app.render_settings.end_color = to_u8(app.end_col_f);
}

void toggle_fullscreen(GLFWwindow* window, AppState& app) {
    app.fullscreen = !app.fullscreen;
    if (app.fullscreen) {
        glfwGetWindowPos(window, &app.windowed_x, &app.windowed_y);
        glfwGetWindowSize(window, &app.windowed_w, &app.windowed_h);
        GLFWmonitor* mon = glfwGetPrimaryMonitor();
        const GLFWvidmode* mode = glfwGetVideoMode(mon);
        glfwSetWindowMonitor(window, mon, 0, 0, mode->width, mode->height, mode->refreshRate);
    } else {
        glfwSetWindowMonitor(window, nullptr, app.windowed_x, app.windowed_y, app.windowed_w, app.windowed_h, 0);
    }
}

void glfw_error_callback(int error, const char* description) {
    std::cerr << "GLFW Error " << error << ": " << description << "\n";
}

} // namespace

int main(int argc, char** argv) {
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--test") == 0) {
            return run_headless_tests();
        }
    }

    glfwSetErrorCallback(glfw_error_callback);
    if (!glfwInit()) {
        return 1;
    }

    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 3);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);

    GLFWmonitor* primary = glfwGetPrimaryMonitor();
    const GLFWvidmode* mode = primary ? glfwGetVideoMode(primary) : nullptr;
    int init_w = mode ? mode->width : 1280;
    int init_h = mode ? mode->height : 800;

    GLFWwindow* window = glfwCreateWindow(init_w, init_h, "Maze Generator & Solver (Dear ImGui)", primary, nullptr);
    if (!window) {
        glfwTerminate();
        return 1;
    }
    glfwMakeContextCurrent(window);
    glfwSwapInterval(1);

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    ImGui::StyleColorsDark();

    ImGui_ImplGlfw_InitForOpenGL(window, true);
    ImGui_ImplOpenGL3_Init("#version 330");

    AppState app;
    app.config.width = 401;
    app.config.height = 241;
    app.render_settings.wall_width = 2;
    app.render_settings.hall_width = 2;
    sync_colors(app);

    app.worker.start(app.config, app.render_settings);
    app.worker.set_playback(app.running_animation, app.wave_mode, app.waves_per_tick, app.steps_per_tick, app.tick_delay_ms);

    std::vector<uint8_t> upload_full_buf;
    std::vector<maze::DirtyPatch> upload_patches;
    std::mt19937 seed_rng(std::random_device{}());

    while (!glfwWindowShouldClose(window)) {
        glfwPollEvents();

        if (ImGui::IsKeyPressed(ImGuiKey_F11, false)) {
            toggle_fullscreen(window, app);
        }
        if (ImGui::IsKeyPressed(ImGuiKey_Tab, false) && !io.WantTextInput) {
            app.show_ui = !app.show_ui;
        }

        // Pull latest rendered frame/patches from the background worker thread and upload to OpenGL.
        bool has_full = false;
        int32_t full_w = 0, full_h = 0;
        app.worker.consume_updates(app.stats, has_full, full_w, full_h, upload_full_buf, upload_patches);
        if (app.stats.is_finished && app.running_animation) {
            app.running_animation = false;
        }
        if (has_full) {
            app.gl_texture.upload_full(full_w, full_h, upload_full_buf.data());
        } else if (!upload_patches.empty()) {
            app.gl_texture.upload_patches(upload_patches);
        }

        ImGui_ImplOpenGL3_NewFrame();
        ImGui_ImplGlfw_NewFrame();
        ImGui::NewFrame();

        int disp_w = 0, disp_h = 0;
        glfwGetFramebufferSize(window, &disp_w, &disp_h);
        float view_w = io.DisplaySize.x > 0.0f ? io.DisplaySize.x : static_cast<float>(disp_w);
        float view_h = io.DisplaySize.y > 0.0f ? io.DisplaySize.y : static_cast<float>(disp_h);

        bool has_tex = app.gl_texture.id() != 0 && app.gl_texture.width() > 0 && app.gl_texture.height() > 0;
        float tex_w = has_tex ? static_cast<float>(app.gl_texture.width()) : 0.0f;
        float tex_h = has_tex ? static_cast<float>(app.gl_texture.height()) : 0.0f;

        if (!io.WantCaptureMouse) {
            if (io.MouseWheel != 0.0f && has_tex) {
                float old_zoom = app.fit_to_window
                                     ? std::min(view_w / tex_w, view_h / tex_h)
                                     : app.zoom;
                ImVec2 old_pan = app.fit_to_window ? ImVec2(0.0f, 0.0f) : app.pan;
                float old_x0 = (view_w - tex_w * old_zoom) * 0.5f + old_pan.x;
                float old_y0 = (view_h - tex_h * old_zoom) * 0.5f + old_pan.y;

                float tex_x = (io.MousePos.x - old_x0) / old_zoom;
                float tex_y = (io.MousePos.y - old_y0) / old_zoom;

                float new_zoom = std::clamp(old_zoom * std::pow(1.15f, io.MouseWheel), 0.1f, 32.0f);
                float new_x0 = io.MousePos.x - tex_x * new_zoom;
                float new_y0 = io.MousePos.y - tex_y * new_zoom;

                app.fit_to_window = false;
                app.zoom = new_zoom;
                app.pan.x = new_x0 - (view_w - tex_w * new_zoom) * 0.5f;
                app.pan.y = new_y0 - (view_h - tex_h * new_zoom) * 0.5f;
            }
            if (ImGui::IsMouseDragging(ImGuiMouseButton_Left)) {
                app.pan.x += io.MouseDelta.x;
                app.pan.y += io.MouseDelta.y;
            }
        }

        if (has_tex) {
            float draw_w = tex_w * app.zoom;
            float draw_h = tex_h * app.zoom;

            if (app.fit_to_window) {
                float scale = std::min(view_w / tex_w, view_h / tex_h);
                draw_w = tex_w * scale;
                draw_h = tex_h * scale;
                app.pan = ImVec2(0.0f, 0.0f);
            }

            float x0 = (view_w - draw_w) * 0.5f + app.pan.x;
            float y0 = (view_h - draw_h) * 0.5f + app.pan.y;
            ImGui::GetBackgroundDrawList()->AddImage(
                static_cast<ImTextureID>(static_cast<intptr_t>(app.gl_texture.id())),
                ImVec2(x0, y0),
                ImVec2(x0 + draw_w, y0 + draw_h)
            );
        }

        if (app.show_ui) {
            ImGui::SetNextWindowPos(ImVec2(16, 16), ImGuiCond_FirstUseEver);
            ImGui::SetNextWindowSize(ImVec2(390, 760), ImGuiCond_FirstUseEver);
            if (ImGui::Begin("Maze Controls (Tab: Hide, F11: Fullscreen)")) {
                if (ImGui::CollapsingHeader("Generation", ImGuiTreeNodeFlags_DefaultOpen)) {
                    ImGui::InputInt("Width", &app.config.width, 2, 50);
                    ImGui::InputInt("Height", &app.config.height, 2, 50);
                    app.config.width = std::clamp(app.config.width, 3, 8191);
                    app.config.height = std::clamp(app.config.height, 5, 8191);

                    ImGui::InputInt("Min Path Length", &app.config.min_path_length, 5, 25);
                    app.config.min_path_length = std::max(0, app.config.min_path_length);

                    ImGui::Checkbox("Allow Orphans", &app.config.allow_orphans);

                    int seed_i = static_cast<int>(app.config.seed);
                    if (ImGui::InputInt("Seed", &seed_i)) {
                        app.config.seed = static_cast<uint32_t>(seed_i);
                    }
                    ImGui::SameLine();
                    if (ImGui::Button("Random")) {
                        app.config.seed = seed_rng();
                    }
                }

                if (ImGui::CollapsingHeader("Action Probabilities")) {
                    for (size_t i = 0; i < maze::kDefaultProbabilities.size(); ++i) {
                        float w = static_cast<float>(app.config.weights[i]);
                        if (ImGui::SliderFloat(maze::kDefaultProbabilities[i].name, &w, 0.0f, 20.0f, "%.2f")) {
                            app.config.weights[i] = static_cast<double>(w);
                        }
                    }
                    if (ImGui::Button("Reset Weights")) {
                        for (size_t i = 0; i < 8; ++i) {
                            app.config.weights[i] = maze::kDefaultProbabilities[i].weight;
                        }
                    }
                }

                if (ImGui::CollapsingHeader("Renderer & Playback", ImGuiTreeNodeFlags_DefaultOpen)) {
                    bool render_dirty = false;
                    render_dirty |= ImGui::SliderInt("Wall Width", &app.render_settings.wall_width, 0, 12);
                    render_dirty |= ImGui::SliderInt("Hall Width", &app.render_settings.hall_width, 1, 12);
                    render_dirty |= ImGui::SliderInt("Offset", &app.render_settings.offset, 0, 32);
                    render_dirty |= ImGui::Checkbox("Color Halls by Length", &app.render_settings.color_halls_by_length);
                    if (app.render_settings.color_halls_by_length) {
                        render_dirty |= ImGui::SliderFloat("Length Scale", &app.render_settings.length_color_scale, 0.1f, 10.0f, "%.2f");
                    }
                    render_dirty |= ImGui::ColorEdit3("Wall Color", app.wall_col_f.data());
                    render_dirty |= ImGui::ColorEdit3("Hall Color", app.hall_col_f.data());
                    render_dirty |= ImGui::ColorEdit3("Trace Color", app.trace_col_f.data());
                    render_dirty |= ImGui::ColorEdit3("Start Color", app.start_col_f.data());
                    render_dirty |= ImGui::ColorEdit3("End Color", app.end_col_f.data());

                    if (render_dirty) {
                        sync_colors(app);
                        app.worker.set_render_settings(app.render_settings);
                    }

                    ImGui::Separator();
                    bool playback_dirty = false;
                    playback_dirty |= ImGui::Checkbox("Wave Mode (All Branches)", &app.wave_mode);
                    if (app.wave_mode) {
                        playback_dirty |= ImGui::SliderInt("Waves / Tick", &app.waves_per_tick, 1, 50);
                    } else {
                        playback_dirty |= ImGui::SliderInt("Steps / Tick", &app.steps_per_tick, 1, 5000);
                    }
                    playback_dirty |= ImGui::SliderInt("Tick Delay (ms)", &app.tick_delay_ms, 0, 200);
                    if (playback_dirty) {
                        app.worker.set_playback(app.running_animation, app.wave_mode, app.waves_per_tick, app.steps_per_tick, app.tick_delay_ms);
                    }

                    ImGui::Checkbox("Fit to Window", &app.fit_to_window);
                    if (!app.fit_to_window) {
                        ImGui::SliderFloat("Zoom", &app.zoom, 0.25f, 16.0f, "%.2fx");
                        if (ImGui::Button("1:1 Pixel-Perfect")) {
                            app.zoom = 1.0f;
                            app.pan = ImVec2(0.0f, 0.0f);
                        }
                    }
                }

                if (ImGui::CollapsingHeader("Actions & Export", ImGuiTreeNodeFlags_DefaultOpen)) {
                    if (ImGui::Button("Generate Animated")) {
                        app.running_animation = true;
                        app.worker.set_playback(true, app.wave_mode, app.waves_per_tick, app.steps_per_tick, app.tick_delay_ms);
                        app.worker.post_command({
                            MazeWorker::CommandType::GenerateAnimated,
                            app.config,
                            app.video_path_buf,
                            app.record_on_generate,
                            app.video_fps,
                        });
                    }
                    ImGui::SameLine();
                    if (ImGui::Button("Generate Instant")) {
                        app.running_animation = false;
                        app.worker.set_playback(false, app.wave_mode, app.waves_per_tick, app.steps_per_tick, app.tick_delay_ms);
                        app.worker.post_command({
                            MazeWorker::CommandType::GenerateInstant,
                            app.config,
                            "",
                            false,
                            app.video_fps,
                        });
                    }

                    if (!app.stats.is_finished) {
                        if (ImGui::Button(app.running_animation ? "Pause" : "Resume")) {
                            app.running_animation = !app.running_animation;
                            app.worker.set_playback(app.running_animation, app.wave_mode, app.waves_per_tick, app.steps_per_tick, app.tick_delay_ms);
                        }
                        ImGui::SameLine();
                        if (ImGui::Button("Step") && !app.running_animation) {
                            app.worker.post_command({MazeWorker::CommandType::StepOnce, app.config, "", false, app.video_fps});
                        }
                    }

                    if (ImGui::Button("Solve (Iterative DFS)")) {
                        app.worker.post_command({MazeWorker::CommandType::Solve, app.config, "", false, app.video_fps});
                    }
                    ImGui::SameLine();
                    if (ImGui::Button("Clear Trace")) {
                        app.worker.post_command({MazeWorker::CommandType::ClearTrace, app.config, "", false, app.video_fps});
                    }

                    ImGui::Separator();
                    ImGui::Checkbox("Record .webm on Generate", &app.record_on_generate);
                    ImGui::InputText("Video Path", app.video_path_buf, sizeof(app.video_path_buf));
                    ImGui::InputInt("FPS", &app.video_fps);
                    app.video_fps = std::clamp(app.video_fps, 1, 240);
                    if (app.stats.is_recording && ImGui::Button("Stop Recording")) {
                        app.worker.post_command({MazeWorker::CommandType::StopRecording, app.config, "", false, app.video_fps});
                    }

                    ImGui::InputText("PNG Path", app.png_path_buf, sizeof(app.png_path_buf));
                    if (ImGui::Button("Save .png")) {
                        app.worker.post_command({MazeWorker::CommandType::SavePng, app.config, app.png_path_buf, false, app.video_fps});
                    }
                    ImGui::InputText("TXT Path", app.txt_path_buf, sizeof(app.txt_path_buf));
                    if (ImGui::Button("Save .txt")) {
                        app.worker.post_command({MazeWorker::CommandType::SaveTxt, app.config, app.txt_path_buf, false, app.video_fps});
                    }
                }

                if (ImGui::CollapsingHeader("Stats", ImGuiTreeNodeFlags_DefaultOpen)) {
                    ImGui::Text("Grid: %dx%d | Canvas: %dx%d px",
                                app.stats.grid_w,
                                app.stats.grid_h,
                                app.stats.pixel_w,
                                app.stats.pixel_h);
                    ImGui::Text("Steps: %d | Queue: %zu | Orphans: %d | Encased: %d",
                                app.stats.steps_done,
                                app.stats.queue_size,
                                app.stats.orphans_connected,
                                app.stats.encased_count);
                    ImGui::Text("UI FPS: %.1f | Recording: %s", io.Framerate, app.stats.is_recording ? "YES" : "NO");
                    if (!app.stats.status_message.empty()) {
                        ImGui::TextWrapped("%s", app.stats.status_message.c_str());
                    }
                }
            }
            ImGui::End();
        }

        ImGui::Render();
        glViewport(0, 0, disp_w, disp_h);
        glClearColor(0.06f, 0.06f, 0.07f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT);
        ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());

        glfwSwapBuffers(window);
    }

    app.worker.stop();
    app.gl_texture.release();
    ImGui_ImplOpenGL3_Shutdown();
    ImGui_ImplGlfw_Shutdown();
    ImGui::DestroyContext();
    glfwDestroyWindow(window);
    glfwTerminate();
    return 0;
}
