#include <algorithm>
#include <cassert>
#include <map>
#include <ostream>
#include <set>
#include <string_view>
#include <print>
#include <vector>
#include <cstddef>
#include <ranges>
#include <array>
#include <format>
#include <numeric>
#include <queue>

#include <third_party/CDT/CDT.hpp>

#include "genk.hpp"

namespace views = std::views;

inline constexpr std::string_view VRML_HEADER = "#VRML V2.0 utf8";

/// 点群をElevationGridで出力
void write_elevation_grid(std::ostream& os, const MapData& data) {
    constexpr std::string_view FMT1 = R"(
Shape {{
   appearance Appearance {{
       material Material {{
           diffuseColor 0.812 0.664 0.988
       }}
   }}
   geometry ElevationGrid {{
       xDimension {0}
       zDimension {1}
       xSpacing 1
       zSpacing 1
       solid TRUE
       ccw TRUE
       height [
)";

    constexpr std::string_view FMT2 = R"(
       ]
   }}
}}
)";

    std::print(os, FMT1, data.cols, data.rows);

    int count = 0;
    for (int z = 0; z < data.rows; ++z) {
        for (int x = 0; x < data.cols; ++x) {
            if (data.is_missing(z, x)) std::print(os, "100, ");
            else std::print(os, "{}, ", data.at(z, x));
            if (count++ == 50) {
                count = 0;
                std::println(os);
            }
        }
    }

    std::print(os, FMT2);
}

static Point v2d_to_Point(CDT::V2d<double> v, const MapData& data) {
    return Point {
        .x = v.x,
        .y = data.at(v.y - data.z, v.x - data.x),
        .z = v.y
    };
}

struct IndexedFaceSet {
    std::string diffuse_color;
    std::vector<Point> vertices;
    std::vector<int64_t> faces;

    IndexedFaceSet(std::string diffuse_color)
        : diffuse_color(std::move(diffuse_color)) {}

    void write_to(std::ostream& os) {
        constexpr std::string_view FMT1 = R"(
Shape {{
    appearance Appearance {{
        material Material {{
            diffuseColor {0}
        }}
    }}
    geometry IndexedFaceSet {{
        solid FALSE
        coord Coordinate {{
            point [
)";

        constexpr std::string_view FMT2 = R"(
            ]
        }}
        coordIndex [
)";

        constexpr std::string_view FMT3 = R"(
        ]
    }}
}}
)";

        std::print(os, FMT1, diffuse_color);

        for (Point p : vertices) {
            std::println(os, "{} {} {}", p.x, p.y, p.z);
        }

        std::print(os, FMT2, diffuse_color);

        for (auto [i, f] : faces | views::enumerate) {
            std::print(os, "{},", f);
            if (i % 50 == 0) std::print(os, "\n");
        }

        std::print(os, FMT3, diffuse_color);
    }
};

/// 地面を追加
static void add_ground(IndexedFaceSet& ifs,
                                 const std::vector<Coord>& coords,
                                 const MapData& data) {
    CDT::Triangulation<double> cdt;

    auto valid_coords = coords
        | views::filter([&](Coord c){ return !data.is_missing(c); });

    const std::size_t base = ifs.vertices.size();

    cdt.insertVertices(valid_coords.begin(),
                       valid_coords.end(),
                       [&](Coord c){ return data.get_x(c); },
                       [&](Coord c) { return data.get_z(c); });
    cdt.eraseSuperTriangle();

    for (CDT::V2d<double> v : cdt.vertices) {
        ifs.vertices.push_back(v2d_to_Point(v, data));
    }

    std::map<std::pair<std::size_t, std::size_t>,
             std::pair<std::size_t, std::size_t>> boundary;
    for (const auto& tri : cdt.triangles) {
        const std::array<std::size_t, 3> vertices = {
            tri.vertices[2] + base, tri.vertices[1] + base, tri.vertices[0] + base
        };
        ifs.faces.append_range(vertices);
        ifs.faces.push_back(-1);

        for (std::size_t i = 0; i < vertices.size(); ++i) {
            const auto a = vertices[i];
            const auto b = vertices[(i + 1) % vertices.size()];
            const auto key = std::minmax(a, b);
            if (boundary.contains(key)) boundary.erase(key);
            else boundary.emplace(key, std::pair{a, b});
        }
    }

    for (const auto& [_, edge] : boundary) {
        const auto [a, b] = edge;
        const Point pa = ifs.vertices[a];
        const Point pb = ifs.vertices[b];
        const auto bottom = ifs.vertices.size();
        ifs.vertices.push_back({pa.x, -30, pa.z});
        ifs.vertices.push_back({pb.x, -30, pb.z});
        ifs.faces.append_range(std::array<int64_t, 5>{
            static_cast<int64_t>(b), static_cast<int64_t>(a),
            static_cast<int64_t>(bottom), static_cast<int64_t>(bottom + 1), -1
        });
    }
}

