#include "renderer.hpp"

#include <GL/gl.h>
#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <sstream>

namespace maze {

GlTexture::~GlTexture() {
    release();
}

void GlTexture::release() {
    if (tex_id_ != 0) {
        glDeleteTextures(1, &tex_id_);
        tex_id_ = 0;
    }
    tex_w_ = 0;
    tex_h_ = 0;
}

void GlTexture::upload_full(int32_t w, int32_t h, const uint8_t* rgb) {
    if (w <= 0 || h <= 0 || rgb == nullptr) return;
    if (tex_id_ == 0) {
        glGenTextures(1, &tex_id_);
        glBindTexture(GL_TEXTURE_2D, tex_id_);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    } else {
        glBindTexture(GL_TEXTURE_2D, tex_id_);
    }
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
    glPixelStorei(GL_UNPACK_SKIP_PIXELS, 0);
    glPixelStorei(GL_UNPACK_SKIP_ROWS, 0);
    if (tex_w_ != w || tex_h_ != h) {
        tex_w_ = w;
        tex_h_ = h;
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB8, w, h, 0, GL_RGB, GL_UNSIGNED_BYTE, rgb);
    } else {
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, w, h, GL_RGB, GL_UNSIGNED_BYTE, rgb);
    }
}

void GlTexture::upload_patches(const std::vector<DirtyPatch>& patches) {
    if (patches.empty() || tex_id_ == 0) return;
    glBindTexture(GL_TEXTURE_2D, tex_id_);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
    glPixelStorei(GL_UNPACK_SKIP_PIXELS, 0);
    glPixelStorei(GL_UNPACK_SKIP_ROWS, 0);
    for (const auto& patch : patches) {
        if (patch.rect.w <= 0 || patch.rect.h <= 0 || patch.rgb.empty()) continue;
        glTexSubImage2D(GL_TEXTURE_2D, 0, patch.rect.x, patch.rect.y, patch.rect.w, patch.rect.h, GL_RGB, GL_UNSIGNED_BYTE, patch.rgb.data());
    }
}

MazeRenderer::~MazeRenderer() {
    stop_recording();
    release_gl();
}

void MazeRenderer::release_gl() {
    if (gl_tex_ != 0) {
        glDeleteTextures(1, &gl_tex_);
        gl_tex_ = 0;
    }
}

int32_t MazeRenderer::cell_pixel_pos(int32_t index) const {
    return settings_.offset + ((index + 1) / 2) * settings_.wall_width + (index / 2) * settings_.hall_width;
}

int32_t MazeRenderer::cell_size(int32_t index) const {
    return (index % 2 == 0) ? settings_.wall_width : settings_.hall_width;
}

std::array<uint8_t, 3> MazeRenderer::color_for_cell(const MazeCell& cell) const {
    switch (cell.type) {
        case CellType::Wall:
        case CellType::None:
            return settings_.wall_color;
        case CellType::Trace:
            return settings_.trace_color;
        case CellType::Start:
            return settings_.start_color;
        case CellType::End:
            return settings_.end_color;
        case CellType::Hall:
            if (settings_.color_halls_by_length) {
                float len = cell.has_path_length ? static_cast<float>(cell.path_length) : 0.0f;
                int32_t grey = static_cast<int32_t>(std::clamp(len * settings_.length_color_scale, 0.0f, 255.0f));
                uint8_t g = static_cast<uint8_t>(grey);
                return {g, g, g};
            }
            return settings_.hall_color;
    }
    return {0, 0, 0};
}

void MazeRenderer::fill_pixel_rect(int32_t x, int32_t y, int32_t w, int32_t h, std::array<uint8_t, 3> rgb) {
    if (w <= 0 || h <= 0) return;
    int32_t x_end = std::min(x + w, pixel_width_);
    int32_t y_end = std::min(y + h, pixel_height_);
    int32_t x_start = std::max(0, x);
    int32_t y_start = std::max(0, y);
    if (x_start >= x_end || y_start >= y_end) return;

    for (int32_t py = y_start; py < y_end; ++py) {
        size_t row_off = (static_cast<size_t>(py) * pixel_width_ + x_start) * 3;
        for (int32_t px = x_start; px < x_end; ++px) {
            pixels_[row_off] = rgb[0];
            pixels_[row_off + 1] = rgb[1];
            pixels_[row_off + 2] = rgb[2];
            row_off += 3;
        }
    }
}

