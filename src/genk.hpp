#pragma once

#include <cmath>
#include <cstdint>
#include <iosfwd>
#include <map>
#include <set>
#include <string_view>
#include <vector>

/// VRMLでの座標を表す
struct Point {
    double x, y, z;
};

/// 行列内の位置を表す
struct Coord {
    int i, j;

    // 大小比較, ==, !=演算子
    auto operator<=>(const Coord&) const = default;

    // +-演算子
    Coord operator+(Coord other) const { return {i + other.i, j + other.j}; }
    Coord operator-(Coord other) const { return {i - other.i, j - other.j}; }
};

/// 建物
struct Building {
    std::set<Coord> coords;
    std::vector<std::vector<Coord>> outline_paths;
    bool has_inner = false;

    Coord top_left = {std::numeric_limits<int>::max(),
                      std::numeric_limits<int>::max()};
    Coord bottom_right = {0, 0};

    void append(Coord c);
    bool is_valid() const;
};

/// 点の種類
enum class Type : uint8_t {
    Unknown = 0,     // 未知
    Ground,          // 地面
    Building,        // 建物
    BuildingOutline, // 建物(輪郭)
    Other,
};

/// @brief ファイルから読み込んだ地図データ
///
/// @details
/// * x座標を列、z座標を行とした行列でマップ内の点群を表す
/// * 各要素にはy座標値と点の種類(`Type`)を格納している
/// * 行と列は0から始まる
struct MapData {
    std::vector<double> grid;
    std::vector<Type> types;
    std::vector<Building> buildings;
    std::vector<std::set<Coord>> others;

    int x, z; // 地図の左下の座標

    int rows; // 行数(z軸方向の長さ)
    int cols; // 列数(x軸方向の長さ)

    // 点群数集計
    int ground_coords = 0;
    int building_coords = 0;
    int building_outline_coords = 0;
    int other_coords = 0;

    // 誤差集計
    double discrepancy_sum = 0;

    /// i行j列のz座標を取得
    double at(int i, int j) const { return grid.at(i * cols + j); }
    double at(Coord c) const { return grid.at(c.i * cols + c.j); }
    double& at(int i, int j) { return grid.at(i * cols + j); }
    double& at(Coord c) { return grid.at(c.i * cols + c.j); }

    /// i行j列のTypeを取得
    const Type& type_at(int i, int j) const { return types.at(i * cols + j); }
    const Type& type_at(Coord c) const { return types.at(c.i * cols + c.j); }
    Type& type_at(int i, int j) { return types.at(i * cols + j); }
    Type& type_at(Coord c) { return types.at(c.i * cols + c.j); }

    /// i行j列の点が欠損点かどうかを判定
    bool is_missing(int i, int j) const { return std::isnan(at(i, j)); }
    bool is_missing(Coord c) const { return is_missing(c.i, c.j); }

    // i行j列の点がMapData範囲内に入っているか
    bool contains(int i, int j) const {
        return i >= 0 && i < rows && j >= 0 && j < cols;
    }
    bool contains(Coord c) const { return contains(c.i, c.j); }

    /*_____ 座標系変換 _____*/

    /// i行j列に対応するPointを取得
    Point point_at(int i, int j) const {
        return Point {
            static_cast<double>(x) + j, at(i, j), static_cast<double>(z) + i};
    }
    Point point_at(Coord c) const { return point_at(c.i, c.j); }

    int get_x(Coord c) const { return x + c.j; }
    int get_z(Coord c) const { return z + c.i; }
};

/* ----- utility ----- */

std::ostream& operator<<(std::ostream&, Coord);
std::ostream& operator<<(std::ostream&, Point);

void show_mapdata_types(const MapData& data);
void show_mapdata_heights(const MapData& data);
void show_mapdata_buildings(const MapData& data);
std::map<int, int> calc_frequency(const std::vector<double>& heights,
                                  int width = 5);
void log_warning(std::string_view message);

/* ----- building ----- */

void process_buildings(MapData& data,
                       std::uint32_t level,
                       bool remove_parent_noise = false);
void median_filter_buildings(MapData& data, int n);

/* ----- other ----- */

void process_others(MapData& data);

/* ----- missing ----- */

/// 欠損点補完
void fill_missing(MapData& data);

/* ----- smooth ------ */

void smooth_ground(MapData& data, int max_block, double init_threshold);
void smooth_buildings(MapData& data, int max_block, double init_threshold);

/* ----- vrml ----- */

struct VrmlConfig {
    bool building_names;
    bool other;
    bool light;
    bool shadows;
    bool sun;
    double day_duration;
    bool colorful_buildings;
    bool emphasize_outline;
    bool minecraft;
};

void export_points(const MapData& data, std::ostream& os);
void export_vrml(const MapData& data,
                 std::ostream& out,
                 std::ostream& out_ground,
                 std::string_view out_ground_filename,
                 std::ostream& out_building,
                 std::string_view out_building_filename,
                 std::ostream& out_cast,
                 std::string_view out_cast_filename,
                 const VrmlConfig& config);

/* ----- cast ----- */

void export_casts(std::ostream& out, const MapData& data);

/* ----- input ----- */

MapData read_map(const std::vector<std::string>& files);

/* ----- clあssいfAI ----- */

void classify_map(MapData& data);
