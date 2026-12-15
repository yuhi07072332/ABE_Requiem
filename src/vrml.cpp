#include <algorithm>
#include <array>
#include <cassert>
#include <cmath>
#include <cstddef>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <format>
#include <fstream>
#include <limits>
#include <map>
#include <numbers>
#include <numeric>
#include <optional>
#include <ostream>
#include <print>
#include <queue>
#include <ranges>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include <third_party/CDT/CDT.hpp>

#include "genk.hpp"

namespace views = std::views;

constexpr std::string_view VRML_HEADER = "#VRML V2.0 utf8";
constexpr std::string_view GROUND_COLOR = "0.35 0.35 0.42";
constexpr std::string_view COLORFUL_GROUND_COLOR = "0.3 0.3 0.3";
constexpr std::string_view BUILDING_COLOR = "0.24 0.47 0.90";
constexpr std::string_view OUTLINE_COLOR = "1 1 1";
constexpr std::string_view OTHER_COLOR = "1 1 0";

static void write_elevation_grid(
    std::ostream& os,
    const MapData& data,
    std::string_view diffuse_color = "0.812 0.664 0.988") {
    constexpr std::string_view FMT1 = R"(
Shape {{
   appearance Appearance {{
       material Material {{
           diffuseColor {2}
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

    std::print(os, FMT1, data.cols, data.rows, diffuse_color);

    int count = 0;
    for (int z = 0; z < data.rows; ++z) {
        for (int x = 0; x < data.cols; ++x) {
            std::print(os, "{}, ", data.at(z, x));
            if (count++ == 50) {
                count = 0;
                std::println(os);
            }
        }
    }

    std::print(os, FMT2);
}

/// @breif 点群をElevationGridで出力
void export_points(const MapData& data, std::ostream& out) {
    std::println(out, VRML_HEADER);
    write_elevation_grid(out, data);
}

static Point v2d_to_Point(CDT::V2d<double> v, const MapData& data) {
    return Point {.x = v.x, .y = data.at(v.y - data.z, v.x - data.x), .z = v.y};
}

struct IndexedFaceSet {
    std::string diffuse_color;
    std::vector<Point> vertices;
    std::vector<int64_t> faces;
    bool solid;

    IndexedFaceSet(std::string diffuse_color, bool solid = true)
        : diffuse_color(std::move(diffuse_color)),
          solid(solid) {}

    void write_to(std::ostream& os) {
        constexpr std::string_view FMT1 = R"(
Shape {{
    appearance Appearance {{
        material Material {{
            diffuseColor {0}
        }}
    }}
    geometry IndexedFaceSet {{
        solid {1}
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

        std::print(os, FMT1, diffuse_color, solid ? "TRUE" : "FALSE");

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

// ╔═════════════════════════════════════════════════════════╗
// ║                          地面                           ║
// ╚═════════════════════════════════════════════════════════╝

/// 地面を追加
static void add_ground(IndexedFaceSet& ifs,
                       const std::vector<Coord>& coords,
                       const MapData& data) {
    CDT::Triangulation<double> cdt;

    auto valid_coords =
        coords | views::filter([&](Coord c) { return !data.is_missing(c); });

    const std::size_t base = ifs.vertices.size();

    cdt.insertVertices(
        valid_coords.begin(),
        valid_coords.end(),
        [&](Coord c) { return data.get_x(c); },
        [&](Coord c) { return data.get_z(c); });
    cdt.eraseSuperTriangle();

    for (CDT::V2d<double> v : cdt.vertices) {
        ifs.vertices.push_back(v2d_to_Point(v, data));
    }

    std::map<std::pair<std::size_t, std::size_t>,
             std::pair<std::size_t, std::size_t>>
        boundary;
    for (const auto& tri : cdt.triangles) {
        const std::array<std::size_t, 3> vertices = {tri.vertices[2] + base,
                                                     tri.vertices[1] + base,
                                                     tri.vertices[0] + base};
        ifs.faces.append_range(vertices);
        ifs.faces.push_back(-1);

        for (std::size_t i = 0; i < vertices.size(); ++i) {
            const auto a = vertices[i];
            const auto b = vertices[(i + 1) % vertices.size()];
            const auto key = std::minmax(a, b);
            if (boundary.contains(key)) boundary.erase(key);
            else boundary.emplace(key, std::pair {a, b});
        }
    }

    for (const auto& [_, edge] : boundary) {
        const auto [a, b] = edge;
        const Point pa = ifs.vertices[a];
        const Point pb = ifs.vertices[b];
        const auto bottom = ifs.vertices.size();
        ifs.vertices.push_back({pa.x, -30, pa.z});
        ifs.vertices.push_back({pb.x, -30, pb.z});
        ifs.faces.append_range(
            std::array<int64_t, 5> {static_cast<int64_t>(b),
                                    static_cast<int64_t>(a),
                                    static_cast<int64_t>(bottom),
                                    static_cast<int64_t>(bottom + 1),
                                    -1});
    }
}

static std::vector<Coord> collect_ground_coords(const MapData& data) {
    const std::set<Coord> corners = {{
        {0, 0},
        {0, data.cols - 1},
        {data.rows - 1, 0},
        {data.rows - 1, data.cols - 1},
    }};

    std::vector<Coord> coords;
    coords.reserve(data.rows * data.cols);
    coords.insert(coords.end(), corners.begin(), corners.end());

    for (int i = 0; i < data.rows; ++i) {
        for (int j = 0; j < data.cols; ++j) {
            const Coord coord {i, j};
            if (corners.contains(coord) || data.is_missing(coord)) continue;
            if (data.type_at(coord) == Type::Ground) coords.push_back(coord);
        }
    }

    return coords;
}

static void write_ground_vrml(std::ostream& out,
                              const MapData& data,
                              bool colorful_buildings) {
    std::print(out, VRML_HEADER);

    const std::string_view color =
        colorful_buildings ? COLORFUL_GROUND_COLOR : GROUND_COLOR;
    IndexedFaceSet ground_ifs {std::string(color)};
    add_ground(ground_ifs, collect_ground_coords(data), data);
    ground_ifs.write_to(out);
}

// ╔═════════════════════════════════════════════════════════╗
// ║                          建物                           ║
// ╚═════════════════════════════════════════════════════════╝

/// 制限付きドロネー三角形分割を使って建物の上面をIndexedFaceSetに追加
static void add_building_top(IndexedFaceSet& ifs,
                             const MapData& data,
                             const Building& building) {
    auto valid_coords = building.coords | views::filter([&](Coord c) {
                            return !data.is_missing(c);
                        });

    std::map<Coord, std::size_t> outline_indices;
    for (auto [i, c] : valid_coords | views::enumerate) {
        if (data.is_missing(c)) continue;
        outline_indices.try_emplace(c, i);
    }

    CDT::Triangulation<double> cdt;
    cdt.insertVertices(
        valid_coords.begin(),
        valid_coords.end(),
        [&](Coord c) { return data.get_x(c); },
        [&](Coord c) { return data.get_z(c); });

    CDT::EdgeVec edges;
    for (const auto& path : building.outline_paths) {
        for (std::size_t n = path.size(), i = 0; i + 1 < n; ++i) {
            const Coord c1 = path[i];
            const Coord c2 = path[i + 1];
            edges.emplace_back(outline_indices.at(c1), outline_indices.at(c2));
        }
    }

    cdt.insertEdges(edges);
    cdt.eraseOuterTrianglesAndHoles();

    const std::size_t offset = ifs.vertices.size();

    for (CDT::V2d<double> v : cdt.vertices) {
        ifs.vertices.push_back(v2d_to_Point(v, data));
    }

    for (const auto& tri : cdt.triangles) {
        std::array<int64_t, 3> face = {
            static_cast<int64_t>(tri.vertices[0] + offset),
            static_cast<int64_t>(tri.vertices[1] + offset),
            static_cast<int64_t>(tri.vertices[2] + offset),
        };
        const Point& a = ifs.vertices[face[0]];
        const Point& b = ifs.vertices[face[1]];
        const Point& c = ifs.vertices[face[2]];
        const double normal_y =
            (b.z - a.z) * (c.x - a.x) - (b.x - a.x) * (c.z - a.z);
        if (normal_y < 0) std::swap(face[1], face[2]);

        ifs.faces.append_range(face);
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
            ifs.vertices.append_range(std::array<Point, 4> {
                {{a.x, -30, a.z}, a, b, {b.x, -30, b.z}}});
            ifs.faces.append_range(
                std::array {base, base + 1, base + 2, base + 3, -1});
        }
    }
}

/// 1m四方の柱を並べ、外部に露出する面だけを追加する
static void add_columns(IndexedFaceSet& ifs,
                        const MapData& data,
                        const std::set<Coord>& coords) {
    constexpr std::array<Coord, 4> directions = {
        {{0, -1}, {1, 0}, {0, 1}, {-1, 0}}};
    std::map<Coord, double> heights;
    std::queue<Coord> pending;
    for (Coord c : coords) {
        if (!data.is_missing(c)) {
            heights.emplace(c, data.at(c));
            pending.push(c);
        }
    }

    // 平滑化で失われた高さを、同じ領域内の最も近い有効点から伝播する。
    while (!pending.empty()) {
        const Coord c = pending.front();
        pending.pop();
        for (Coord direction : directions) {
            const Coord next = c + direction;
            if (coords.contains(next)
                && heights.try_emplace(next, heights.at(c)).second)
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
        ifs.faces.append_range(
            std::array<int64_t, 5> {base, base + 1, base + 2, base + 3, -1});

        for (std::size_t side = 0; side < directions.size(); ++side) {
            const auto neighbor = heights.find(c + directions[side]);
            const double lower = neighbor == heights.end()
                                     ? bottom
                                     : std::max(bottom, neighbor->second);
            if (lower >= height) continue;
            const std::size_t next = (side + 1) % top.size();
            const auto wall = static_cast<int64_t>(ifs.vertices.size());
            ifs.vertices.push_back({top[side].x, lower, top[side].z});
            ifs.vertices.push_back({top[next].x, lower, top[next].z});
            ifs.faces.append_range(
                std::array<int64_t, 5> {base + static_cast<int64_t>(next),
                                        base + static_cast<int64_t>(side),
                                        wall,
                                        wall + 1,
                                        -1});
        }
    }
}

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
                coords.insert(
                    {a.i + delta.i / steps * n, a.j + delta.j / steps * n});
            }
        }
    }

    add_columns(ifs, data, coords);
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

    if (h < 60) rgb = {c, x, 0};
    else if (h < 120) rgb = {x, c, 0};
    else if (h < 180) rgb = {0, c, x};
    else if (h < 240) rgb = {0, x, c};
    else if (h < 300) rgb = {x, 0, c};
    else rgb = {c, 0, x};

    return {rgb.r + m, rgb.g + m, rgb.b + m};
}

static std::string building_color(std::size_t index) {
    constexpr double GOLDEN_ANGLE = 137.50776405003785;
    constexpr double saturation = 0.65;
    constexpr double value = 0.90;

    const double hue = std::fmod(index * GOLDEN_ANGLE, 360.0);
    const RGB rgb = hsv_to_rgb(hue, saturation, value);
    return std::format("{:.4f} {:.4f} {:.4f}", rgb.r, rgb.g, rgb.b);
}

static void write_colorful_building_surfaces(std::ostream& out,
                                             const MapData& data) {
    for (const auto& [i, building] : data.buildings | views::enumerate) {
        const std::string color = building_color(i);
        IndexedFaceSet top_ifs {color, false};
        IndexedFaceSet wall_ifs {color, false};
        add_building_top(top_ifs, data, building);
        add_building_wall(wall_ifs, data, building);
        top_ifs.write_to(out);
        wall_ifs.write_to(out);
    }
}

static void write_building_surfaces(std::ostream& out,
                                    const MapData& data,
                                    bool emphasize_outline) {
    const std::string_view wall_color =
        emphasize_outline ? OUTLINE_COLOR : BUILDING_COLOR;
    IndexedFaceSet top_ifs {std::string(BUILDING_COLOR), false};
    IndexedFaceSet wall_ifs {std::string(wall_color), false};
    for (const auto& building : data.buildings) {
        add_building_top(top_ifs, data, building);
        add_building_wall(wall_ifs, data, building);
    }
    top_ifs.write_to(out);
    wall_ifs.write_to(out);
}

static void write_building_columns(std::ostream& out,
                                   const MapData& data,
                                   bool colorful_buildings) {
    if (colorful_buildings) {
        for (const auto& [i, building] : data.buildings | views::enumerate) {
            IndexedFaceSet building_ifs {building_color(i)};
            add_building_columns(building_ifs, data, building);
            building_ifs.write_to(out);
        }
        return;
    }

    IndexedFaceSet building_ifs {std::string(BUILDING_COLOR)};
    for (const auto& building : data.buildings) {
        add_building_columns(building_ifs, data, building);
    }
    building_ifs.write_to(out);
}

static void write_building_vrml(std::ostream& out,
                                const MapData& data,
                                const VrmlConfig& config) {
    std::print(out, VRML_HEADER);

    if (config.minecraft) {
        write_building_columns(out, data, config.colorful_buildings);
    } else if (config.colorful_buildings) {
        write_colorful_building_surfaces(out, data);
    } else {
        write_building_surfaces(out, data, config.emphasize_outline);
    }
}

// ╔═════════════════════════════════════════════════════════╗
// ║                          Other                          ║
// ╚═════════════════════════════════════════════════════════╝

/// 領域内で揃う1m格子を、それぞれ2枚の三角形として追加する。
static void add_other_grid(IndexedFaceSet& ifs,
                           const MapData& data,
                           const std::set<Coord>& other) {
    std::map<Coord, int64_t> indices;
    for (Coord c : other) {
        if (data.is_missing(c)) continue;

        const auto index = static_cast<int64_t>(ifs.vertices.size());
        indices.emplace(c, index);
        ifs.vertices.push_back(data.point_at(c));
    }

    for (const auto& [top_left, top_left_index] : indices) {
        const Coord top_right = top_left + Coord {0, 1};
        const Coord bottom_left = top_left + Coord {1, 0};
        const Coord bottom_right = top_left + Coord {1, 1};
        if (!indices.contains(top_right) || !indices.contains(bottom_left)
            || !indices.contains(bottom_right)) {
            continue;
        }

        const int64_t top_right_index = indices.at(top_right);
        const int64_t bottom_left_index = indices.at(bottom_left);
        const int64_t bottom_right_index = indices.at(bottom_right);
        ifs.faces.append_range(std::array<int64_t, 4> {
            top_left_index, bottom_left_index, top_right_index, -1});
        ifs.faces.append_range(std::array<int64_t, 4> {
            top_right_index, bottom_left_index, bottom_right_index, -1});
    }
}

static void write_other_vrml(std::ostream& out, const MapData& data) {
    constexpr std::size_t GRID_MESH_MIN_SIZE = 5;

    IndexedFaceSet other_ifs {std::string(OTHER_COLOR)};
    for (const auto& other : data.others) {
        if (other.size() >= GRID_MESH_MIN_SIZE) {
            add_other_grid(other_ifs, data, other);
        } else {
            add_columns(other_ifs, data, other);
        }
    }

    if (!other_ifs.vertices.empty()) other_ifs.write_to(out);
}

// ╔═════════════════════════════════════════════════════════╗
// ║                       建物名出力                        ║
// ╚═════════════════════════════════════════════════════════╝

constexpr std::string_view BUILDING_LABEL_PROTO = R"(
PROTO {0} [
    field SFVec3f translation 0 0 0
    field MFString string []
    field SFNode appearance NULL
    field SFNode fontStyle NULL
] {{
    Transform {{
        translation IS translation
        children [
            Billboard {{
                axisOfRotation 0 0 0
                children [
                    Shape {{
                        appearance IS appearance
                        geometry Text {{
                            string IS string
                            maxExtent 10
                            fontStyle IS fontStyle
                        }}
                    }}
                ]
            }}
        ]
    }}
}}
)";

static void write_text_escaped(std::ostream& out,
                               std::string_view text,
                               std::string_view label_type,
                               Point position) {
    constexpr std::string_view FMT =
        R"({0} {{ translation {1} {2} {3} string ["{4}"] appearance USE {0}Appearance fontStyle USE {0}FontStyle}})";

    std::string escaped;
    escaped.reserve(text.size());
    for (const char c : text) {
        switch (c) {
            case '\\':
                escaped += "\\\\";
                break;
            case '"':
                escaped += "\\\"";
                break;
            case '\n':
            case '\r':
                escaped += ' ';
                break;
            default:
                escaped += c;
        }
    }

    std::println(
        out, FMT, label_type, position.x, position.y, position.z, escaped);
}

static std::vector<std::string> parse_csv_line(const std::string& line) {
    std::vector<std::string> fields;
    std::string field;
    bool quoted = false;

    for (std::size_t i = 0; i < line.size(); ++i) {
        const char c = line[i];
        if (c == '"') {
            if (quoted && i + 1 < line.size() && line[i + 1] == '"') {
                field += c;
                ++i;
            } else {
                quoted = !quoted;
            }
        } else if (c == ',' && !quoted) {
            fields.push_back(std::move(field));
            field.clear();
        } else {
            field += c;
        }
    }
    fields.push_back(std::move(field));
    return fields;
}

/// 欠損点では、指定点に最も近い有効な格子点の高さを返す
static std::optional<double> nearest_height(const MapData& data, Coord target) {
    if (!data.is_missing(target)) return data.at(target);

    for (int distance = 1; distance < std::max(data.rows, data.cols);
         ++distance) {
        std::optional<double> height;
        int nearest_distance_squared = std::numeric_limits<int>::max();
        for (int di = -distance; di <= distance; ++di) {
            for (int dj = -distance; dj <= distance; ++dj) {
                if (std::max(std::abs(di), std::abs(dj)) != distance) continue;
                const Coord candidate {target.i + di, target.j + dj};
                if (!data.contains(candidate) || data.is_missing(candidate)) {
                    continue;
                }

                const int distance_squared = di * di + dj * dj;
                if (distance_squared < nearest_distance_squared) {
                    nearest_distance_squared = distance_squared;
                    height = data.at(candidate);
                }
            }
        }
        if (height) return height;
    }
    return std::nullopt;
}

static void write_building_names(const MapData& data, std::ostream& out) {
    constexpr std::string_view CSV_PATH = "./data/buildings-converted.csv";
    constexpr std::string_view CREATE_CSV_COMMAND =
        "python ./tools/building-names.py";
    constexpr double HEIGHT_OFFSET = 20.0;
    constexpr int LABEL_GRID_SIZE = 5;
    constexpr double LABEL_STACK_HEIGHT = 3.0;

    constexpr std::string_view FIRST_LABEL_FMT = R"(
{0} {{
    translation {1} {2} {3}
    string ["{4}"]
    appearance DEF {0}Appearance Appearance {{
        shadowCaster FALSE
        material Material {{
            diffuseColor 0 0 0
            emissiveColor {5}
        }}
    }}

    fontStyle DEF {0}FontStyle FontStyle {{
        style "BOLD"
        family "SANS"
        size 2.5
        justify [ "MIDDLE" "MIDDLE" ]
    }}
}}
)";


    std::println(
        out, BUILDING_LABEL_PROTO, "BuildingLabel");
    std::println(out, BUILDING_LABEL_PROTO, "AmenityLabel");

    Point p = data.point_at(0, 0);
    std::println(
        out,
        FIRST_LABEL_FMT,
        "BuildingLabel",
        std::to_string(p.x),
        std::to_string(p.y),
        std::to_string(p.z),
        "",
        "0.969 0.969 0.647"
    );

    std::println(
        out,
        FIRST_LABEL_FMT,
        "AmenityLabel",
        std::to_string(p.x),
        std::to_string(p.y),
        std::to_string(p.z),
        "",
        "0.824 0.91 1"
    );

    if (!std::filesystem::is_regular_file(CSV_PATH)) {
        std::println("建物名データを作成中...");
        if (std::system(CREATE_CSV_COMMAND.data()) != 0) {
            log_warning("建物名データの作成に失敗しました");
            return;
        }
    }

    std::ifstream csv {CSV_PATH.data()};
    if (!csv) {
        log_warning("建物名データを読み込めませんでした");
        return;
    }

    // 5m 格子ごとに、すでに出力したラベル数を保持する。
    std::map<Coord, int> label_counts;
    std::string line;
    std::getline(csv, line); // name,x,z
    while (std::getline(csv, line)) {
        const auto fields = parse_csv_line(line);

        std::string_view label_type = fields[2] == "building"  ? "BuildingLabel"
                                      : fields[2] == "amenity" ? "AmenityLabel"
                                                               : "";

        try {
            const int x = std::lround(std::stod(fields[3]));
            const int source_z = std::lround(std::stod(fields[4]));

            // read_map() が入力データの z 軸を反転するため、CSV の z 座標を
            // MapData の行番号へ変換する
            const Coord coord {data.rows - 1 - (source_z - data.z), x - data.x};
            if (!data.contains(coord)) continue;

            const auto height = nearest_height(data, coord);
            if (!height) continue;

            const Coord label_grid {
                static_cast<int>(
                    std::lround(static_cast<double>(coord.i) / LABEL_GRID_SIZE))
                    * LABEL_GRID_SIZE,
                static_cast<int>(
                    std::lround(static_cast<double>(coord.j) / LABEL_GRID_SIZE))
                    * LABEL_GRID_SIZE};
            const int stack_index = label_counts[label_grid]++;
            const Point position {static_cast<double>(x),
                                  *height + HEIGHT_OFFSET
                                      + stack_index * LABEL_STACK_HEIGHT,
                                  static_cast<double>(data.get_z(coord))};
            write_text_escaped(out, fields[0], label_type, position);
        } catch (const std::exception&) {
            log_warning(std::format(
                "建物名データに不正な座標が含まれています: {}", line));
        }
    }
}

// ╔═════════════════════════════════════════════════════════╗
// ║                   太陽・昼夜サイクル                    ║
// ╚═════════════════════════════════════════════════════════╝

namespace {

struct Rgb {
    double r, g, b;
};

constexpr Rgb lerp_rgb(Rgb a, Rgb b, double t) {
    return {
        a.r + (b.r - a.r) * t,
        a.g + (b.g - a.g) * t,
        a.b + (b.b - a.b) * t,
    };
}

constexpr double lerp_scalar(double a, double b, double t) {
    return a + (b - a) * t;
}

/// 太陽の高度 h = sin(theta) (-1.0 ~ 1.0) に応じた昼夜パラメータを返す
struct DayNightState {
    double intensity;
    double ambient_intensity;
    Rgb light_color;
    Rgb sun_color;
    Rgb sky_color;
};

DayNightState evaluate_day_night(double h) {
    constexpr Rgb SUNRISE_LIGHT {1.0, 0.55, 0.30};
    constexpr Rgb DAY_LIGHT {1.0, 0.98, 0.90};
    constexpr Rgb NIGHT_LIGHT {0.55, 0.65, 0.90};

    constexpr Rgb SUNRISE_SUN {1.0, 0.45, 0.15};
    constexpr Rgb DAY_SUN {1.0, 0.95, 0.65};

    constexpr Rgb HORIZON_SKY {0.90, 0.48, 0.30};
    constexpr Rgb DAY_SKY {0.35, 0.68, 1.0};
    constexpr Rgb TWILIGHT_SKY {0.20, 0.22, 0.45};
    constexpr Rgb NIGHT_SKY {0.07, 0.11, 0.24};

    if (h >= 0.0) {
        const double day_t = std::clamp(h / 0.28, 0.0, 1.0);
        return {
            .intensity = lerp_scalar(0.35, 1.0, day_t),
            .ambient_intensity = lerp_scalar(0.22, 0.35, day_t),
            .light_color = lerp_rgb(SUNRISE_LIGHT, DAY_LIGHT, day_t),
            .sun_color = lerp_rgb(SUNRISE_SUN, DAY_SUN, day_t),
            .sky_color = lerp_rgb(HORIZON_SKY, DAY_SKY, day_t),
        };
    }

    // 薄暮〜夜間 (h < 0): 月明かり相当の明るさを確保する
    const double sun_fade = std::clamp(-h / 0.15, 0.0, 1.0);
    const double night_t = std::clamp(-h / 0.25, 0.0, 1.0);
    Rgb sky = NIGHT_SKY;
    if (-h < 0.12) {
        sky = lerp_rgb(HORIZON_SKY, TWILIGHT_SKY, -h / 0.12);
    } else if (-h < 0.25) {
        sky = lerp_rgb(TWILIGHT_SKY, NIGHT_SKY, (-h - 0.12) / 0.13);
    }

    return {
        .intensity = lerp_scalar(0.35, 0.28, sun_fade),
        .ambient_intensity = lerp_scalar(0.22, 0.28, night_t),
        .light_color = lerp_rgb(SUNRISE_LIGHT, NIGHT_LIGHT, night_t),
        .sun_color = SUNRISE_SUN,
        .sky_color = sky,
    };
}

} // namespace

static void write_sky_dome(std::ostream& out,
                           double center_x,
                           double center_z,
                           double radius) {
    constexpr int RINGS = 16;
    constexpr int SEGMENTS = 24;

    std::println(out, R"(
Transform {{
    translation {0:.2f} 0 {1:.2f}
    children [
        Shape {{
            appearance Appearance {{
                shadowCaster FALSE
                material DEF SkyMaterial Material {{
                    diffuseColor 0 0 0
                    emissiveColor 0.35 0.68 1.0
                }}
            }}
            geometry IndexedFaceSet {{
                solid FALSE
                coord Coordinate {{
                    point [)",
                 center_x,
                 center_z);

    for (int r = 0; r <= RINGS; ++r) {
        const double phi = std::numbers::pi * static_cast<double>(r) / RINGS;
        const double y = radius * std::cos(phi);
        const double ring_r = radius * std::sin(phi);
        for (int s = 0; s < SEGMENTS; ++s) {
            const double theta =
                2.0 * std::numbers::pi * static_cast<double>(s) / SEGMENTS;
            const double x = ring_r * std::cos(theta);
            const double z = ring_r * std::sin(theta);
            std::println(out, "                        {:.2f} {:.2f} {:.2f}", x, y, z);
        }
    }

    std::println(out, R"(                    ]
                }}
                coordIndex [)");

    for (int r = 0; r < RINGS; ++r) {
        for (int s = 0; s < SEGMENTS; ++s) {
            const int next_s = (s + 1) % SEGMENTS;
            const int a = r * SEGMENTS + s;
            const int b = (r + 1) * SEGMENTS + s;
            const int c = (r + 1) * SEGMENTS + next_s;
            const int d = r * SEGMENTS + next_s;
            std::println(out, "                    {}, {}, {}, {}, -1,", a, b, c, d);
        }
    }

    std::println(out, R"(                ]
            }}
        }}
    ]
}})");
}

static void write_sun_and_day_night(std::ostream& out,
                                    const MapData& data,
                                    const VrmlConfig& config) {
    const double center_x = data.x + data.cols * 0.5;
    const double center_z = data.z + data.rows * 0.5;
    const double map_span = static_cast<double>(std::max(data.cols, data.rows));
    const double orbit_radius = std::max(900.0, map_span * 1.15);
    const double sky_radius = orbit_radius * 1.25;
    const double sun_radius = orbit_radius * 0.04;
    const double cycle_interval = std::max(1.0, config.day_duration);

    write_sky_dome(out, center_x, center_z, sky_radius);

    std::println(out, R"(
DEF SunTransform Transform {{
    translation {0:.2f} 0.00 {1:.2f}
    children [
        Shape {{
            appearance Appearance {{
                shadowCaster FALSE
                material DEF SunMaterial Material {{
                    diffuseColor 0 0 0
                    emissiveColor 1.0 0.92 0.5
                }}
            }}
            geometry Sphere {{
                radius {2:.2f}
            }}
        }}
    ]
}})",
                 center_x + orbit_radius,
                 center_z,
                 sun_radius);

    if (config.shadows) {
        std::println(out, R"(
DEF SunLight DirectionalLight {{
    direction -1.0 -0.1 0.0
    color 1.0 0.98 0.9
    intensity 1.0
    ambientIntensity 0.3
    on TRUE
    shadows TRUE

    defaultShadowMap GeneratedShadowMap {{
        size 2048
        update "ALWAYS"
    }}
}})");
    } else {
        std::println(out, R"(
DEF SunLight DirectionalLight {{
    direction -1.0 -0.1 0.0
    color 1.0 0.98 0.9
    intensity 1.0
    ambientIntensity 0.3
    on TRUE
    shadows FALSE
}})");
    }

    std::println(out, R"(
DEF DayClock TimeSensor {{
    cycleInterval {0:.2f}
    loop TRUE
}})",
                 cycle_interval);

    constexpr int STEPS = 32;
    constexpr double START_HOUR = 8.0;
    constexpr double OFFSET = 2.0 * std::numbers::pi * (START_HOUR - 6.0) / 24.0;

    std::string keys;
    std::string sun_positions;
    std::string light_directions;
    std::string intensities;
    std::string ambient_intensities;
    std::string light_colors;
    std::string sun_colors;
    std::string sky_colors;

    for (int k = 0; k <= STEPS; ++k) {
        const double frac = static_cast<double>(k) / STEPS;
        const double theta = 2.0 * std::numbers::pi * frac + OFFSET;
        const double cos_t = std::cos(theta);
        const double sin_t = std::sin(theta);

        const double sun_x = center_x + orbit_radius * cos_t;
        const double sun_y = orbit_radius * sin_t;
        const double sun_z = center_z - orbit_radius * 0.25 * sin_t;

        // 太陽光は太陽からマップ中心へ向かう。夜間も月明かりとして上空から照らす
        double dir_x = -cos_t;
        double dir_y = (sin_t >= 0.0)
                           ? std::min(-0.05, -sin_t)
                           : (-0.05 + 0.35 * sin_t);
        double dir_z = 0.25 * sin_t;
        const double len = std::sqrt(dir_x * dir_x + dir_y * dir_y + dir_z * dir_z);
        dir_x /= len;
        dir_y /= len;
        dir_z /= len;

        const DayNightState state = evaluate_day_night(sin_t);

        keys += std::format("{:.4f}, ", frac);
        sun_positions += std::format("{:.2f} {:.2f} {:.2f}, ", sun_x, sun_y, sun_z);
        light_directions += std::format("{:.4f} {:.4f} {:.4f}, ", dir_x, dir_y, dir_z);
        intensities += std::format("{:.3f}, ", state.intensity);
        ambient_intensities += std::format("{:.3f}, ", state.ambient_intensity);
        light_colors += std::format("{:.3f} {:.3f} {:.3f}, ",
                                    state.light_color.r,
                                    state.light_color.g,
                                    state.light_color.b);
        sun_colors += std::format("{:.3f} {:.3f} {:.3f}, ",
                                  state.sun_color.r,
                                  state.sun_color.g,
                                  state.sun_color.b);
        sky_colors += std::format("{:.3f} {:.3f} {:.3f}, ",
                                  state.sky_color.r,
                                  state.sky_color.g,
                                  state.sky_color.b);
    }

    std::println(out, R"(
DEF SunPosInterp PositionInterpolator {{
    key [ {0} ]
    keyValue [ {1} ]
}}

DEF SunDirInterp PositionInterpolator {{
    key [ {0} ]
    keyValue [ {2} ]
}}

DEF SunIntensityInterp ScalarInterpolator {{
    key [ {0} ]
    keyValue [ {3} ]
}}

DEF SunAmbientInterp ScalarInterpolator {{
    key [ {0} ]
    keyValue [ {4} ]
}}

DEF SunLightColorInterp ColorInterpolator {{
    key [ {0} ]
    keyValue [ {5} ]
}}

DEF SunMaterialColorInterp ColorInterpolator {{
    key [ {0} ]
    keyValue [ {6} ]
}}

DEF SkyColorInterp ColorInterpolator {{
    key [ {0} ]
    keyValue [ {7} ]
}}

ROUTE DayClock.fraction_changed TO SunPosInterp.set_fraction
ROUTE SunPosInterp.value_changed TO SunTransform.set_translation

ROUTE DayClock.fraction_changed TO SunDirInterp.set_fraction
ROUTE SunDirInterp.value_changed TO SunLight.set_direction

ROUTE DayClock.fraction_changed TO SunIntensityInterp.set_fraction
ROUTE SunIntensityInterp.value_changed TO SunLight.set_intensity

ROUTE DayClock.fraction_changed TO SunAmbientInterp.set_fraction
ROUTE SunAmbientInterp.value_changed TO SunLight.set_ambientIntensity

ROUTE DayClock.fraction_changed TO SunLightColorInterp.set_fraction
ROUTE SunLightColorInterp.value_changed TO SunLight.set_color

ROUTE DayClock.fraction_changed TO SunMaterialColorInterp.set_fraction
ROUTE SunMaterialColorInterp.value_changed TO SunMaterial.set_emissiveColor

ROUTE DayClock.fraction_changed TO SkyColorInterp.set_fraction
ROUTE SkyColorInterp.value_changed TO SkyMaterial.set_emissiveColor)",
                 keys,
                 sun_positions,
                 light_directions,
                 intensities,
                 ambient_intensities,
                 light_colors,
                 sun_colors,
                 sky_colors);
}

// ╔═════════════════════════════════════════════════════════╗
// ║                       メイン出力                        ║
// ╚═════════════════════════════════════════════════════════╝

static void write_main_vrml(std::ostream& out,
                            const MapData& data,
                            std::string_view ground_filename,
                            std::string_view building_filename,
                            std::string_view cast_filename,
                            const VrmlConfig& config) {
    constexpr std::string_view MAIN_VRML = R"({0}
Viewpoint {{
    position {5} {6} {7}
    orientation 1 0 0 -0.51
}}

NavigationInfo {{
    type ["FLY", "EXAMINE", "WALK", "ANY"]
    speed 100
    visibilityLimit 0
    headlight {4}
}}

Inline {{
    url "{1}"
}}

Inline {{
    url "{2}"
}}

Inline {{
    url "{3}"
}}
)";

    constexpr std::string_view BACKGROUND = R"(
Background {{
    skyColor [
        0.1 0.3 0.8,   # 天頂（真上）の色：濃い青
        0.4 0.7 1.0,   # 空の中間：明るい青
        0.8 0.9 1.0    # 地平線付近：白っぽい水色
    ]
    skyAngle [ 0.8, 1.57 ]  # 上から順に色が切り替わる角度（ラジアン）
}})";

    constexpr std::string_view NIGHT_FALLBACK_BACKGROUND = R"(
Background {{
    skyColor [ 0.07 0.11 0.24 ]
}})";

    constexpr std::string_view LIGHT = R"(
DirectionalLight {{
    direction -0 -1.0 -0   # 光が進む方向（斜め上から地面へ向かうベクトル）
    color 1.0 0.98 0.9         # 光の色（わずかに温かみのある白）
    intensity 1.0              # 光の強さ（0.0〜1.0）
    ambientIntensity 0.3       # 環境光の強さ（影になる部分の明るさ）
    on TRUE                    # 光源のオン/オフ
    shadows {}                 # 影描画
}})";

    const bool use_custom_light = config.light || config.sun;
    Point init_pos = data.point_at(
        data.rows - 1,
        data.cols / 2
    );
    std::print(out,
               MAIN_VRML,
               VRML_HEADER,
               ground_filename,
               building_filename,
               cast_filename,
               use_custom_light ? "FALSE" : "TRUE",
               init_pos.x,
               500,
               init_pos.z + 500);

    if (config.sun) {
        std::println(out, NIGHT_FALLBACK_BACKGROUND);
        write_sun_and_day_night(out, data, config);
    } else {
        std::println(out, BACKGROUND);
        if (config.light) {
            std::println(out, LIGHT, config.shadows ? "TRUE" : "FALSE");
        }
    }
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
                 std::ostream& out_cast,
                 std::string_view out_cast_filename,
                 const VrmlConfig& config) {
    write_main_vrml(out,
                    data,
                    out_ground_filename,
                    out_building_filename,
                    out_cast_filename,
                    config);
    write_ground_vrml(out_ground, data, config.colorful_buildings);

    std::println("地面出力完了");

    write_building_vrml(out_building, data, config);

    std::println("建物出力完了");

    if (config.other) {
        write_other_vrml(out_building, data);
        std::println("Other出力完了");
    }

    if (config.building_names) {
        write_building_names(data, out_building);
        std::println("建物名出力完了");
    }

    export_casts(out_cast, data);
}
