#include <cstdlib>
#include <exception>
#include <filesystem>
#include <format>
#include <fstream>
#include <print>
#include <string>

#include <third_party/decoterm.hpp>

#include "cli.hpp"
#include "genk.hpp"

constexpr deco::Style hl = deco::bold | deco::fg(deco::bright_yellow);

/// 全てのアルゴリズムを実行
void exec_all(MapData& data, const Option& opt) {
    std::println("{}", "分類..." | hl);
    classify_map(data);

    std::println("{}", "欠損点補間..." | hl);
    fill_missing(data);

    std::println("{}", "建物処理..." | hl);
    process_buildings(data, opt.smooth_outline, opt.remove_building_noise);
    median_filter_buildings(data, opt.median_filter);

    if (opt.other) {
        std::println("{}", "Other処理..." | hl);
        process_others(data);
    }

    const int ground_before = data.ground_coords;
    const int building_before =
        data.building_coords + data.building_outline_coords;
    const int other_before = data.other_coords;
    const int before = ground_before + building_before + other_before;

    std::println("{}", "地面平滑化..." | hl);
    smooth_ground(data, opt.smooth_ground_block, opt.smooth_ground_threshold);

    std::println("{}", "建物平滑化..." | hl);
    smooth_buildings(
        data, opt.smooth_building_block, opt.smooth_building_threshold);

    const int ground_after = data.ground_coords;
    const int building_after =
        data.building_coords + data.building_outline_coords;
    const int other_after = opt.other ? data.other_coords : 0;
    const int after = ground_after + building_after + other_after;

    const auto reduction_percent = [](int before, int after) {
        if (before == 0) return 0.0;
        return static_cast<double>(before - after) * 100 / before;
    };
    const double ground_percent =
        reduction_percent(ground_before, ground_after);
    const double building_percent =
        reduction_percent(building_before, building_after);
    const double other_percent = reduction_percent(other_before, other_after);
    const double percent = reduction_percent(before, after);

    std::println("\n┌{0:─^16} 削減結果 {0:─^16}┐\n", "");

    std::println("  * 地面: {0} -> {1} {3}削減率{2:5.2f}%{4}",
                 ground_before,
                 ground_after,
                 ground_percent,
                 hl,
                 deco::reset);
    std::println("  * 建物: {0} -> {1} {3}削減率{2:5.2f}%{4}",
                 building_before,
                 building_after,
                 building_percent,
                 hl,
                 deco::reset);
    std::println("  * その他: {0} -> {1} {3}削減率{2:5.2f}%{4}",
                 other_before,
                 other_after,
                 other_percent,
                 hl,
                 deco::reset);
    std::println("  * 全体: {0} -> {1} {3}削減率{2:5.2f}%{4}",
                 before,
                 after,
                 percent,
                 hl,
                 deco::reset);
    std::println("\n  高さの平均絶対誤差: {:.2f}",
                 data.discrepancy_sum / data.grid.size());
    std::println("\n└{0:─^42}┘\n", "");
}

// ┌                                                         ┐
// │                        コマンド                         │
// └                                                         ┘
// NOTE:
// * コマンド関数は`void()`または`void(const Option& opt)`の形であること
// * 基本的な流れとして、`read_map(opt.input_files)`でMapDataを読み込み、
//   `opt.open_output_file()`で出力ファイルへの`std::ofstream`を受け取る

void report_heights(const Option& opt) {
    MapData data = read_map(opt.input_files);
    auto freq = calc_frequency(data.grid);
    std::println("ファイル: {}", opt.input_files);
    for (auto [lower, frequency] : freq)
        std::println("\"[{:>3}, {:>3}]\", {}", lower, lower + 5, frequency);
}

void gen_points(const Option& opt) {
    MapData data = read_map(opt.input_files);
    std::ofstream ofs = opt.open_output_file();
    export_points(data, ofs);
    std::println("{} に出力しました",
                 opt.output_file.filename().string()
                     | deco::fg(deco::bright_yellow));
}

void all(const Option& opt) {
    MapData data = read_map(opt.input_files);
    exec_all(data, opt);

    std::println("{}", "VRML化" | hl);
    auto out = opt.open_output_file();

    auto [out_ground, out_ground_filename] =
        opt.open_output_file_suffix("_ground");
    auto [out_building, out_building_filename] =
        opt.open_output_file_suffix("_building");
    auto [out_cast, out_cast_filename] =
        opt.open_output_file_suffix("_cast");

    export_vrml(data,
                out,
                out_ground,
                out_ground_filename,
                out_building,
                out_building_filename,
                out_cast,
                out_cast_filename,
                VrmlConfig {
                    .building_names = opt.building_names,
                    .other = opt.other,
                    .light = opt.light,
                    .shadows = opt.shadows,
                    .sun = opt.sun,
                    .day_duration = opt.day_duration,
                    .colorful_buildings = opt.colorful_buildings,
                    .emphasize_outline = opt.emphasize_outline,
                    .minecraft = opt.minecraft,
                });

    std::println("{} {}, {}, {}, {}に出力しました",
                 "完了" | deco::fg(deco::bright_green) | deco::bold,
                 opt.output_file.string(),
                 out_ground_filename,
                 out_building_filename,
                 out_cast_filename);
}