PixelRect MazeRenderer::draw_rect_region(const MazeGrid& grid, int32_t x1, int32_t y1, int32_t x2, int32_t y2) {
    x1 = std::max(0, x1);
    y1 = std::max(0, y1);
    x2 = std::min(grid_width_ - 1, x2);
    y2 = std::min(grid_height_ - 1, y2);
    if (x1 > x2 || y1 > y2) return {};

    const int32_t start_x_px = cell_pixel_pos(x1);
    const int32_t start_y_px = cell_pixel_pos(y1);

    int32_t y_px = start_y_px;
    int32_t x_px = start_x_px;

    for (int32_t y = y1; y <= y2; ++y) {
        int32_t rh = cell_size(y);
        x_px = start_x_px;
        for (int32_t x = x1; x <= x2; ++x) {
            int32_t rw = cell_size(x);
            if (rw > 0 && rh > 0) {
                fill_pixel_rect(x_px, y_px, rw, rh, color_for_cell(grid.at(x, y)));
            }
            x_px += rw;
        }
        y_px += rh;
    }

    return {start_x_px, start_y_px, x_px - start_x_px, y_px - start_y_px};
}

void MazeRenderer::ensure_gl_texture() {
    if (pixel_width_ <= 0 || pixel_height_ <= 0) return;
    if (gl_tex_ == 0) {
        glGenTextures(1, &gl_tex_);
        glBindTexture(GL_TEXTURE_2D, gl_tex_);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    } else {
        glBindTexture(GL_TEXTURE_2D, gl_tex_);
    }
}

void MazeRenderer::upload_full_gl() {
    if (pixel_width_ <= 0 || pixel_height_ <= 0) return;
    ensure_gl_texture();
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
    glPixelStorei(GL_UNPACK_SKIP_PIXELS, 0);
    glPixelStorei(GL_UNPACK_SKIP_ROWS, 0);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB8, pixel_width_, pixel_height_, 0, GL_RGB, GL_UNSIGNED_BYTE, pixels_.data());
}

void MazeRenderer::upload_regions_gl(const std::vector<PixelRect>& rects) {
    if (rects.empty() || pixel_width_ <= 0 || pixel_height_ <= 0) return;
    if (gl_tex_ == 0) {
        upload_full_gl();
        return;
    }
    glBindTexture(GL_TEXTURE_2D, gl_tex_);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glPixelStorei(GL_UNPACK_ROW_LENGTH, pixel_width_);
    for (const auto& r : rects) {
        if (r.w <= 0 || r.h <= 0) continue;
        glPixelStorei(GL_UNPACK_SKIP_PIXELS, r.x);
        glPixelStorei(GL_UNPACK_SKIP_ROWS, r.y);
        glTexSubImage2D(GL_TEXTURE_2D, 0, r.x, r.y, r.w, r.h, GL_RGB, GL_UNSIGNED_BYTE, pixels_.data());
    }
    glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
    glPixelStorei(GL_UNPACK_SKIP_PIXELS, 0);
    glPixelStorei(GL_UNPACK_SKIP_ROWS, 0);
}

void MazeRenderer::reset(const MazeGrid& grid, const RenderSettings& settings, bool enable_gl) {
    settings_ = settings;
    settings_.wall_width = std::max(0, settings_.wall_width);
    settings_.hall_width = std::max(1, settings_.hall_width);
    settings_.offset = std::max(0, settings_.offset);

    grid_width_ = grid.width();
    grid_height_ = grid.height();

    if (grid.empty()) {
        pixel_width_ = 0;
        pixel_height_ = 0;
        pixels_.clear();
        return;
    }

    pixel_width_ = ((grid_width_ - 1) / 2) * (settings_.hall_width + settings_.wall_width) +
                   settings_.wall_width + settings_.offset * 2;
    pixel_height_ = ((grid_height_ - 1) / 2) * (settings_.hall_width + settings_.wall_width) +
                    settings_.wall_width + settings_.offset * 2;

    pixels_.assign(static_cast<size_t>(pixel_width_) * pixel_height_ * 3, 0);
    draw_full(grid, enable_gl);
}

void MazeRenderer::update_settings(const MazeGrid& grid, const RenderSettings& settings, bool enable_gl) {
    int32_t old_w = pixel_width_;
    int32_t old_h = pixel_height_;
    reset(grid, settings, false);
    if (enable_gl && pixel_width_ > 0 && pixel_height_ > 0) {
        if (old_w != pixel_width_ || old_h != pixel_height_ || gl_tex_ == 0) {
            upload_full_gl();
        } else {
            glBindTexture(GL_TEXTURE_2D, gl_tex_);
            glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
            glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, pixel_width_, pixel_height_, GL_RGB, GL_UNSIGNED_BYTE, pixels_.data());
        }
    }
}

void MazeRenderer::draw_full(const MazeGrid& grid, bool enable_gl) {
    if (grid.empty() || pixel_width_ <= 0 || pixel_height_ <= 0) return;
    std::fill(pixels_.begin(), pixels_.end(), uint8_t{0});
    draw_rect_region(grid, 0, 0, grid_width_ - 1, grid_height_ - 1);
    if (enable_gl) {
        upload_full_gl();
    }
}

