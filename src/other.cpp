#include <array>
#include <cstddef>
#include <limits>
#include <queue>
#include <set>
#include <utility>
#include <vector>

#include "genk.hpp"

constexpr std::array<Coord, 4> n4_dirs = {{
    {-1, 0},
    {0, 1},
    {1, 0},
    {0, -1},
}};

static bool is_building(const MapData& data, Coord c) {
    if (!data.contains(c)) return false;

    const Type type = data.type_at(c);
    return type == Type::Building || type == Type::BuildingOutline;
}

static std::set<Coord> find_other_region(MapData& data,
                                  Coord start,
                                  std::vector<bool>& visited) {
    std::set<Coord> region;
    std::queue<Coord> pending;
    pending.push(start);
    visited[start.i * data.cols + start.j] = true;

    while (!pending.empty()) {
        const Coord current = pending.front();
        pending.pop();
        region.insert(current);

        for (Coord dc : n4_dirs) {
            const Coord nc = current + dc;
            if (!data.contains(nc)
                || visited[nc.i * data.cols + nc.j]
                || data.is_missing(nc)
                || data.type_at(nc) != Type::Other) {
                continue;
            }

            visited[nc.i * data.cols + nc.j] = true;
            pending.push(nc);
        }
    }

    return region;
}

static bool is_adjacent_to_building(const MapData& data, Coord coord) {
    for (Coord direction : n4_dirs) {
        if (is_building(data, coord + direction)) return true;
    }
    return false;
}

static void remove_building_adjacent_others(MapData& data) {
    constexpr double missing = std::numeric_limits<double>::quiet_NaN();

    for (auto& other : data.others) {
        for (auto it = other.begin(); it != other.end();) {
            if (!is_adjacent_to_building(data, *it)) {
                ++it;
                continue;
            }

            data.at(*it) = missing;
            --data.other_coords;
            it = other.erase(it);
        }
    }
}

/// Otherの連結領域を抽出し、建物に接する点を削減する。
void process_others(MapData& data) {
    data.others.clear();
    data.other_coords = 0;

    std::vector<bool> visited(data.rows * data.cols, false);
    for (int i = 0; i < data.rows; ++i) {
        for (int j = 0; j < data.cols; ++j) {
            const Coord start {i, j};
            const std::size_t index = start.i * data.cols + start.j;
            if (visited[index]
                || data.is_missing(start)
                || data.type_at(start) != Type::Other) {
                continue;
            }

            auto other = find_other_region(data, start, visited);
            data.other_coords += static_cast<int>(other.size());
            data.others.push_back(std::move(other));
        }
    }

    remove_building_adjacent_others(data);
}
