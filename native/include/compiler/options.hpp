#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace cj2d {

struct CompileOptions {
    int release = 8;                // Java language level: 7, 8, 11, 17
    int min_api = 24;               // Android minApi for DEX/desugaring
    bool emit_dex = false;
    bool debug_info = true;
    bool emit_annotations = true;
    std::string android_jar;        // path to android.jar for API resolution
    std::vector<std::string> classpath;   // jars / directories
    std::vector<std::string> sources;     // .java files
    std::string output_dir;
    std::string manifest_path;
    std::string group_name;

    // Validates language level and minApi constraints; returns an error string
    // or empty string when valid.
    std::string validate() const;
};

}  // namespace cj2d
