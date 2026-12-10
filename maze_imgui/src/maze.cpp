#include "maze.hpp"

#include <algorithm>
#include <fstream>
#include <sstream>
#include <stdexcept>

namespace maze {

namespace {

using Window = std::array<std::array<MazeCell*, 3>, 3>;

Window get_window(int32_t x, int32_t y, MazeGrid& grid) {
    Window w{};
    for (int32_t dx = -1; dx <= 1; ++dx) {
        for (int32_t dy = -1; dy <= 1; ++dy) {
            w[dx + 1][dy + 1] = &grid.at(x + dx, y + dy);
        }
    }
    return w;
}

Window rotate_window(Window w, int32_t rotation_count) {
    rotation_count = ((rotation_count % 4) + 4) % 4;
    for (int32_t r = 0; r < rotation_count; ++r) {
        Window next{};
        for (int32_t nx = 0; nx < 3; ++nx) {
            for (int32_t ny = 0; ny < 3; ++ny) {
                next[nx][ny] = w[ny][2 - nx];
            }
        }
        w = next;
    }
    return w;
}

int32_t get_rotation(std::pair<int32_t, int32_t> center, std::pair<int32_t, int32_t> edge) {
    int32_t x_diff = edge.first - center.first;
    int32_t y_diff = edge.second - center.second;
    if (y_diff == 1) return 2;
    if (x_diff == -1) return 1;
    if (x_diff == 1) return 3;
    if (y_diff == -1) return 0;
    throw std::runtime_error("Unable to determine required rotation of edge");
}

bool can_go_forward(const Window& w, WallManager& walls) {
    if (w[1][0]->type == CellType::Wall) return false;
    std::vector<std::pair<int32_t, int32_t>> edges;
    if (w[2][1]->type != CellType::Wall) {
        edges.emplace_back(w[2][0]->wall_id, w[2][2]->wall_id);
    }
    if (w[0][1]->type != CellType::Wall) {
        edges.emplace_back(w[0][0]->wall_id, w[0][2]->wall_id);
    }
    return walls.can_merge_edges(edges);
}

bool can_go_right(const Window& w, WallManager& walls) {
    if (w[2][1]->type == CellType::Wall) return false;
    std::vector<std::pair<int32_t, int32_t>> edges;
    if (w[1][0]->type != CellType::Wall) {
        edges.emplace_back(w[0][0]->wall_id, w[2][0]->wall_id);
    }
    if (w[0][1]->type != CellType::Wall) {
        edges.emplace_back(w[0][0]->wall_id, w[0][2]->wall_id);
    }
    return walls.can_merge_edges(edges);
}

bool can_go_left(const Window& w, WallManager& walls) {
    if (w[0][1]->type == CellType::Wall) return false;
    std::vector<std::pair<int32_t, int32_t>> edges;
    if (w[1][0]->type != CellType::Wall) {
        edges.emplace_back(w[0][0]->wall_id, w[2][0]->wall_id);
    }
    if (w[2][1]->type != CellType::Wall) {
        edges.emplace_back(w[2][0]->wall_id, w[2][2]->wall_id);
    }
    return walls.can_merge_edges(edges);
}

bool can_go_tee_right(const Window& w, WallManager& walls) {
    if (w[1][0]->type == CellType::Wall || w[2][1]->type == CellType::Wall) return false;
    if (w[0][1]->type != CellType::Wall) {
        return walls.can_merge_edges({{w[0][0]->wall_id, w[0][2]->wall_id}});
    }
    return true;
}

bool can_go_tee_left(const Window& w, WallManager& walls) {
    if (w[1][0]->type == CellType::Wall || w[0][1]->type == CellType::Wall) return false;
    if (w[2][1]->type != CellType::Wall) {
        return walls.can_merge_edges({{w[2][0]->wall_id, w[2][2]->wall_id}});
    }
    return true;
}

bool can_go_tee(const Window& w, WallManager& walls) {
    if (w[0][1]->type == CellType::Wall || w[2][1]->type == CellType::Wall) return false;
    if (w[1][0]->type != CellType::Wall) {
        return walls.can_merge_edges({{w[0][0]->wall_id, w[2][0]->wall_id}});
    }
    return true;
}

bool can_go_cross(const Window& w) {
    return w[1][0]->type != CellType::Wall &&
           w[0][1]->type != CellType::Wall &&
           w[2][1]->type != CellType::Wall;
}

bool can_go_dead(const Window& w, WallManager& walls) {
    std::vector<std::pair<int32_t, int32_t>> edges;
    if (w[2][1]->type != CellType::Wall) {
        edges.emplace_back(w[2][0]->wall_id, w[2][2]->wall_id);
    }
    if (w[0][1]->type != CellType::Wall) {
        edges.emplace_back(w[0][0]->wall_id, w[0][2]->wall_id);
    }
    if (w[1][0]->type != CellType::Wall) {
        edges.emplace_back(w[0][0]->wall_id, w[2][0]->wall_id);
    }
    return walls.can_merge_edges(edges);
}

void place_wall_and_merge(MazeCell* wall_cell, MazeCell* neighbor_a, MazeCell* neighbor_b, WallManager& walls) {
    if (wall_cell->type == CellType::Wall) return;
    wall_cell->type = CellType::Wall;
    wall_cell->wall_id = walls.create_wall(false);
    walls.merge(neighbor_a->wall_id, wall_cell->wall_id);
    walls.merge(wall_cell->wall_id, neighbor_b->wall_id);
}

} // namespace

void WallManager::clear() {
    parent_.clear();
    rank_.clear();
    master_.clear();
}

int32_t WallManager::create_wall(bool is_master) {
    int32_t id = static_cast<int32_t>(parent_.size());
    parent_.push_back(id);
    rank_.push_back(0);
    master_.push_back(is_master ? 1 : 0);
    return id;
}

int32_t WallManager::find(int32_t id) {
    int32_t root = id;
    while (parent_[root] != root) {
        root = parent_[root];
    }
    while (parent_[id] != root) {
        int32_t next = parent_[id];
        parent_[id] = root;
        id = next;
    }
    return root;
}

int32_t WallManager::find_const(int32_t id) const {
    while (parent_[id] != id) {
        id = parent_[id];
    }
    return id;
}

bool WallManager::is_master(int32_t id) {
    return master_[find(id)] != 0;
}

bool WallManager::is_master_const(int32_t id) const {
    return master_[find_const(id)] != 0;
}

bool WallManager::same_wall(int32_t a, int32_t b) {
    return find(a) == find(b);
}

void WallManager::merge(int32_t a, int32_t b) {
    int32_t ra = find(a);
    int32_t rb = find(b);
    if (ra == rb) {
        throw std::runtime_error("Wall was merged into self.");
    }
    if (master_[ra] && master_[rb]) {
        throw std::runtime_error("LR Wall was merged into itself.");
    }
    if (rank_[ra] < rank_[rb]) {
        std::swap(ra, rb);
    }
    parent_[rb] = ra;
    master_[ra] = master_[ra] | master_[rb];
    if (rank_[ra] == rank_[rb]) {
        ++rank_[ra];
    }
}

bool WallManager::can_merge_edges(const std::vector<std::pair<int32_t, int32_t>>& edges) {
    if (edges.empty()) return true;

    struct LocalNode {
        int32_t root;
        int32_t parent;
        uint8_t is_master;
    };
    std::vector<LocalNode> nodes;
    nodes.reserve(edges.size() * 2);

    auto find_local = [&](int32_t wall_id) -> int32_t {
        int32_t real_root = find(wall_id);
        for (size_t i = 0; i < nodes.size(); ++i) {
            if (nodes[i].root == real_root) {
                int32_t cur = static_cast<int32_t>(i);
                while (nodes[cur].parent != cur) {
                    cur = nodes[cur].parent;
                }
                return cur;
            }
        }
        int32_t idx = static_cast<int32_t>(nodes.size());
        nodes.push_back({real_root, idx, master_[real_root]});
        return idx;
    };

    for (const auto& [w1, w2] : edges) {
        int32_t l1 = find_local(w1);
        int32_t l2 = find_local(w2);
        if (l1 == l2) return false;
        if (nodes[l1].is_master && nodes[l2].is_master) return false;
        nodes[l2].parent = l1;
        nodes[l1].is_master = nodes[l1].is_master | nodes[l2].is_master;
    }
    return true;
}

MazeGrid::MazeGrid(int32_t width, int32_t height)
    : width_(width), height_(height), cells_(static_cast<size_t>(width) * height) {
    for (int32_t x = 0; x < width_; ++x) {
        for (int32_t y = 0; y < height_; ++y) {
            auto& c = at(x, y);
            c.x = x;
            c.y = y;
        }
    }
}

int32_t normalize_odd_dimension(int32_t val, int32_t min_val) {
    val = std::max(val, min_val);
    if (val % 2 == 0) ++val;
    return val;
}

void MazeGenerator::begin(const MazeConfig& config) {
    config_ = config;
    config_.width = normalize_odd_dimension(config.width, 3);
    config_.height = normalize_odd_dimension(config.height, 5);

    const int32_t w = config_.width;
    const int32_t h = config_.height;

    grid_ = MazeGrid(w, h);
    walls_.clear();
    rng_.seed(config_.seed);
    growing_halls_.clear();
    orphans_.clear();
    next_orphans_.clear();
    orphan_index_ = 0;
    orphan_made_progress_ = false;
    steps_done_ = 0;
    encased_count_ = 0;
    orphans_connected_ = 0;

    int32_t master0 = walls_.create_wall(true);
    int32_t master1 = walls_.create_wall(true);

    grid_.at(1, 1).type = CellType::Start;
    grid_.at(1, 1).path_length = 1;
    grid_.at(1, 1).has_path_length = true;

    grid_.at(w - 2, h - 2).type = CellType::End;
    grid_.at(w - 2, h - 2).path_length = 1;
    grid_.at(w - 2, h - 2).has_path_length = true;

    for (int32_t x = 0; x < w; ++x) {
        grid_.at(x, 0).type = CellType::Wall;
        grid_.at(x, 0).wall_id = master1;
        grid_.at(x, h - 1).type = CellType::Wall;
        grid_.at(x, h - 1).wall_id = master0;
    }

    for (int32_t y = 0; y < h - 2; ++y) {
        grid_.at(0, y + 1).type = CellType::Wall;
        grid_.at(0, y + 1).wall_id = master0;
        grid_.at(w - 1, y + 1).type = CellType::Wall;
        grid_.at(w - 1, y + 1).wall_id = master1;
    }

    for (int32_t py = 0; py < (h - 3) / 2; ++py) {
        int32_t y = py * 2 + 2;
        for (int32_t px = 0; px < (w - 3) / 2; ++px) {
            int32_t x = px * 2 + 2;
            auto& cell = grid_.at(x, y);
            cell.type = CellType::Wall;
            cell.wall_id = walls_.create_wall(false);
        }
    }

    growing_halls_.push_back({1, 1, 3});
    growing_halls_.push_back({w - 2, h - 2, 1});
    phase_ = GenPhase::Carving;
}

std::array<Action, 8> MazeGenerator::create_choice_priorities() {
    std::array<std::pair<Action, double>, 8> remaining{};
    for (size_t i = 0; i < 8; ++i) {
        remaining[i] = {kDefaultProbabilities[i].action, std::max(0.0, config_.weights[i])};
    }

    std::array<Action, 8> result{};
    size_t count = 8;
    std::uniform_real_distribution<double> dist(0.0, 1.0);

    for (size_t out = 0; out < 8; ++out) {
        double spread = 0.0;
        for (size_t i = 0; i < count; ++i) spread += remaining[i].second;

        size_t pointer = 0;
        if (spread > 0.0) {
            double pick = dist(rng_) * spread;
            double sum = remaining[0].second;
            while (sum < pick && pointer + 1 < count) {
                ++pointer;
                sum += remaining[pointer].second;
            }
        }
        result[out] = remaining[pointer].first;
        for (size_t i = pointer; i + 1 < count; ++i) {
            remaining[i] = remaining[i + 1];
        }
        --count;
    }
    return result;
}

bool MazeGenerator::step_carve(std::vector<CellRegion>& out_dirty) {
    if (growing_halls_.empty()) {
        if (!config_.allow_orphans) {
            init_orphan_queue();
            phase_ = orphans_.empty() ? GenPhase::Finished : GenPhase::ConnectingOrphans;
        } else {
            phase_ = GenPhase::Finished;
        }
        return phase_ != GenPhase::Finished;
    }

    HallTip tip = growing_halls_.front();
    growing_halls_.pop_front();
    ++steps_done_;

    Window w = rotate_window(get_window(tip.x, tip.y, grid_), tip.rotation);
    if (w[1][1]->type == CellType::Hall) {
        return true;
    }
    if (w[1][1]->type != CellType::Start && w[1][1]->type != CellType::End) {
        w[1][1]->type = CellType::Hall;
    }

    out_dirty.push_back({tip.x - 1, tip.y - 1, tip.x + 1, tip.y + 1});

    auto prios = create_choice_priorities();
    std::vector<Action> valid;
    valid.reserve(8);

    for (Action a : prios) {
        bool ok = false;
        switch (a) {
            case Action::Forward: ok = can_go_forward(w, walls_); break;
            case Action::Right: ok = can_go_right(w, walls_); break;
            case Action::Left: ok = can_go_left(w, walls_); break;
            case Action::TeeRight: ok = can_go_tee_right(w, walls_); break;
            case Action::TeeLeft: ok = can_go_tee_left(w, walls_); break;
            case Action::Tee: ok = can_go_tee(w, walls_); break;
            case Action::Cross: ok = can_go_cross(w); break;
            case Action::Dead: ok = can_go_dead(w, walls_); break;
        }
        if (ok) valid.push_back(a);
    }

    int32_t cur_len = w[1][1]->path_length;
    if (cur_len < config_.min_path_length) {
        bool has_simple = std::any_of(valid.begin(), valid.end(), [](Action a) {
            return a == Action::Forward || a == Action::Right || a == Action::Left;
        });
        if (has_simple) {
            valid.erase(std::remove_if(valid.begin(), valid.end(), [](Action a) {
                return a != Action::Forward && a != Action::Right && a != Action::Left;
            }), valid.end());
        }
    }

    if (valid.empty()) {
        ++encased_count_;
        return true;
    }

    Action choice = valid.front();
    std::array<Action, 3> conts{};
    size_t cont_count = 0;

    switch (choice) {
        case Action::Forward:
            place_wall_and_merge(w[0][1], w[0][0], w[0][2], walls_);
            place_wall_and_merge(w[2][1], w[2][0], w[2][2], walls_);
            w[1][0]->path_length = cur_len + 1;
            w[1][0]->has_path_length = true;
            w[1][0]->type = CellType::Hall;
            conts[cont_count++] = Action::Forward;
            break;

        case Action::Right:
            place_wall_and_merge(w[0][1], w[0][0], w[0][2], walls_);
            place_wall_and_merge(w[1][0], w[0][0], w[2][0], walls_);
            w[2][1]->path_length = cur_len + 1;
            w[2][1]->has_path_length = true;
            w[2][1]->type = CellType::Hall;
            conts[cont_count++] = Action::Right;
            break;

        case Action::Left:
            place_wall_and_merge(w[2][1], w[2][0], w[2][2], walls_);
            place_wall_and_merge(w[1][0], w[0][0], w[2][0], walls_);
            w[0][1]->path_length = cur_len + 1;
            w[0][1]->has_path_length = true;
            w[0][1]->type = CellType::Hall;
            conts[cont_count++] = Action::Left;
            break;

        case Action::TeeRight:
            place_wall_and_merge(w[0][1], w[0][0], w[0][2], walls_);
            w[1][0]->path_length = 0;
            w[2][1]->path_length = 0;
            w[1][0]->has_path_length = true;
            w[2][1]->has_path_length = true;
            w[1][0]->type = CellType::Hall;
            w[2][1]->type = CellType::Hall;
            conts[cont_count++] = Action::Right;
            conts[cont_count++] = Action::Forward;
            break;

        case Action::TeeLeft:
            place_wall_and_merge(w[2][1], w[2][0], w[2][2], walls_);
            w[1][0]->path_length = 0;
            w[0][1]->path_length = 0;
            w[1][0]->has_path_length = true;
            w[0][1]->has_path_length = true;
            w[1][0]->type = CellType::Hall;
            w[0][1]->type = CellType::Hall;
            conts[cont_count++] = Action::Left;
            conts[cont_count++] = Action::Forward;
            break;

        case Action::Tee:
            place_wall_and_merge(w[1][0], w[0][0], w[2][0], walls_);
            w[0][1]->path_length = 0;
            w[2][1]->path_length = 0;
            w[0][1]->has_path_length = true;
            w[2][1]->has_path_length = true;
            w[0][1]->type = CellType::Hall;
            w[2][1]->type = CellType::Hall;
            conts[cont_count++] = Action::Left;
            conts[cont_count++] = Action::Right;
            break;

        case Action::Cross:
            w[1][0]->path_length = 0;
            w[0][1]->path_length = 0;
            w[2][1]->path_length = 0;
            w[1][0]->has_path_length = true;
            w[0][1]->has_path_length = true;
            w[2][1]->has_path_length = true;
            w[1][0]->type = CellType::Hall;
            w[0][1]->type = CellType::Hall;
            w[2][1]->type = CellType::Hall;
            conts[cont_count++] = Action::Right;
            conts[cont_count++] = Action::Left;
            conts[cont_count++] = Action::Forward;
            break;

        case Action::Dead:
            place_wall_and_merge(w[2][1], w[2][0], w[2][2], walls_);
            place_wall_and_merge(w[0][1], w[0][0], w[0][2], walls_);
            place_wall_and_merge(w[1][0], w[0][0], w[2][0], walls_);
            break;
    }

    for (size_t i = 0; i < cont_count; ++i) {
        MazeCell* edge = nullptr;
        switch (conts[i]) {
            case Action::Forward: edge = w[1][0]; break;
            case Action::Right: edge = w[2][1]; break;
            case Action::Left: edge = w[0][1]; break;
            default: break;
        }
        int32_t next_x = edge->x - (w[1][1]->x - edge->x);
        int32_t next_y = edge->y - (w[1][1]->y - edge->y);
        grid_.at(next_x, next_y).path_length = edge->path_length + 1;
        grid_.at(next_x, next_y).has_path_length = true;
        int32_t rot = get_rotation({w[1][1]->x, w[1][1]->y}, {edge->x, edge->y});
        growing_halls_.push_back({next_x, next_y, rot});
    }

    return true;
}

void MazeGenerator::init_orphan_queue() {
    orphans_.clear();
    next_orphans_.clear();
    orphan_index_ = 0;
    orphan_made_progress_ = false;

    int32_t px_count = (grid_.width() - 3) / 2;
    int32_t py_count = (grid_.height() - 3) / 2;
    for (int32_t px = 0; px < px_count; ++px) {
        int32_t x = px * 2 + 2;
        for (int32_t py = 0; py < py_count; ++py) {
            int32_t y = py * 2 + 2;
            if (!walls_.is_master(grid_.at(x, y).wall_id)) {
                orphans_.emplace_back(x, y);
            }
        }
    }
}

bool MazeGenerator::step_orphans(int32_t max_steps, std::vector<CellRegion>& out_dirty) {
    int32_t processed = 0;
    while (processed < max_steps) {
        if (orphan_index_ >= orphans_.size()) {
            if (!orphan_made_progress_ || next_orphans_.empty()) {
                phase_ = GenPhase::Finished;
                return false;
            }
            orphans_.swap(next_orphans_);
            next_orphans_.clear();
            orphan_index_ = 0;
            orphan_made_progress_ = false;
        }

        auto [x, y] = orphans_[orphan_index_++];
        auto& cell = grid_.at(x, y);
        if (walls_.is_master(cell.wall_id)) {
            continue;
        }

        struct Opt {
            MazeCell* bridge;
            MazeCell* target;
        };
        std::array<Opt, 4> candidates = {{
            {&grid_.at(x + 1, y), &grid_.at(x + 2, y)},
            {&grid_.at(x - 1, y), &grid_.at(x - 2, y)},
            {&grid_.at(x, y + 1), &grid_.at(x, y + 2)},
            {&grid_.at(x, y - 1), &grid_.at(x, y - 2)},
        }};
        std::array<Opt, 4> valid{};
        size_t valid_count = 0;
        for (const auto& c : candidates) {
            if (walls_.is_master(c.target->wall_id)) {
                valid[valid_count++] = c;
            }
        }

        if (valid_count == 0) {
            next_orphans_.emplace_back(x, y);
            continue;
        }

        std::uniform_int_distribution<size_t> pick(0, valid_count - 1);
        Opt chosen = valid[pick(rng_)];
        chosen.bridge->type = CellType::Wall;
        if (chosen.bridge->wall_id < 0) {
            chosen.bridge->wall_id = walls_.create_wall(false);
        }
        walls_.merge(chosen.bridge->wall_id, chosen.target->wall_id);
        walls_.merge(cell.wall_id, chosen.bridge->wall_id);
        out_dirty.push_back({chosen.bridge->x, chosen.bridge->y, chosen.bridge->x, chosen.bridge->y});
        ++orphans_connected_;
        orphan_made_progress_ = true;
        ++processed;
    }
    return true;
}

bool MazeGenerator::step(int32_t max_steps, std::vector<CellRegion>& out_dirty) {
    if (phase_ == GenPhase::Idle || phase_ == GenPhase::Finished) {
        return false;
    }
    if (phase_ == GenPhase::Carving) {
        for (int32_t i = 0; i < max_steps && phase_ == GenPhase::Carving; ++i) {
            step_carve(out_dirty);
        }
    }
    if (phase_ == GenPhase::ConnectingOrphans) {
        step_orphans(std::max(1, max_steps), out_dirty);
    }
    return phase_ != GenPhase::Finished;
}

bool MazeGenerator::step_waves(int32_t max_waves, std::vector<CellRegion>& out_dirty) {
    if (phase_ == GenPhase::Idle || phase_ == GenPhase::Finished) {
        return false;
    }
    if (phase_ == GenPhase::Carving) {
        for (int32_t w = 0; w < max_waves && phase_ == GenPhase::Carving; ++w) {
            size_t wave_count = growing_halls_.size();
            if (wave_count == 0) {
                step_carve(out_dirty);
                break;
            }
            for (size_t i = 0; i < wave_count && phase_ == GenPhase::Carving; ++i) {
                step_carve(out_dirty);
            }
            if (growing_halls_.empty() && phase_ == GenPhase::Carving) {
                step_carve(out_dirty);
            }
        }
    }
    if (phase_ == GenPhase::ConnectingOrphans) {
        step_orphans(std::max<int32_t>(1, max_waves * 64), out_dirty);
    }
    return phase_ != GenPhase::Finished;
}

void MazeGenerator::generate_all(const MazeConfig& config) {
    begin(config);
    std::vector<CellRegion> ignored;
    while (step(4096, ignored)) {
        ignored.clear();
    }
}

char cell_to_char(CellType t) {
    switch (t) {
        case CellType::Wall: return '#';
        case CellType::Hall: return ' ';
        case CellType::Start: return 'S';
        case CellType::End: return 'E';
        case CellType::Trace: return '.';
        case CellType::None: return '`';
    }
    return '?';
}

std::string maze_to_string(const MazeGrid& grid) {
    std::string out;
    out.reserve(static_cast<size_t>(grid.height()) * (grid.width() + 1));
    for (int32_t y = 0; y < grid.height(); ++y) {
        for (int32_t x = 0; x < grid.width(); ++x) {
            out.push_back(cell_to_char(grid.at(x, y).type));
        }
        out.push_back('\n');
    }
    return out;
}

bool save_maze(const MazeGrid& grid, const std::string& path) {
    std::ofstream f(path);
    if (!f) return false;
    f << maze_to_string(grid);
    return f.good();
}

bool load_maze(const std::string& path, MazeGrid& out_grid) {
    std::ifstream f(path);
    if (!f) return false;
    std::vector<std::string> rows;
    std::string line;
    while (std::getline(f, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (!line.empty()) rows.push_back(std::move(line));
    }
    if (rows.empty()) return false;

    int32_t h = static_cast<int32_t>(rows.size());
    int32_t w = static_cast<int32_t>(rows[0].size());
    MazeGrid grid(w, h);
    for (int32_t y = 0; y < h; ++y) {
        if (static_cast<int32_t>(rows[y].size()) != w) return false;
        for (int32_t x = 0; x < w; ++x) {
            auto& cell = grid.at(x, y);
            switch (rows[y][x]) {
                case '#': cell.type = CellType::Wall; break;
                case ' ': cell.type = CellType::Hall; break;
                case 'S': cell.type = CellType::Start; break;
                case 'E': cell.type = CellType::End; break;
                case '.': cell.type = CellType::Trace; break;
                default: return false;
            }
        }
    }
    out_grid = std::move(grid);
    return true;
}

bool trace_solution_iterative(MazeGrid& grid, int32_t& out_trace_length) {
    out_trace_length = 0;
    if (grid.width() < 3 || grid.height() < 3) return false;

    const int32_t w = grid.width();
    const int32_t h = grid.height();
    const size_t total = static_cast<size_t>(w) * h;
    auto idx = [h](int32_t x, int32_t y) -> size_t {
        return static_cast<size_t>(x) * h + y;
    };

    const std::pair<int32_t, int32_t> start_caller{0, 1};
    const std::pair<int32_t, int32_t> start_feeler{1, 1};

    if (grid.at(start_feeler.first, start_feeler.second).type == CellType::End) {
        return true;
    }

    struct Frame {
        int32_t cx, cy;
        int32_t fx, fy;
    };

    std::vector<Frame> stack;
    stack.push_back({start_caller.first, start_caller.second, start_feeler.first, start_feeler.second});

    std::vector<uint8_t> visited(total, 0);
    std::vector<int32_t> parent_x(total, -1);
    std::vector<int32_t> parent_y(total, -1);

    while (!stack.empty()) {
        Frame cur = stack.back();
        stack.pop_back();

        size_t f_idx = idx(cur.fx, cur.fy);
        if (visited[f_idx]) continue;
        visited[f_idx] = 1;
        parent_x[f_idx] = cur.cx;
        parent_y[f_idx] = cur.cy;

        if (grid.at(cur.fx, cur.fy).type == CellType::End) {
            int32_t nx = cur.cx;
            int32_t ny = cur.cy;
            while (!(nx == start_caller.first && ny == start_caller.second)) {
                auto& cell = grid.at(nx, ny);
                if (cell.type != CellType::Start && cell.type != CellType::End) {
                    cell.type = CellType::Trace;
                    ++out_trace_length;
                }
                size_t p_idx = idx(nx, ny);
                nx = parent_x[p_idx];
                ny = parent_y[p_idx];
            }
            return true;
        }

        int32_t rot = get_rotation({cur.cx, cur.cy}, {cur.fx, cur.fy});
        Window win = rotate_window(get_window(cur.fx, cur.fy, grid), rot);

        // Push Right, Forward, Left so Left is popped first (matching recursive trace_solution).
        std::array<MazeCell*, 3> order = {win[2][1], win[1][0], win[0][1]};
        for (MazeCell* next_cell : order) {
            if ((next_cell->type == CellType::Hall || next_cell->type == CellType::End) &&
                !visited[idx(next_cell->x, next_cell->y)]) {
                stack.push_back({cur.fx, cur.fy, next_cell->x, next_cell->y});
            }
        }
    }
    return false;
}

void clear_trace(MazeGrid& grid) {
    for (int32_t x = 0; x < grid.width(); ++x) {
        for (int32_t y = 0; y < grid.height(); ++y) {
            if (grid.at(x, y).type == CellType::Trace) {
                grid.at(x, y).type = CellType::Hall;
            }
        }
    }
}

} // namespace maze
