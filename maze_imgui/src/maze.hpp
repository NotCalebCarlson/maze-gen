#pragma once

#include <array>
#include <cstdint>
#include <deque>
#include <random>
#include <string>
#include <utility>
#include <vector>

namespace maze {

enum class CellType : uint8_t {
    None = 0,
    Wall,
    Hall,
    Start,
    End,
    Trace,
};

enum class Action : uint8_t {
    Forward = 0,
    Left,
    Right,
    TeeRight,
    TeeLeft,
    Tee,
    Cross,
    Dead,
};

struct ActionWeight {
    Action action;
    const char* name;
    double weight;
};

inline constexpr std::array<ActionWeight, 8> kDefaultProbabilities = {{
    {Action::Forward, "Forward", 10.0},
    {Action::Left, "Left", 1.0},
    {Action::Right, "Right", 1.0},
    {Action::TeeRight, "Tee Right", 0.1},
    {Action::TeeLeft, "Tee Left", 0.1},
    {Action::Tee, "Tee", 0.1},
    {Action::Cross, "Cross", 0.1},
    {Action::Dead, "Dead", 0.1},
}};

struct MazeCell {
    int32_t x = 0;
    int32_t y = 0;
    int32_t path_length = 0;
    bool has_path_length = false;
    CellType type = CellType::None;
    int32_t wall_id = -1;
};

struct CellRegion {
    int32_t x1 = 0;
    int32_t y1 = 0;
    int32_t x2 = 0;
    int32_t y2 = 0;
};

class WallManager {
public:
    void clear();
    int32_t create_wall(bool is_master = false);
    int32_t find(int32_t id);
    int32_t find_const(int32_t id) const;
    bool is_master(int32_t id);
    bool is_master_const(int32_t id) const;
    bool same_wall(int32_t a, int32_t b);
    void merge(int32_t a, int32_t b);

    bool can_merge_edges(const std::vector<std::pair<int32_t, int32_t>>& edges);

private:
    std::vector<int32_t> parent_;
    std::vector<uint8_t> rank_;
    std::vector<uint8_t> master_;
};

class MazeGrid {
public:
    MazeGrid() = default;
    MazeGrid(int32_t width, int32_t height);

    int32_t width() const { return width_; }
    int32_t height() const { return height_; }
    bool empty() const { return width_ <= 0 || height_ <= 0; }

    MazeCell& at(int32_t x, int32_t y) { return cells_[static_cast<size_t>(x) * height_ + y]; }
    const MazeCell& at(int32_t x, int32_t y) const { return cells_[static_cast<size_t>(x) * height_ + y]; }

private:
    int32_t width_ = 0;
    int32_t height_ = 0;
    std::vector<MazeCell> cells_;
};

struct MazeConfig {
    int32_t width = 101;
    int32_t height = 61;
    int32_t min_path_length = 50;
    bool allow_orphans = false;
    uint32_t seed = 42;
    std::array<double, 8> weights = {10.0, 1.0, 1.0, 0.1, 0.1, 0.1, 0.1, 0.1};
};

struct HallTip {
    int32_t x = 0;
    int32_t y = 0;
    int32_t rotation = 0;
};

enum class GenPhase : uint8_t {
    Idle = 0,
    Carving,
    ConnectingOrphans,
    Finished,
};

class MazeGenerator {
public:
    void begin(const MazeConfig& config);
    // Runs up to max_steps carving steps (or orphan pass). Returns dirty cell regions.
    bool step(int32_t max_steps, std::vector<CellRegion>& out_dirty);
    // Advances max_waves full BFS generations so every active branch grows before any branch grows again.
    bool step_waves(int32_t max_waves, std::vector<CellRegion>& out_dirty);
    void generate_all(const MazeConfig& config);

    GenPhase phase() const { return phase_; }
    bool is_finished() const { return phase_ == GenPhase::Finished || phase_ == GenPhase::Idle; }
    size_t queue_size() const { return growing_halls_.size(); }
    int32_t steps_done() const { return steps_done_; }
    int32_t encased_count() const { return encased_count_; }
    int32_t orphans_connected() const { return orphans_connected_; }

    MazeGrid& grid() { return grid_; }
    const MazeGrid& grid() const { return grid_; }

private:
    std::array<Action, 8> create_choice_priorities();
    void init_orphan_queue();
    bool step_carve(std::vector<CellRegion>& out_dirty);
    bool step_orphans(int32_t max_steps, std::vector<CellRegion>& out_dirty);

    MazeConfig config_;
    MazeGrid grid_;
    WallManager walls_;
    std::mt19937 rng_;
    std::deque<HallTip> growing_halls_;
    std::vector<std::pair<int32_t, int32_t>> orphans_;
    std::vector<std::pair<int32_t, int32_t>> next_orphans_;
    size_t orphan_index_ = 0;
    bool orphan_made_progress_ = false;
    GenPhase phase_ = GenPhase::Idle;
    int32_t steps_done_ = 0;
    int32_t encased_count_ = 0;
    int32_t orphans_connected_ = 0;
};

int32_t normalize_odd_dimension(int32_t val, int32_t min_val);
char cell_to_char(CellType t);
std::string maze_to_string(const MazeGrid& grid);
bool save_maze(const MazeGrid& grid, const std::string& path);
bool load_maze(const std::string& path, MazeGrid& out_grid);

// Iterative DFS matching trace_solution (Left -> Forward -> Right) without recursion limits.
bool trace_solution_iterative(MazeGrid& grid, int32_t& out_trace_length);
void clear_trace(MazeGrid& grid);

} // namespace maze
