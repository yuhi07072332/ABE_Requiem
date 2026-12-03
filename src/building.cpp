#include <algorithm>
#include <array>
#include <cassert>
#include <cstdint>
#include <format>
#include <limits>
#include <map>
#include <optional>
#include <print>
#include <ranges>
#include <set>
#include <vector>
#include <queue>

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


void Building::append(Coord c) {
    coords.insert(c);
    top_left.i = std::min(top_left.i, c.i);
    top_left.j = std::min(top_left.j, c.j);
    bottom_right.i = std::max(bottom_right.i, c.i);
    bottom_right.j = std::max(bottom_right.j, c.j);
}

bool Building::is_valid() {
    const int rows = bottom_right.i - top_left.i + 1;
    const int cols = bottom_right.j - top_left.j + 1;
    const int area = coords.size();
    return has_inner && rows > 2 && cols > 2 && area >= 5;
}

// bool is_n4(Coord dir) { return dir.i == 0 || dir.j == 0; }

auto indices(auto a, auto b) { return views::iota(decltype(b)(a), b); }

// ╔═════════════════════════════════════════════════════════╗
// ║                        建物分割                         ║
// ╚═════════════════════════════════════════════════════════╝

/// @brief `Building`内部を複数のcomponentに分割
///
/// @details 
/// * 接続条件: |4近傍の高さの差| >= `CONNECT_HEIGHT_MIN`
/// * componentが小さすぎる場合は
static std::vector<std::set<Coord>> split_components(Building& building,
                                                   MapData& data) {
    constexpr double CONNECT_HEIGHT_MIN = 8;

    std::set<Coord> unvisited = building.coords;
    std::vector<std::set<Coord>> components;

    auto bfs_component = [&](Coord start){
        std::set<Coord> component;
        std::queue<Coord> queue;

        unvisited.erase(start);
        queue.push(start);

        while (!queue.empty()) {
            const Coord c = queue.front();
            queue.pop();
            component.insert(c);

            for (Coord dc : n4_dirs) {
                const Coord nc = c + dc;
                if (!unvisited.contains(nc)) continue;
                if (data.is_missing(c) || data.is_missing(nc)) continue;
                if (std::abs(data.at(c) - data.at(nc))
                    >= CONNECT_HEIGHT_MIN)
                    continue;

                unvisited.erase(nc);
                queue.push(nc);
            }
        }

        return component;
    };

    while (!unvisited.empty()) {
        auto component = bfs_component(*unvisited.begin());
        components.push_back(std::move(component));
    }

    return components;
}

/// @brief 輪郭を再検出し、`has_inner`を更新する
void scan_outlines(Building& building, MapData& data) {
    for (Coord c : building.coords) {
        if (data.type_at(c) == Type::BuildingOutline) continue;

        bool is_outline = [&] {
            for (Coord dc : n4_dirs) {
                Coord nc = c + dc;
                if (!building.coords.contains(nc)) continue;
                if (data.type_at(nc) != Type::Building
                    && data.type_at(nc) != Type::BuildingOutline)
                    return true;
            }
            return false;
        }();

        if (is_outline) {
            data.type_at(c) = Type::BuildingOutline;
        } else {
            data.type_at(c) = Type::Building;
            building.has_inner = true;
        }
    }
}

/// @brief `split_components()`によって全ての建物の内部を分割する
/// @returns 増加した建物数
static int split_buildings(MapData& data) {
    std::vector<Building> original = std::move(data.buildings);
    data.buildings.clear();
    auto split_building = [&](Building& building) {
        std::vector<Building> sub_buildings;
        std::vector<Building> invalid_sub_buildings;
        std::map<Coord, std::size_t> sub_building_ids;
        assert (!building.coords.empty());

        for (const auto& component: split_components(building, data)) {
            std::size_t id = sub_building_ids.size();
            Building sub_building;
            for (Coord c : component) {
                sub_building.append(c);
                sub_building_ids[c] = id;
            }
            scan_outlines(sub_building, data);

            if (sub_building.is_valid())
                sub_buildings.push_back(std::move(sub_building));
            else invalid_sub_buildings.push_back(std::move(sub_building));
        }

        for (const auto& sub_building : invalid_sub_buildings) {
            
        }

        return sub_buildings;
    };

    for (auto& building : original) {
        data.buildings.append_range(split_building(building));
    }

    return data.buildings.size() - original.size();
}

// ╔═════════════════════════════════════════════════════════╗
// ║                           MNT                           ║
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

    std::optional<int> b_dir = [&] -> std::optional<int> {
        for (auto [i, dc] : n8_dirs | views::enumerate) {
            if (dc + current == backtrack) {
                return i;
            }
        }
        return std::nullopt;
    }();
    if (!b_dir) return std::nullopt;

    for (int i : indices(0, n8_dirs.size())) {
        int dir = (*b_dir + i + 1) % 8;
        Coord nc = current + n8_dirs.at(dir);

        if (!data.contains(nc) || data.type_at(nc) != Type::BuildingOutline)
            continue;
        if (!building.coords.contains(nc)) continue;
        if (visited.contains(nc)) continue;

        int prev_dir = (dir + 7) % 8;
        return TraceState {
            .current = nc,
            .backtrack = current + n8_dirs.at(prev_dir)
        };
    }

    return std::nullopt;
}

