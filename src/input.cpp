#include <fstream>
#include <print>
#include <vector>
#include <cstdio>
#include <algorithm>
#include <stdexcept>
#include <string>
#include <string_view>
#include <limits>
#include <utility>

#include "genk.hpp"

constexpr int LEAST_POINTS_PER_FILE = 1045486;

struct BoundingBox {
    std::vector<Point> pts;
    int min_x, min_z, max_x, max_z;
};

/// @brief データファイルの点座標を全て読み込む
///
/// @returns 点群配列、x座標, y座標の最大値及び最小値
/// @throws
/// ファイルが開けない場合や読み込み失敗した場合はruntime_errorを投げる
static BoundingBox read_points(std::string_view data_path) {
    std::ifstream ifs(data_path.data());
    if (!ifs.is_open())
        throw std::runtime_error("read_points(): ファイルを開けませんでした");

    std::vector<Point> pts;
    pts.reserve(LEAST_POINTS_PER_FILE);

    int min_x = std::numeric_limits<int>::max();
    int min_z = std::numeric_limits<int>::max();
    int max_x = std::numeric_limits<int>::min();
    int max_z = std::numeric_limits<int>::min();

    std::string buf;
    while (std::getline(ifs, buf)) {
        double x, z, y;
        if (std::sscanf(buf.data(), "%10lf%10lf%10lf", &x, &z, &y) != 3) {
            throw std::runtime_error("read_points(): 読み込み失敗しました");
        }
        z = -z;
        pts.push_back({x, y, z});
        min_x = std::min(min_x, (int)x);
        min_z = std::min(min_z, (int)z);
        max_x = std::max(max_x, (int)x);
        max_z = std::max(max_z, (int)z);
    }

    return {std::move(pts), min_x, min_z, max_x, max_z};
}

/// @brief 地図データから点群を読み込み、`MapData`を作成
///
/// @details
/// この関数は`read_points()`から点群を読み込み、さらに2次元配列になる
/// ように点群の欠損点を補う(補間は行わない, すなわち欠損点としてdataに格納)
MapData read_map(const std::vector<std::string>& files) {
    std::vector<Point> pts;
    pts.reserve(LEAST_POINTS_PER_FILE * files.size());

    int min_x = std::numeric_limits<int>::max();
    int min_z = std::numeric_limits<int>::max();
    int max_x = std::numeric_limits<int>::min();
    int max_z = std::numeric_limits<int>::min();

    for (const auto& file : files) {
        auto box = read_points(file);
        min_x = std::min(min_x, box.min_x);
        min_z = std::min(min_z, box.min_z);
        max_x = std::max(max_x, box.max_x);
        max_z = std::max(max_z, box.max_z);
        pts.append_range(box.pts);
    }

    const int rows = max_z - min_z + 1;
    const int cols = max_x - min_x + 1;

    std::vector<double> grid(rows * cols,
                             std::numeric_limits<double>::quiet_NaN());

    for (Point p : pts) {
        // VRMLのz軸の方向が逆なので読み込み段階で逆にする
        const int i = p.z - min_z;
        const int j = p.x - min_x;
        if (p.y == -9999.99) continue;
        grid[i * cols + j] = p.y;
    }

    MapData data = MapData {
        .grid = std::move(grid),
        .types = std::vector(rows * cols, Type::Unknown),
        .buildings = std::vector<Building>(),
        .others = std::vector<std::set<Coord>>(),
        .x = min_x,
        .z = min_z,
        .rows = rows,
        .cols = cols,
    };


    std::println("データ入力: ");
    std::println("\tサイズ: {} x {}", data.rows, data.cols);
    std::println("\t左下: {}, {}", data.x, data.z);

    return data;
}