void MazeRenderer::draw_regions(const MazeGrid& grid, const std::vector<CellRegion>& regions, bool enable_gl) {
    if (regions.empty() || grid.empty() || pixel_width_ <= 0 || pixel_height_ <= 0) return;
    std::vector<PixelRect> dirty_rects;
    dirty_rects.reserve(regions.size());
    for (const auto& reg : regions) {
        PixelRect pr = draw_rect_region(grid, reg.x1, reg.y1, reg.x2, reg.y2);
        if (pr.w > 0 && pr.h > 0) {
            dirty_rects.push_back(pr);
        }
    }
    if (enable_gl && !dirty_rects.empty()) {
        upload_regions_gl(dirty_rects);
    }
}

std::vector<DirtyPatch> MazeRenderer::draw_regions_collect(const MazeGrid& grid, const std::vector<CellRegion>& regions) {
    std::vector<DirtyPatch> patches;
    if (regions.empty() || grid.empty() || pixel_width_ <= 0 || pixel_height_ <= 0) return patches;
    patches.reserve(regions.size());
    for (const auto& reg : regions) {
        PixelRect pr = draw_rect_region(grid, reg.x1, reg.y1, reg.x2, reg.y2);
        if (pr.w <= 0 || pr.h <= 0) continue;
        DirtyPatch patch;
        patch.rect = pr;
        patch.rgb.resize(static_cast<size_t>(pr.w) * pr.h * 3);
        for (int32_t row = 0; row < pr.h; ++row) {
            const uint8_t* src = pixels_.data() + (static_cast<size_t>(pr.y + row) * pixel_width_ + pr.x) * 3;
            uint8_t* dst = patch.rgb.data() + static_cast<size_t>(row) * pr.w * 3;
            std::memcpy(dst, src, static_cast<size_t>(pr.w) * 3);
        }
        patches.push_back(std::move(patch));
    }
    return patches;
}

std::array<uint8_t, 3> MazeRenderer::pixel_at(int32_t px, int32_t py) const {
    size_t off = (static_cast<size_t>(py) * pixel_width_ + px) * 3;
    return {pixels_[off], pixels_[off + 1], pixels_[off + 2]};
}

bool MazeRenderer::start_recording(const std::string& path, int32_t fps) {
    stop_recording();
    if (pixel_width_ <= 0 || pixel_height_ <= 0) return false;

    std::filesystem::path p(path);
    if (p.has_parent_path()) {
        std::error_code ec;
        std::filesystem::create_directories(p.parent_path(), ec);
    }

    std::ostringstream cmd;
    cmd << "ffmpeg -y -loglevel error"
        << " -f rawvideo -pix_fmt rgb24 -s " << pixel_width_ << "x" << pixel_height_
        << " -r " << std::max(1, fps)
        << " -i -"
        << " -vf \"pad=ceil(iw/2)*2:ceil(ih/2)*2\""
        << " -c:v libvpx-vp9 -deadline good -cpu-used 4 -row-mt 1 -crf 24 -b:v 0 -pix_fmt yuv420p"
        << " \"" << path << "\"";

    ffmpeg_pipe_ = popen(cmd.str().c_str(), "w");
    if (!ffmpeg_pipe_) return false;
    video_path_ = path;
    record_frame();
    return true;
}

void MazeRenderer::record_frame() {
    if (!ffmpeg_pipe_ || pixels_.empty()) return;
    size_t written = std::fwrite(pixels_.data(), 1, pixels_.size(), ffmpeg_pipe_);
    if (written != pixels_.size()) {
        stop_recording();
    }
}

bool MazeRenderer::stop_recording() {
    if (!ffmpeg_pipe_) return true;
    int status = pclose(ffmpeg_pipe_);
    ffmpeg_pipe_ = nullptr;
    return status == 0;
}

bool MazeRenderer::save_png(const std::string& path) const {
    if (pixel_width_ <= 0 || pixel_height_ <= 0 || pixels_.empty()) return false;
    std::filesystem::path p(path);
    if (p.has_parent_path()) {
        std::error_code ec;
        std::filesystem::create_directories(p.parent_path(), ec);
    }

    std::ostringstream cmd;
    cmd << "ffmpeg -y -loglevel error"
        << " -f rawvideo -pix_fmt rgb24 -s " << pixel_width_ << "x" << pixel_height_
        << " -i - -frames:v 1 \"" << path << "\"";

    FILE* pipe = popen(cmd.str().c_str(), "w");
    if (!pipe) return false;
    size_t written = std::fwrite(pixels_.data(), 1, pixels_.size(), pipe);
    int status = pclose(pipe);
    return written == pixels_.size() && status == 0;
}

} // namespace maze