/// @brief Moore neighborhood tracingを使ってbeginから建物の輪郭を
/// 時計回りに探索する
///
/// @details
/// * 輪郭が閉路でなかった場合は輪郭をBuildingに戻し、nulloptを返す
/// * 閉路の末尾の点は最初の点と一致する
/// 参考:
/// https://www.imageprocessingplace.com/downloads_V3/root_downloads/tutorials/contour_tracing_Abeer_George_Ghuneim/moore.html
static std::optional<std::vector<Coord>> mnt(MapData& data,
                                             Coord begin,
                                             const Building& building,
                                             const std::set<Coord>& visited) {
    assert(data.type_at(begin) == Type::BuildingOutline);

    // 輪郭が閉曲線じゃない場合の無限ループを防ぐため、stateが重複しているかどうかも判定する
    std::set<TraceState> visited_state;

    TraceState init_state = {.current = begin,
                             .backtrack = begin - Coord {0, 1}};

    assert(data.type_at(init_state.backtrack) != Type::BuildingOutline);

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

    // 閉曲線ではない
    for (Coord c : outline_path) {
        data.type_at(c) = Type::Building;
    }
    return std::nullopt;
}

/// @brief Buildingの全ての輪郭を時計回りの閉路としてoutline_pathsに格納
static void trace_outlines(Building& building, MapData& data) {
    std::set<Coord> visited;

    for (Coord c : building.coords) {
        if (visited.contains(c)) continue;
        if (data.type_at(c) == Type::BuildingOutline) {
            const Coord back = c - Coord{0, 1};
            if (!data.contains(back) 
                || data.type_at(back) == Type::BuildingOutline) 
                continue;

            auto outline = mnt(data, c, building, visited);
            if (!outline) continue;
            for (Coord c : *outline) visited.insert(c);
            building.outline_paths.emplace_back(std::move(*outline));
        }
    }
}

// ╔═════════════════════════════════════════════════════════╗
// ║                        輪郭削減                         ║
// ╚═════════════════════════════════════════════════════════╝

/// @brief outline_pathに対して直線の簡略化を行う
static void remove_redundant_vertex(
    Building& building, std::vector<Coord>& outline_path) {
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

    for (Coord c : outline_path) {
        if (!vertices.contains(c)) building.coords.erase(c);
        else simplified_path.push_back(c);
    }

    outline_path = std::move(simplified_path);
}

/// @brief RDPアルゴリズムを再帰的に適用して中間座標を削除する
///
/// @details
/// 参考:
/// https://en.wikipedia.org/wiki/Ramer%E2%80%93Douglas%E2%80%93Peucker_algorithm
static void rdp(Building& building,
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
        long double distance_squared;

        if (length_squared == 0) {
            distance_squared = pi * pi + pj * pj;
        } else {
            const long double cross = pi * dj - pj * di;
            distance_squared = cross * cross / length_squared;
        }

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

/// @brief 輪郭のパスに対してRDPアルゴリズムで削減を行う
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
            [&](Coord c){
                building.coords.erase(c);
                data.at(c) = std::numeric_limits<double>::quiet_NaN();
            });

        std::vector<Coord> simplified_path;
        simplified_path.reserve(outline_path.size());
        for (Coord c : outline_path) {
            if (building.coords.contains(c)) simplified_path.push_back(c);
        }
        outline_path = std::move(simplified_path);
    }
}

/// @brief 建物に対して輪郭追跡と輪郭削減を行う
void process_buildings(MapData& data, [[maybe_unused]] std::uint32_t level) {
    std::println("建物分割...");
    int increased_num = split_buildings(data);
    std::println("建物増加: {}", increased_num);

    std::println("輪郭追跡...");
    for (auto& building : data.buildings) trace_outlines(building, data);

    std::println("輪郭平滑化...");
    for (auto& building : data.buildings) {
        const std::size_t before = building.coords.size();
        for (auto& o : building.outline_paths)
            remove_redundant_vertex(building, o);
        // simplify_outlines(data, building, level);
        const std::size_t after = building.coords.size();
        data.building_outline_coords -= before - after;
    }
}

// ──────────────────────────────── test ─────────────────────────────

static void print_test_type_grid(const MapData& data) {
    for (int i = 0; i < data.rows; ++i) {
        for (int j = 0; j < data.cols; ++j) {
            switch (data.type_at(i, j)) {
                case Type::BuildingOutline:
                    std::print("O");
                    break;
                case Type::Building:
                    std::print("B");
                    break;
                default:
                    std::print(".");
                    break;
            }
        }
        std::println();
    }
}

/// mnt()の閉曲線判定をテスト
/// 左上の矩形は閉曲線として残り、下側の線分はBuildingへ戻される
void test_mnt() {
    constexpr int rows = 8;
    constexpr int cols = 12;

    MapData data = {
        .grid = std::vector<double>(rows * cols, 0),
        .types = std::vector<Type>(rows * cols, Type::Ground),
        .buildings = {},
        .x = 0,
        .z = 0,
        .rows = rows,
        .cols = cols,
    };
    Building building;

    const auto add_outline = [&](Coord c) {
        building.append(c);
        data.type_at(c) = Type::BuildingOutline;
    };

    // 閉曲線
    for (int j = 1; j <= 4; ++j) {
        add_outline({1, j});
        add_outline({3, j});
    }
    for (int i = 2; i < 3; ++i) {
        add_outline({i, 1});
        add_outline({i, 4});
    }

    // 開いた輪郭
    for (int j = 1; j <= 4; ++j)
        add_outline({5, j});

    std::println("追跡前:");
    print_test_type_grid(data);

    trace_outlines(building, data);

    assert(building.outline_paths.size() == 1);
    assert(data.type_at(5, 1) == Type::Building);
    assert(data.type_at(5, 4) == Type::Building);

    std::println("追跡後:");
    print_test_type_grid(data);
    std::println("閉曲線数: {}", building.outline_paths.size());
    for (const auto& [i, path] : building.outline_paths | views::enumerate) {
        std::print("閉曲線 {}:", i + 1);
        for (Coord c : path)
            std::print(" ({}, {})", c.i, c.j);
        std::println();
    }
    std::println("開いた輪郭: Buildingへ戻しました");
}
