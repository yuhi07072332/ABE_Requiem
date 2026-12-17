#include <algorithm>
#include <array>
#include <cassert>
#include <cstdint>
#include <format>
#include <limits>
#include <map>
#include <optional>
#include <print>
#include <queue>
#include <ranges>
#include <set>
#include <utility>
#include <vector>

#include "genk.hpp"

namespace views = std::views;

// clang-format off

/// 4近傍
constexpr std::array<Coord, 4> n4_dirs = {{
    {0, -1},
    {-1, 0},
    {0, 1},
    {1, 0}
}};

/// 8近傍
constexpr std::array<Coord, 8> n8_dirs = {{
    {-1,  0},
    {-1,  1},
    { 0,  1},
    { 1,  1},
    { 1,  0},
    { 1, -1},
    { 0, -1},
    {-1, -1},
}};

// clang-format on

constexpr double SUB_BUILDING_HEIGHT_DIFF = 4.0;

auto indices(auto a, auto b) { return views::iota(decltype(b)(a), b); }

void Building::append(Coord c) {
    coords.insert(c);
    top_left.i = std::min(top_left.i, c.i);
    top_left.j = std::min(top_left.j, c.j);
    bottom_right.i = std::max(bottom_right.i, c.i);
    bottom_right.j = std::max(bottom_right.j, c.j);
}

bool Building::is_valid() const {
    const int rows = bottom_right.i - top_left.i + 1;
    const int cols = bottom_right.j - top_left.j + 1;

    return has_inner && rows > 2 && cols > 2 && coords.size() >= 10;
}

// ╔═════════════════════════════════════════════════════════╗
// ║                       輪郭検出                          ║
// ╚═════════════════════════════════════════════════════════╝

struct TraceState {
    Coord current;
    Coord backtrack;
    auto operator<=>(const TraceState&) const = default;
};

static std::optional<TraceState> trace_next(TraceState state,
                                            const MapData& data,
                                            const Building& building,
                                            const std::set<Coord>& visited) {
    auto [current, backtrack] = state;
    int b_dir = -1;
    for (auto [i, dc] : n8_dirs | views::enumerate) {
        if (dc + current == backtrack) {
            b_dir = i;
            break;
        }
    }
    if (b_dir == -1) return std::nullopt;
    for (int i : indices(0, n8_dirs.size())) {
        int dir = (b_dir + i + 1) % 8;
        Coord nc = current + n8_dirs.at(dir);
        if (!data.contains(nc) || data.type_at(nc) != Type::BuildingOutline)
            continue;
        if (!building.coords.contains(nc)) continue;
        if (visited.contains(nc)) continue;
        int prev_dir = (dir + 7) % 8;
        return TraceState {.current = nc,
                           .backtrack = current + n8_dirs.at(prev_dir)};
    }
    return std::nullopt;
}

/// @brief Moore neighborhood tracingを使ってbeginから建物の輪郭を時計回りに探索する
///
/// @returns 閉路であれば有効な値、それ以外はnullを返す
static std::optional<std::vector<Coord>> mnt(const MapData& data,
                                             Coord begin,
                                             const Building& building,
                                             const std::set<Coord>& visited) {
    assert(data.type_at(begin) == Type::BuildingOutline);
    std::set<TraceState> visited_state;
    TraceState init_state = {.current = begin,
                             .backtrack = begin - Coord {0, 1}};
    std::vector<Coord> outline_path = {begin};
    std::optional<TraceState> curr_state = init_state;
    while (true) {
        if (auto [_, inserted] = visited_state.insert(*curr_state); !inserted)
            break;
        curr_state = trace_next(*curr_state, data, building, visited);
        if (!curr_state.has_value()) break;
        if (*curr_state == init_state) {
            outline_path.push_back(outline_path.front());
            return outline_path;
        }
        assert(building.coords.contains(curr_state->current));
        outline_path.push_back(curr_state->current);
    }
    return std::nullopt;
}