/// 制限付きドロネー三角形分割を使って建物の上面をIndexedFaceSetに追加
static void add_building_top(IndexedFaceSet& ifs,
                             const MapData& data,
                             const Building& building) {
    auto valid_coords = building.coords
        | views::filter([&](Coord c){ return !data.is_missing(c); });

    std::map<Coord, std::size_t> outline_indices;
    for (auto [i, c] : valid_coords | views::enumerate) {
        if (data.is_missing(c)) continue;
        outline_indices.try_emplace(c, i);
    }

    CDT::Triangulation<double> cdt;
    cdt.insertVertices(valid_coords.begin(),
                       valid_coords.end(),
                       [&](Coord c){ return data.get_x(c); },
                       [&](Coord c){ return data.get_z(c); });

    CDT::EdgeVec edges;
    for (const auto& path : building.outline_paths) {
        for (std::size_t n = path.size(), i = 0; i + 1 < n; ++i) {
            const Coord c1 = path[i];
            const Coord c2 = path[i + 1];
            edges.emplace_back(
                outline_indices.at(c1),
                outline_indices.at(c2)
            );
        }
    }

    try {
        cdt.insertEdges(edges);
        cdt.eraseOuterTrianglesAndHoles();
    } catch (const CDT::IntersectingConstraintsError& e) {
        log_warning("輪郭が交差: 制約なしのドロネー三角形を実行する");
        cdt.eraseSuperTriangle();
    }

    const std::size_t offset = ifs.vertices.size();

    for (CDT::V2d<double> v : cdt.vertices) {
        ifs.vertices.push_back(v2d_to_Point(v, data));
    }

    for (const auto& tri : cdt.triangles) {
        ifs.faces.push_back(tri.vertices[2] + offset);
        ifs.faces.push_back(tri.vertices[1] + offset);
        ifs.faces.push_back(tri.vertices[0] + offset);
        ifs.faces.push_back(-1);
    }
}

/// 建物の壁をIndexedFaceSetに追加
static void add_building_wall(IndexedFaceSet& ifs,
                              const MapData& data,
                              const Building& building) {
    for (const auto& outline : building.outline_paths) {
        for (std::size_t i = 0; i + 1 < outline.size(); ++i) {
            const int base = ifs.vertices.size();
            const Point a = data.point_at(outline[i]);
            const Point b = data.point_at(outline[i + 1]);
            ifs.vertices.append_range(std::array<Point, 4>{{
                {a.x, -30, a.z}, a, b, {b.x, -30, b.z}
            }});
            ifs.faces.append_range(std::array{base, base + 1, base + 2, base + 3, -1});
        }
    }
}

/// minecraft
static void add_building_columns(IndexedFaceSet& ifs,
                                 const MapData& data,
                                 const Building& building) {
    std::set<Coord> coords = building.coords;
    for (const auto& path : building.outline_paths) {
        for (std::size_t i = 0; i + 1 < path.size(); ++i) {
            const Coord a = path[i];
            const Coord delta = path[i + 1] - a;
            const int steps = std::gcd(std::abs(delta.i), std::abs(delta.j));
            for (int n = 1; n < steps; ++n) {
                coords.insert({a.i + delta.i / steps * n,
                               a.j + delta.j / steps * n});
            }
        }
    }

    constexpr std::array<Coord, 4> directions = {{{0, -1}, {1, 0},
                                                   {0, 1}, {-1, 0}}};
    std::map<Coord, double> heights;
    std::queue<Coord> pending;
    for (Coord c : coords) {
        if (!data.is_missing(c)) {
            heights.emplace(c, data.at(c));
            pending.push(c);
        }
    }

    // 平滑化で失われた高さを、同じ建物内の最も近い有効点から伝播する。
    while (!pending.empty()) {
        const Coord c = pending.front();
        pending.pop();
        for (Coord direction : directions) {
            const Coord next = c + direction;
            if (coords.contains(next) && heights.try_emplace(next, heights.at(c)).second)
                pending.push(next);
        }
    }

    constexpr double bottom = -30;
    for (const auto& [c, height] : heights) {
        const double x = data.get_x(c);
        const double z = data.get_z(c);
        const std::array<Point, 4> top = {{{x - 0.5, height, z - 0.5},
                                           {x - 0.5, height, z + 0.5},
                                           {x + 0.5, height, z + 0.5},
                                           {x + 0.5, height, z - 0.5}}};
        const auto base = static_cast<int64_t>(ifs.vertices.size());
        ifs.vertices.append_range(top);
        ifs.faces.append_range(std::array<int64_t, 5>{base, base + 1, base + 2, base + 3, -1});

        for (std::size_t side = 0; side < directions.size(); ++side) {
            const auto neighbor = heights.find(c + directions[side]);
            const double lower = neighbor == heights.end() ? bottom : std::max(bottom, neighbor->second);
            if (lower >= height) continue;
            const std::size_t next = (side + 1) % top.size();
            const auto wall = static_cast<int64_t>(ifs.vertices.size());
            ifs.vertices.push_back({top[side].x, lower, top[side].z});
            ifs.vertices.push_back({top[next].x, lower, top[next].z});
            ifs.faces.append_range(std::array<int64_t, 5>{
                base + static_cast<int64_t>(next), base + static_cast<int64_t>(side),
                wall, wall + 1, -1
            });
        }
    }
}