void dry_run(const Option& opt) {
    MapData data = read_map(opt.input_files);
    exec_all(data, opt);
}

void show_classify(const Option& opt) {
    MapData data = read_map(opt.input_files);
    classify_map(data);
    show_mapdata_types(data);
}

void show_buildings(const Option& opt) {
    MapData data = read_map(opt.input_files);
    classify_map(data);
    show_mapdata_buildings(data);
}

void show_heights(const Option& opt) {
    MapData data = read_map(opt.input_files);
    show_mapdata_heights(data);
}

void inspect(const Option& opt) {
    // 入力ファイルが指定されていない場合はエラー
    if (opt.input_files.empty())
        throw std::runtime_error("inspect: input file is required");

    MapData data = read_map(opt.input_files);

    // 元々欠損点だったかどうかを記録する配列
    std::vector<bool> originally_missing(data.rows * data.cols);
    for (int i = 0; i < data.rows; ++i) {
        for (int j = 0; j < data.cols; ++j) {
            originally_missing[i * data.cols + j] = data.is_missing(i, j);
        }
    }

    // アルゴリズムを実行１
    std::println("{}", "分類..." | hl);
    classify_map(data);

    std::println("{}", "欠損点補間..." | hl);
    fill_missing(data);

    // 一時ファイルにデータを保存
    constexpr const char* temp_file = "inspector_temp.dat";
    {
        std::ofstream ofs {temp_file};
        std::println(ofs, "MAPDATA 1");
        std::println(ofs, "{} {} {} {}", data.rows, data.cols, data.x, data.z);
        for (int i = 0; i < data.rows; ++i) {
            for (int j = 0; j < data.cols; ++j) {
                std::println(ofs,
                             "{} {} {}",
                             data.at(i, j),
                             static_cast<int>(data.type_at(i, j)),
                             originally_missing[i * data.cols + j] ? 1 : 0);
            }
        }
    }

    // アルゴリズムを実行２
    std::println("{}", "建物処理..." | hl);
    process_buildings(data, opt.smooth_outline, opt.remove_building_noise);
    median_filter_buildings(data, opt.median_filter);

    if (opt.other) {
        std::println("{}", "Other処理..." | hl);
        process_others(data);
    }

    const int ground_before = data.ground_coords;
    const int building_before =
        data.building_coords + data.building_outline_coords;
    const int other_before = data.other_coords;

    std::println("{}", "地面平滑化..." | hl);
    smooth_ground(data, opt.smooth_ground_block, opt.smooth_ground_threshold);
    const int ground_erased = ground_before - data.ground_coords;

    std::println("{}", "建物平滑化..." | hl);
    smooth_buildings(
        data, opt.smooth_building_block, opt.smooth_building_threshold);
    const int building_erased =
        building_before - (data.building_coords + data.building_outline_coords);

    const int other_after = opt.other ? data.other_coords : 0;
    const int other_erased = other_before - other_after;

    std::ofstream ofs {temp_file, std::ios::app};
    std::println(ofs,
                 "SMOOTHING {} {} {} {} {} {}",
                 ground_before,
                 ground_erased,
                 building_before,
                 building_erased,
                 other_before,
                 other_erased);

    std::println(ofs, "REDUCED_MAP 1");
    std::println(ofs, "{} {} {} {}", data.rows, data.cols, data.x, data.z);
    for (int i = 0; i < data.rows; ++i) {
        for (int j = 0; j < data.cols; ++j) {
            std::println(ofs,
                         "{} {} {}",
                         data.at(i, j),
                         static_cast<int>(data.type_at(i, j)),
                         originally_missing[i * data.cols + j] ? 1 : 0);
        }
    }
    ofs.close();

    // Pythonのビューアを起動
    const int result =
        std::system("python ./tools/inspector.py inspector_temp.dat");
    std::filesystem::remove(temp_file);
    if (result != 0)
        throw std::runtime_error("inspect: integrated viewer failed to start");
}

void test() {}

// ┌                                                         ┐
// │                          main                           │
// └                                                         ┘

int main(int argc, const char** argv) {
    try {
        // コマンドを登録
        add_command("all", "すべてのアルゴリズムとVRML化を実行", all);
        add_command(
            "dry-run", "すべてのアルゴリズム実行(VRML化はしない)", dry_run);

        add_command("show-heights", "点群の高さを図示", show_heights);
        add_command("show-classify", "classifyの結果を図示", show_classify);
        add_command("show-buildings", "建物を色分けで図示", show_buildings);

        add_command(
            "report-heights", "点群の高さの度数分布表を表示", report_heights);
        add_command("gen-points", "地図データから点群を直接出力", gen_points);

        add_command("inspect",
                    "すべてのアルゴリズムを実行し、総合ビューアを起動",
                    inspect);

        add_command("test", "テスト用コマンド", test);

        Option opt = parse_args(argc, argv);
        run_command(opt);
    } catch (const std::exception& e) {
        return 1;
    }
    return 0;
}