/// @brief 建物のBuildingOutlineを時計回りの回路としてBuilding::outline_pathsに格納
static void trace_outline_paths(const MapData& data, Building& building) {
    std::set<Coord> visited;
    for (Coord c : building.coords) {
        if (visited.contains(c)) continue;
        if (data.type_at(c) == Type::BuildingOutline) {
            auto outline = mnt(data, c, building, visited);
            if (!outline) continue;
            for (Coord c : *outline)
                visited.insert(c);
            building.outline_paths.emplace_back(std::move(*outline));
        }
    }
}

// ╔═════════════════════════════════════════════════════════╗
// ║                       建物分割                          ║
// ╚═════════════════════════════════════════════════════════╝

struct SubBuilding {
    Building building;
    std::size_t parent;
};

/// @brief 建物の輪郭をBuildingOutlineに設定し, Building::has_innerを更新
static void mark_outline(MapData& data, Building& building) {
    building.has_inner = false;
    for (Coord c : building.coords) {
        for (Coord dc : n4_dirs) {
            if (!building.coords.contains(c + dc)) {
                data.type_at(c) = Type::BuildingOutline;
                break;
            }
        }
    }
    for (Coord c : building.coords) {
        if (data.type_at(c) != Type::BuildingOutline) continue;
        for (Coord dc : n8_dirs) {
            const Coord nc = c + dc;
            if (building.coords.contains(nc)
                && data.type_at(nc) == Type::Building) {
                building.has_inner = true;
                break;
            }
        }
        if (building.has_inner) break;
    }
}

/// @brief 建物の輪郭検出 & 輪郭追跡を行い、妥当性を判定する
///
/// @returns is_valid()であり、outline_pathsがempty()でないときtrueを返す
static bool init_building(MapData& data, Building& building) {
    building.outline_paths.clear();
    for (Coord c : building.coords)
        data.type_at(c) = Type::Building;
    mark_outline(data, building);
    trace_outline_paths(data, building);
    return building.is_valid() && !building.outline_paths.empty();
}

///@brief Buildingを高さ差で分割
static std::vector<SubBuilding> split_by_height(
    const std::vector<Building>& parents, const MapData& data) {
    std::vector<SubBuilding> result;
    for (const auto [parent_index, parent] : parents | views::enumerate) {
        std::set<Coord> visited;
        for (Coord start : parent.coords) {
            if (!visited.insert(start).second) continue;
            SubBuilding sub {Building {},
                             static_cast<std::size_t>(parent_index)};
            std::queue<Coord> q;
            q.push(start);
            while (!q.empty()) {
                const Coord c = q.front();
                q.pop();
                sub.building.append(c);
                for (Coord dc : n4_dirs) {
                    const Coord nc = c + dc;
                    if (!parent.coords.contains(nc) || visited.contains(nc))
                        continue;
                    if (data.is_missing(c) || data.is_missing(nc)
                        || std::abs(data.at(c) - data.at(nc))
                               >= SUB_BUILDING_HEIGHT_DIFF)
                        continue;
                    visited.insert(nc);
                    q.push(nc);
                }
            }
            result.push_back(std::move(sub));
        }
    }
    return result;
}

/// @brief building.coordsから点を削除し、bounding boxを更新する
static void erase_coords(Building& building, const std::set<Coord>& coords) {
    for (Coord c : coords)
        building.coords.erase(c);
    building.top_left = {std::numeric_limits<int>::max(),
                         std::numeric_limits<int>::max()};
    building.bottom_right = {0, 0};
    building.has_inner = false;
    building.outline_paths.clear();
    for (Coord c : building.coords) {
        building.top_left.i = std::min(building.top_left.i, c.i);
        building.top_left.j = std::min(building.top_left.j, c.j);
        building.bottom_right.i = std::max(building.bottom_right.i, c.i);
        building.bottom_right.j = std::max(building.bottom_right.j, c.j);
    }
}

// ╔═════════════════════════════════════════════════════════╗
// ║                        輪郭削減                         ║
// ╚═════════════════════════════════════════════════════════╝

