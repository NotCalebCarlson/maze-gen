#pragma once

#include "maze.hpp"

#include <array>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

namespace maze {

struct RenderSettings {
    int32_t wall_width = 1;
    int32_t hall_width = 1;
    int32_t offset = 0;
    bool color_halls_by_length = false;
    float length_color_scale = 1.5f;
    std::array<uint8_t, 3> wall_color = {100, 100, 100};
    std::array<uint8_t, 3> hall_color = {0, 0, 0};
    std::array<uint8_t, 3> trace_color = {255, 80, 80};
    std::array<uint8_t, 3> start_color = {60, 220, 100};
    std::array<uint8_t, 3> end_color = {80, 160, 255};
};

struct PixelRect {
    int32_t x = 0;
    int32_t y = 0;
    int32_t w = 0;
    int32_t h = 0;
};

struct DirtyPatch {
    PixelRect rect;
    std::vector<uint8_t> rgb;
};

class GlTexture {
public:
    ~GlTexture();
    void release();
    void upload_full(int32_t w, int32_t h, const uint8_t* rgb);
    void upload_patches(const std::vector<DirtyPatch>& patches);

    uint32_t id() const { return tex_id_; }
    int32_t width() const { return tex_w_; }
    int32_t height() const { return tex_h_; }

private:
    uint32_t tex_id_ = 0;
    int32_t tex_w_ = 0;
    int32_t tex_h_ = 0;
};

class MazeRenderer {
public:
    ~MazeRenderer();

    void reset(const MazeGrid& grid, const RenderSettings& settings, bool enable_gl);
    void update_settings(const MazeGrid& grid, const RenderSettings& settings, bool enable_gl);

    void draw_full(const MazeGrid& grid, bool enable_gl);
    void draw_regions(const MazeGrid& grid, const std::vector<CellRegion>& regions, bool enable_gl);
    std::vector<DirtyPatch> draw_regions_collect(const MazeGrid& grid, const std::vector<CellRegion>& regions);

    bool start_recording(const std::string& path, int32_t fps);
    void record_frame();
    bool stop_recording();
    bool is_recording() const { return ffmpeg_pipe_ != nullptr; }
    const std::string& video_path() const { return video_path_; }

    bool save_png(const std::string& path) const;

    int32_t pixel_width() const { return pixel_width_; }
    int32_t pixel_height() const { return pixel_height_; }
    uint32_t gl_texture() const { return gl_tex_; }
    const std::vector<uint8_t>& pixels() const { return pixels_; }
    std::array<uint8_t, 3> pixel_at(int32_t px, int32_t py) const;

    int32_t cell_pixel_pos(int32_t index) const;
    int32_t cell_size(int32_t index) const;

    void release_gl();

private:
    std::array<uint8_t, 3> color_for_cell(const MazeCell& cell) const;
    PixelRect draw_rect_region(const MazeGrid& grid, int32_t x1, int32_t y1, int32_t x2, int32_t y2);
    void fill_pixel_rect(int32_t x, int32_t y, int32_t w, int32_t h, std::array<uint8_t, 3> rgb);
    void ensure_gl_texture();
    void upload_full_gl();
    void upload_regions_gl(const std::vector<PixelRect>& rects);

    RenderSettings settings_;
    int32_t grid_width_ = 0;
    int32_t grid_height_ = 0;
    int32_t pixel_width_ = 0;
    int32_t pixel_height_ = 0;
    std::vector<uint8_t> pixels_;
    uint32_t gl_tex_ = 0;
    FILE* ffmpeg_pipe_ = nullptr;
    std::string video_path_;
};

} // namespace maze
