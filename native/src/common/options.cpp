#include "compiler/options.hpp"

namespace cj2d {

std::string CompileOptions::validate() const {
    if (release != 7 && release != 8 && release != 11 && release != 17) {
        return "unsupported --release " + std::to_string(release) + " (expected 7, 8, 11 or 17)";
    }
    if (min_api < 21 || min_api > 40) {
        return "unsupported --min-api " + std::to_string(min_api) + " (expected 21..40)";
    }
    if (sources.empty()) {
        return "no source files provided";
    }
    return "";
}

}  // namespace cj2d