/// @brief outline_pathに対して直線の簡略化を行う
[[maybe_unused]] static void simplify_outline_old(
    std::vector<Coord>& outline_path) {
    if (outline_path.size() < 2) return;
    std::set<Coord> vertices {outline_path.front()};
    Coord prev_dir = outline_path.at(1) - outline_path.at(0);
    for (std::size_t i = 0; i < outline_path.size(); ++i) {
        const Coord dir =
            outline_path.at((i + 1) % outline_path.size()) - outline_path.at(i);
        if (dir != prev_dir) vertices.insert(outline_path.at(i));
        prev_dir = dir;
    }
    std::vector<Coord> simplified_path;
    for (Coord c : outline_path)
        if (vertices.contains(c)) simplified_path.push_back(c);
    outline_path = std::move(simplified_path);
}

/// @brief RDPアルゴリズムを再帰的に適用して中間座標を削除する
[[maybe_unused]] static void rdp(Building& building,
                                 const std::vector<Coord>& outline_path,
                                 std::size_t first,
                                 std::size_t last,
                                 long double epsilon_squared,
                                 const auto& erase) {
    const Coord begin = outline_path[first];
    const Coord end = outline_path[last];
    const long double di = static_cast<long double>(end.i) - begin.i;
    const long double dj = static_cast<long double>(end.j) - begin.j;
    const long double length_squared = di * di + dj * dj;
    long double max_distance_squared = -1;
    std::size_t farthest = first;
    for (std::size_t i = first + 1; i < last; ++i) {
        const long double pi =
            static_cast<long double>(outline_path[i].i) - begin.i;
        const long double pj =
            static_cast<long double>(outline_path[i].j) - begin.j;
        const long double distance_squared =
            length_squared == 0
                ? pi * pi + pj * pj
                : (pi * dj - pj * di) * (pi * dj - pj * di) / length_squared;
        if (distance_squared > max_distance_squared) {
            max_distance_squared = distance_squared;
            farthest = i;
        }
    }
    if (max_distance_squared > epsilon_squared) {
        rdp(building, outline_path, first, farthest, epsilon_squared, erase);
        rdp(building, outline_path, farthest, last, epsilon_squared, erase);
    } else {
        for (std::size_t i = first + 1; i < last; ++i) {
            erase(outline_path[i]);
            building.coords.erase(outline_path[i]);
        }
    }
}

[[maybe_unused]] static void simplify_outlines(MapData& data,
                                               Building& building,
                                               std::uint32_t epsilon) {
    for (auto& outline_path : building.outline_paths) {
        if (outline_path.size() < 3) continue;
        const long double epsilon_squared =
            static_cast<long double>(epsilon) * epsilon;
        rdp(building,
            outline_path,
            0,
            outline_path.size() - 1,
            epsilon_squared,
            [&](Coord c) {
                building.coords.erase(c);
                data.at(c) = std::numeric_limits<double>::quiet_NaN();
            });
        std::vector<Coord> simplified_path;
        simplified_path.reserve(outline_path.size());
        for (Coord c : outline_path)
            if (building.coords.contains(c)) simplified_path.push_back(c);
        outline_path = std::move(simplified_path);
    }
}

// ╔═════════════════════════════════════════════════════════╗
// ║                       ノイズ削減                        ║
// ╚═════════════════════════════════════════════════════════╝

static double max_height(const Building& building,
                         const MapData& data) {
    double max_height = std::numeric_limits<double>::min();
    for (Coord c : building.coords) {
        if (!data.is_missing(c)) {
            max_height = std::max(max_height, data.at(c));
        }
    }
    assert(max_height != std::numeric_limits<double>::min());
    return max_height;
}

