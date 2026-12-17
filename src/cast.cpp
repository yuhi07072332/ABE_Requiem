#include <array>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <optional>
#include <ostream>
#include <print>
#include <sstream>
#include <string>
#include <string_view>

#include "genk.hpp"

/// 人物モデル（キャスト）の配置設定
struct CastConfig {
    std::string wrl_path;           // 読み込むwrlファイルのパス
    double x;                       // 配置するワールドX座標
    std::optional<double> y;        // 配置するワールドY座標（std::nullopt の場合は地面の高さに自動接地）
    double z;                       // 配置するワールドZ座標
    double rotation_y = 0.0;        // Y軸回転（ラジアン: 0.0 ~ 6.283）
    double scale = 1.0;             // スケール倍率
    bool glow = false;              // 光らせる

    // アニメーション設定（anim_name が空なら静止）
    // anim_name を指定すると、自動で以下が作られます:
    //   - DEF <anim_name>Touch TouchSensor {}
    //   - DEF <anim_name> Transform { children [ ... ] }
    std::string_view anim_name = "";
    std::string_view anim_vrml = ""; // TimeSensor / Interpolator / ROUTE をそのまま記述
};

// =========================================================================
// ★ ここでwrlファイルパス・位置座標・個別アニメーションを指定してください
// =========================================================================
static const std::array<CastConfig, 5> CAST_LIST = {{
    {
        .wrl_path   = "Chuoji1124.wrl",
        .x          = -7416,
        .y          = 42,
        .z          = 32641,
        .rotation_y = 0.0,
        .scale      = 120.0,
        .glow = true,
        .anim_name  = "ChuojiAnim",
        .anim_vrml  = R"(
DEF ChuojiTimer TimeSensor {
    cycleInterval 2.0
    loop TRUE
    startTime 0.0
    stopTime 0.0
}

# scale=120.0 なので y=0.05 でワールド空間 約6m ジャンプ
DEF ChuojiPos PositionInterpolator {
    key [ 0.0, 0.5, 1.0 ]
    keyValue [
        0.0 0.0 0.0,
        0.0 0.0 0.0,
        0.0 0.0 0.0
    ]
}

# 1回転を3分割（120度刻み）にしてクォータニオン補間でも確実に回るようにする
DEF ChuojiRot OrientationInterpolator {
    key [ 0.0, 0.3333, 0.6667, 1.0 ]
    keyValue [
        0.0 1.0 0.0 0.0,
        0.0 1.0 0.0 2.0944,
        0.0 1.0 0.0 4.1888,
        0.0 1.0 0.0 6.2832
    ]
}

ROUTE ChuojiTimer.fraction_changed TO ChuojiPos.set_fraction
ROUTE ChuojiPos.value_changed TO ChuojiAnim.set_translation
ROUTE ChuojiTimer.fraction_changed TO ChuojiRot.set_fraction
ROUTE ChuojiRot.value_changed TO ChuojiAnim.set_rotation
)",
    },
    {
        .wrl_path   = "1628_K.wrl",
        .x          = -7130,
        .y          = 35,
        .z          = 32841,
        .rotation_y = 3.14,
        .scale      = 20.0,
    },
    {
        .wrl_path   = "1627_S.wrl",
        .x          = -7130,
        .y          = std::nullopt,
        .z          = 32811,
        .rotation_y = 0.0,
        .scale      = 20.0,
    },
    {
        .wrl_path   = "1629_M.wrl",
        .x          = -7078,
        .y          = std::nullopt,
        .z          = 32692,
        .rotation_y = 0.0,
        .scale      = 20.0,
    },
    {
        .wrl_path   = "1630_Y.wrl",
        .x          = -7078,
        .y          = std::nullopt,
        .z          = 32731,
        .rotation_y = 0.0,
        .scale      = 20.0,
    },
}};