struct RGB {
    double r, g, b;
};

RGB hsv_to_rgb(double h, double s, double v) {
    h = std::fmod(h, 360.0);
    if (h < 0.0) h += 360.0;

    const double c = v * s;
    const double x = c * (1.0 - std::abs(std::fmod(h / 60.0, 2.0) - 1.0));
    const double m = v - c;

    RGB rgb;

    if      (h < 60)  rgb = {c, x, 0};
    else if (h < 120) rgb = {x, c, 0};
    else if (h < 180) rgb = {0, c, x};
    else if (h < 240) rgb = {0, x, c};
    else if (h < 300) rgb = {x, 0, c};
    else              rgb = {c, 0, x};

    return {rgb.r + m, rgb.g + m, rgb.b + m};
}

constexpr std::string_view BUILDING_COLOR = "0.96 0.47 0.38";

/// @brief 建物ごとの色を生成する
static std::string building_color(std::size_t index) {
    constexpr double GOLDEN_ANGLE = 137.50776405003785;
    constexpr double saturation = 0.65;
    constexpr double value = 0.90;

    const double hue = std::fmod(index * GOLDEN_ANGLE, 360.0);
    const RGB rgb = hsv_to_rgb(hue, saturation, value);
    return std::format("{:.4f} {:.4f} {:.4f}", rgb.r, rgb.g, rgb.b);
}

/// @brief Buildingと全てのsub-buildingの上面・壁面を追加する
static void add_building_tree(IndexedFaceSet& top_ifs,
                              IndexedFaceSet& wall_ifs,
                              const MapData& data,
                              const Building& building) {
    if (!building.coords.empty()) {
        add_building_top(top_ifs, data, building);
        add_building_wall(wall_ifs, data, building);
    }

    for (const Building& sub_building : building.sub_buildings)
        add_building_tree(top_ifs, wall_ifs, data, sub_building);
}

/// @brief Buildingと全てのsub-buildingをminecraft形式で追加する
static void add_building_columns_tree(IndexedFaceSet& ifs,
                                      const MapData& data,
                                      const Building& building) {
    if (!building.coords.empty())
        add_building_columns(ifs, data, building);

    for (const Building& sub_building : building.sub_buildings)
        add_building_columns_tree(ifs, data, sub_building);
}

/// @brief 色分けしたBuildingとsub-buildingを通常形式で出力する
static void write_colorful_building_tree(std::ostream& os,
                                         const MapData& data,
                                         const Building& building,
                                         std::size_t& color_index) {
    if (!building.coords.empty()) {
        const std::string color = building_color(color_index++);
        IndexedFaceSet top_ifs(color);
        IndexedFaceSet wall_ifs(color);
        add_building_top(top_ifs, data, building);
        add_building_wall(wall_ifs, data, building);
        top_ifs.write_to(os);
        wall_ifs.write_to(os);
    }

    for (const Building& sub_building : building.sub_buildings)
        write_colorful_building_tree(os, data, sub_building, color_index);
}

