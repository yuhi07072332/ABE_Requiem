#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <iosfwd>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

struct Option {
    std::vector<std::string> input_files; // 入力ファイル
    std::optional<std::string> input_dir; // 入力ディレクトリ
    std::filesystem::path output_file;    // 出力ファイル
    bool append = false; // 出力する際にファイルを上書きするのではなく追加する

    bool other = false;
    bool remove_building_noise = true;

    double smooth_ground_threshold = 0.15;
    int smooth_ground_block = 64;
    double smooth_building_threshold = 0.15;
    int smooth_building_block = 16;
    int median_filter = 3;

    std::uint32_t smooth_outline = 1;
    bool colorful_buildings = false;
    bool building_names = true;
    bool shadows = false;
    bool light = true;
    bool light = false;
    bool sun = false;
    double day_duration = 450.0;
    bool emphasize_outline = false;
    bool minecraft = false;

    std::ofstream open_output_file() const;
    std::pair<std::ofstream, std::string> open_output_file_suffix(
        std::string_view suffix) const;
};

Option parse_args(int argc, const char** argv);

void add_command(std::string name,
                 std::string desc,
                 std::function<void(const Option&)> action);

void add_command(std::string name,
                 std::string desc,
                 std::function<void()> action);

void run_command(const Option& opt);