/// ワールド座標 (x, z) に対応する地面のY座標を取得する（平滑化で間引かれていた場合は周辺から探索）
static double find_ground_y(const MapData& data, double world_x, double world_z) {
    const int center_i = static_cast<int>(std::llround(world_z)) - data.z;
    const int center_j = static_cast<int>(std::llround(world_x)) - data.x;

    if (data.contains(center_i, center_j) && !data.is_missing(center_i, center_j)) {
        return data.at(center_i, center_j);
    }

    for (int radius = 1; radius <= 32; ++radius) {
        for (int di = -radius; di <= radius; ++di) {
            for (int dj = -radius; dj <= radius; ++dj) {
                const Coord c{center_i + di, center_j + dj};
                if (data.contains(c) && !data.is_missing(c)
                    && data.type_at(c) == Type::Ground) {
                    return data.at(c);
                }
            }
        }
    }
    return 0.0;
}

/// wrlファイルを読み込み、先頭の "#VRML V2.0 utf8" ヘッダ行を除いた中身を返す
static std::optional<std::string> load_wrl_body(const std::filesystem::path& path) {
    std::ifstream ifs(path);
    if (!ifs.is_open()) {
        return std::nullopt;
    }

    std::ostringstream oss;
    std::string line;
    bool first_line = true;
    while (std::getline(ifs, line)) {
        if (first_line) {
            first_line = false;
            if (line.starts_with("#VRML")) {
                continue;
            }
        }
        oss << line << '\n';
    }
    return oss.str();
}

/// 人物専用のVRMLストリームに人物を配置する
void export_casts(std::ostream& out, const MapData& data) {
    std::println(out, "#VRML V2.0 utf8");

    // 静止キャラ用テンプレート
    constexpr std::string_view STATIC_HEADER = R"(
Transform {{
    translation {0:.3f} {1:.3f} {2:.3f}
    rotation 0 1 0 {3:.4f}
    scale {4:.4f} {4:.4f} {4:.4f}
    children [
)";
    constexpr std::string_view STATIC_FOOTER = R"(
    ]
}}
)";

    // アニメーションキャラ用テンプレート
    // 外側: 配置用 Transform + TouchSensor
    // 内側: アニメーション用 Transform (DEF {0})
    constexpr std::string_view ANIM_HEADER = R"(
Transform {{
    translation {1:.3f} {2:.3f} {3:.3f}
    rotation 0 1 0 {4:.4f}
    scale {5:.4f} {5:.4f} {5:.4f}
    children [
        DEF {0}Touch TouchSensor {{}}
        DEF {0} Transform {{
            children [
)";
    constexpr std::string_view ANIM_FOOTER = R"(
            ]
        }}
    ]
}}
)";

    constexpr std::string_view GLOW = R"(
PointLight {{
    location {} {} {}
    color 1.0 1.0 0.8     # 光の色
    intensity 1.0         # 光の強さ（0.0〜1.0）
    radius 50.0           # 光が届く範囲
}}
)";

    std::size_t placed_count = 0;
    for (const auto& cast : CAST_LIST) {
        auto body = load_wrl_body(cast.wrl_path);
        if (!body) {
            std::println(stderr,
                         "警告: 人物wrlファイル '{}' を開けなかったためスキップしました",
                         cast.wrl_path);
            continue;
        }

        const double pos_y = cast.y.value_or(find_ground_y(data, cast.x, cast.z));

        if (!cast.anim_name.empty()) {
            std::print(out,
                       ANIM_HEADER,
                       cast.anim_name,
                       cast.x,
                       pos_y,
                       cast.z,
                       cast.rotation_y,
                       cast.scale);
            out << *body;
            std::print(out, ANIM_FOOTER);
            out << cast.anim_vrml << '\n';
        } else {
            std::print(out,
                       STATIC_HEADER,
                       cast.x,
                       pos_y,
                       cast.z,
                       cast.rotation_y,
                       cast.scale);
            out << *body;
            std::print(out, STATIC_FOOTER);
        }

        if (cast.glow) {
            std::print(out, GLOW, cast.x, cast.y.value_or(0), cast.z);
        }
        ++placed_count;
    }


    std::println(out, GLOW, -7416, 47, 32641);

    std::println("人物配置完了 ({} / {} 体)", placed_count, CAST_LIST.size());
}