/// 輪郭からの4近傍距離による建物領域の平均厚さを返す
static double mean_thickness(const Building& building, const MapData& data) {
    std::map<Coord, int> distances;
    std::queue<Coord> pending;
    for (Coord c : building.coords) {
        if (data.type_at(c) == Type::BuildingOutline) {
            distances.emplace(c, 0);
            pending.push(c);
        }
    }

    double thickness_sum = 0.0;
    while (!pending.empty()) {
        const Coord c = pending.front();
        pending.pop();
        const int distance = distances.at(c);
        thickness_sum += 2 * distance + 1;
        for (Coord dc : n4_dirs) {
            const Coord nc = c + dc;
            if (building.coords.contains(nc)
                && distances.try_emplace(nc, distance + 1).second) {
                pending.push(nc);
            }
        }
    }

    return distances.empty() ? 0.0 : thickness_sum / distances.size();
}

static bool is_parent_noise(const Building& building,
                            std::optional<double> sub_maximum_height,
                            const MapData& data) {
    constexpr std::array<Coord, 2> forward_dirs = {{{0, 1}, {1, 0}}};
    constexpr double MIN_ROUGHNESS = 10.0;
    constexpr double MAX_HEIGHT_ABOVE_SUB = 10.0;
    constexpr double MAX_MEAN_NOISE_THICKNESS = 6.0;

    const double building_max_height = max_height(building, data);
    if (!sub_maximum_height) return false;
    if (building_max_height - *sub_maximum_height > MAX_HEIGHT_ABOVE_SUB) {
        return false;
    }
    if (mean_thickness(building, data) > MAX_MEAN_NOISE_THICKNESS) {
        return false;
    }

    std::size_t edge_count = 0;
    double squared_diff_sum = 0.0;
    for (Coord c : building.coords) {
        if (data.is_missing(c)) continue;
        for (Coord dc : forward_dirs) {
            const Coord nc = c + dc;
            if (!building.coords.contains(nc) || data.is_missing(nc)) {
                continue;
            }
            const double diff = data.at(c) - data.at(nc);
            squared_diff_sum += diff * diff;
            ++edge_count;
        }
    }

    const double roughness = edge_count ? squared_diff_sum / edge_count : 0;
    return roughness >= MIN_ROUGHNESS;
}

// ╔═════════════════════════════════════════════════════════╗
// ║                       メイン処理                        ║
// ╚═════════════════════════════════════════════════════════╝

static void update_building_counts(MapData& data) {
    data.building_coords = 0;
    data.building_outline_coords = 0;
    data.other_coords = 0;
    for (int i = 0; i < data.rows; ++i)
        for (int j = 0; j < data.cols; ++j) {
            switch (data.type_at(i, j)) {
                case Type::Building:
                    ++data.building_coords;
                    break;
                case Type::BuildingOutline:
                    ++data.building_outline_coords;
                    break;
                case Type::Other:
                    ++data.other_coords;
                    break;
                default:
                    break;
            }
        }
}

/// @brief 建物に対して建物分割と輪郭追跡を行う
void process_buildings(MapData& data,
                       [[maybe_unused]] std::uint32_t level,
                       bool remove_parent_noise) {
    std::vector<Building> parents = std::move(data.buildings);
    std::vector<Building> buildings;
    std::vector<std::size_t> valid_sub_counts(parents.size());
    std::vector<std::optional<double>> valid_sub_maximum_heights(
        parents.size());
    // サブ建物分割
    for (SubBuilding& sub : split_by_height(parents, data)) {
        if (!init_building(data, sub.building)) continue;
        ++valid_sub_counts[sub.parent];
        const double sub_max = max_height(sub.building, data);
        auto& parent_max = valid_sub_maximum_heights[sub.parent];
        if (!parent_max || sub_max > *parent_max) {
            parent_max = sub_max;
        }
        erase_coords(parents[sub.parent], sub.building.coords);
        buildings.push_back(std::move(sub.building));
    }

    // 親建物処理
    int noise_count = 0;
    for (auto [parent_index, parent] : parents | views::enumerate) {
        if (parent.coords.empty()) continue;
        if (!init_building(data, parent)) {
            for (Coord c : parent.coords)
                data.type_at(c) = Type::Other;
            continue;
        }
        if (remove_parent_noise
            && valid_sub_counts[static_cast<std::size_t>(parent_index)] > 0
            && is_parent_noise(
                parent,
                valid_sub_maximum_heights[static_cast<std::size_t>(
                    parent_index)],
                data)) {
            for (Coord c : parent.coords)
                data.type_at(c) = Type::Other;
            noise_count++;
        } else {
            buildings.push_back(std::move(parent));
        }
    }

    const int sub_count = buildings.size() - data.buildings.size();
    std::println("  {}個のサブ建物を検出", sub_count);

    if (remove_parent_noise) {
        std::println("  {}個の親建物中{}個(~{}%)のノイズ建物を削除",
                     parents.size(),
                     noise_count,
                     noise_count * 100 / parents.size());
    }

    data.buildings = std::move(buildings);
    update_building_counts(data);
}