/// @brief 色分けしたBuildingとsub-buildingをminecraft形式で出力する
static void write_colorful_building_columns_tree(
    std::ostream& os,
    const MapData& data,
    const Building& building,
    std::size_t& color_index) {
    if (!building.coords.empty()) {
        IndexedFaceSet building_ifs(building_color(color_index++));
        add_building_columns(building_ifs, data, building);
        building_ifs.write_to(os);
    }

    for (const Building& sub_building : building.sub_buildings)
        write_colorful_building_columns_tree(
            os, data, sub_building, color_index);
}

/// @brief 単色の通常形式で、全Buildingを出力する
static void write_single_color_buildings(std::ostream& os,
                                         const MapData& data,
                                         bool emphasize_outline) {
    const std::string_view wall_color =
        emphasize_outline ? "1 1 1" : BUILDING_COLOR;
    IndexedFaceSet top_ifs {std::string(BUILDING_COLOR)};
    IndexedFaceSet wall_ifs {std::string(wall_color)};

    for (const Building& building : data.buildings)
        add_building_tree(top_ifs, wall_ifs, data, building);

    top_ifs.write_to(os);
    wall_ifs.write_to(os);
}

/// @brief 単色のminecraft形式で、全Buildingを出力する
static void write_single_color_building_columns(std::ostream& os,
                                                const MapData& data) {
    IndexedFaceSet building_ifs {std::string(BUILDING_COLOR)};
    for (const Building& building : data.buildings)
        add_building_columns_tree(building_ifs, data, building);
    building_ifs.write_to(os);
}

void write_buildings_to(std::ostream& os,
                        const MapData& data,
                        bool colorful_buildings,
                        bool minecraft,
                        bool emphasize_outline) {
    std::print(os, VRML_HEADER);

    if (minecraft) {
        if (colorful_buildings) {
            std::size_t color_index = 0;
            for (const Building& building : data.buildings)
                write_colorful_building_columns_tree(
                    os, data, building, color_index);
        } else {
            write_single_color_building_columns(os, data);
        }
        return;
    }

    if (colorful_buildings) {
        std::size_t color_index = 0;
        for (const Building& building : data.buildings)
            write_colorful_building_tree(os, data, building, color_index);
        return;
    }

    write_single_color_buildings(os, data, emphasize_outline);
}

/// @brief 全てのVRML化を行う
///
/// @param out メインとなるwrlを出力するためのostream
/// @param out_ground 地面部分を出力するためのostream
/// @param out_building 建物部分を出力するためのostream
/// @param out_ground_filename out_groundに対応ファイル名
/// @param out_building_filename out_buildingに対応ファイル名
void export_vrml(const MapData& data,
                std::ostream& out,
                std::ostream& out_ground,
                std::string_view out_ground_filename,
                std::ostream& out_building,
                std::string_view out_building_filename,
                bool colorful_buildings,
                bool minecraft,
                bool emphasize_outline) {

    constexpr std::string_view GROUND_COLOR = "0.35 0.43 0.67";

    constexpr std::string_view MAIN_VRML = R"({}
Inline {{
    url "{}"
}}

Inline {{
    url "{}"
}}
)";

    const std::set<Coord> corners = {{
        {0, 0}, {0, data.cols - 1},
        {data.rows - 1, 0}, {data.rows - 1, data.cols - 1}
    }};


    std::vector<Coord> ground_coords;

    for (Coord c : corners) ground_coords.push_back(c);

    for (int i = 0; i < data.rows; ++i) { 
        for (int j = 0; j < data.cols; ++j) {
            if (corners.contains(Coord {i, j})) {
                continue;
            }
            if (data.is_missing(i, j)) continue;
            switch (data.type_at(i, j)) {
                case Type::Ground: ground_coords.emplace_back(i, j); break;
                default: break;
            }
        }
    }

    std::print(out,
               MAIN_VRML,
               VRML_HEADER,
               out_ground_filename,
               out_building_filename);
    
    std::print(out_ground, VRML_HEADER);
    std::string ground_diffuse_color;
    if (colorful_buildings) {
        ground_diffuse_color = "0.3 0.3 0.3";
    } else {
        ground_diffuse_color = GROUND_COLOR;
    }

    IndexedFaceSet ground_ifs = IndexedFaceSet(std::move(ground_diffuse_color));
    add_ground(ground_ifs, ground_coords, data);

    ground_ifs.write_to(out_ground);

    std::println("地面出力完了");

    write_buildings_to(out_building, data, colorful_buildings, minecraft, emphasize_outline);

    std::println("建物出力完了");

}