void median_filter_buildings(MapData& data, int n) {
    if (n <= 0) return;
    std::println("中央値フィルタ({0} * {0})...", n);

    const int before_center = n / 2;
    const int after_center = n - before_center;

    for (const Building& building : data.buildings) {
        std::vector<std::pair<Coord, double>> filtered_heights;
        filtered_heights.reserve(building.coords.size());

        for (Coord center : building.coords) {
            std::vector<double> heights;
            heights.reserve(static_cast<std::size_t>(n) * n);

            for (int i = center.i - before_center; i < center.i + after_center;
                 ++i) {
                for (int j = center.j - before_center;
                     j < center.j + after_center;
                     ++j) {
                    const Coord nc {i, j};
                    if (!data.contains(nc) || !building.coords.contains(nc)
                        || data.is_missing(nc)) {
                        continue;
                    }
                    heights.push_back(data.at(nc));
                }
            }

            if (heights.empty()) continue;

            const auto middle = heights.begin() + heights.size() / 2;
            std::nth_element(heights.begin(), middle, heights.end());
            filtered_heights.emplace_back(center, *middle);
        }

        for (const auto& [coord, height] : filtered_heights) {
            data.discrepancy_sum += std::abs(data.at(coord) - height);
            data.at(coord) = height;
        }
    }
}

// ──────────────────────────────── test ─────────────────────────────
#if 0

static constexpr int TEST_DATA_SIZE = 32;

/// テスト用仮データ
static consteval auto test_type_grid() {
    constexpr std::array<std::uint32_t, TEST_DATA_SIZE> type_grid = {
        // clang-format off
    0b00000000000000000000000000000000,
    0b00000000000000000000000000000000,
    0b00111111100000000000000010000000,
    0b00111111100000000000000010000000,
    0b00111111100000000000000111000000,
    0b00111111100000000000000111000000,
    0b00111111100000000000001111100000,
    0b00111111100000000000001111100000,
    0b00111111100000000000011111110000,
    0b00000000000000000000011111110000,
    0b00000000000000000000111111111000,
    0b00000000000000000000000000000000,
    0b00000000000000000000000000000000,
    0b00111100000000000000001111000000,
    0b00111100000000000000111111110000,
    0b00111100000000000001111111000000,
    0b00111100000000000001111111000000,
    0b00111100000000000000111111111100,
    0b00111111111110000001111111111100,
    0b00111111111110000000011111111000,
    0b00111111111110000000000111110000,
    0b00111111111110000000000000000000,
    0b00000000000000000001111111111100,
    0b00000000000000000111111111111100,
    0b00000000000000001111000000011110,
    0b00000000000000001110001110001110,
    0b00001000000000001110011111001110,
    0b00000000000000001110001111001110,
    0b00000000000000001111000000011110,
    0b01111111111110000111111111111100,
    0b00000000000000000001111111110000,
    0b00000000000000000000000000000000,
        // clang-format on
    };

    std::array<Type, TEST_DATA_SIZE * TEST_DATA_SIZE> converted_arr;
    Matrix<Type> converted {
        converted_arr.data(), TEST_DATA_SIZE, TEST_DATA_SIZE};

    for (int i = 0; i < TEST_DATA_SIZE; ++i) {
        for (int j = 0; j < TEST_DATA_SIZE; ++j) {
            int type_bit = type_grid[i] >> (TEST_DATA_SIZE - 1 - j);
            type_bit &= 0b1;
            converted[i, j] = type_bit ? Type::Building : Type::Ground;
        }
    }

    return converted_arr;
}


template <typename F>
static void print_type_grid(Matrix<const Type> type_grid,
                            Coord top_left,
                            Coord bottom_right,
                            const F& filter) {
    using deco::fg;

    for (int i = top_left.i; i <= bottom_right.i; ++i) {
        for (int j = top_left.j; j <= bottom_right.j; ++j) {
            if (!filter(Coord {i, j})) {
                std::print("{}", '.' | deco::dim);
                continue;
            }
            switch (type_grid[i, j]) {
                case Type::Building:
                    std::print("{}", 'B' | fg(deco::bright_blue));
                    break;
                case Type::BuildingOutline:
                    std::print("O");
                    break;
                default:
                    std::print("{}", '.' | deco::dim);
            }
        }
        std::print("\n");
    }
}

static void print_type_grid(Matrix<const Type> type_grid) {
    const Coord bottom_right = {
        static_cast<int>(type_grid.extent(0) - 1),
        static_cast<int>(type_grid.extent(1) - 1),
    };
    print_type_grid(type_grid,
                    {0, 0},
                    bottom_right,
                    []([[maybe_unused]] Coord c) { return true; });
}

static void print_building(Matrix<const Type> type_grid,
                           const Building& building,
                           const auto& filter) {
    print_type_grid(
        type_grid,
        building.top_left,
        building.bottom_right,
        [&](Coord c) { return building.coords.contains(c) && filter(c); });
}

static void print_building(Matrix<const Type> type_grid,
                           const Building& building) {
    print_building(type_grid, building, []([[maybe_unused]]Coord c) { 
        return true;
    });
}

/// 輪郭検出アルゴリズムをテスト
void test_building_algor() {
    constexpr int rows = TEST_DATA_SIZE;
    constexpr int cols = TEST_DATA_SIZE;

    constexpr auto type_grid_arr = test_type_grid();

    MapData data = MapData {
        .grid = std::vector<double>(rows * cols, 0),
        .types = std::vector<Type>(type_grid_arr.begin(), type_grid_arr.end()),
        .buildings = std::vector<Building>{},
        .x = 0,
        .z = 0,
        .rows = rows,
        .cols = cols,
    };
    Matrix<Type> type_grid {data.types.data(), TEST_DATA_SIZE, TEST_DATA_SIZE};

    std::println("{}", "入力: " | deco::bold);
    print_type_grid(type_grid);

    std::println("{}", "\n輪郭検出: " | deco::bold);
    find_building_outline(data);
    print_type_grid(type_grid);

    auto buildings = ccl_buildings(data);
    std::println("{}", "\n建物検出:" | deco::bold);
    std::println("建物数: {}",
                 buildings.size() | deco::fg(deco::bright_yellow));

    int count = 1;
    for (auto& building : buildings) {
        std::println("\n建物{}: ({}, {}) ~ ({}, {}):\n",
                     count++,
                     building.top_left.i,
                     building.top_left.j,
                     building.bottom_right.i,
                     building.bottom_right.j);

        print_building(type_grid, building);
        scan_outlines(data, building);
        std::println("輪郭数: {}", building.outline_paths.size());
        for (const auto [i, outline_path] :
             building.outline_paths | views::enumerate) {
            std::println("\n輪郭{}: \n", i + 1);
            print_building(type_grid, building, [&](Coord c){
                return std::ranges::contains(outline_path, c);
            });
            std::println("\n削減: \n");
            simplify_outline(building, outline_path);
            print_building(type_grid, building, [&](Coord c){
                return std::ranges::contains(outline_path, c);
            });
        }
    }
}
#endif
