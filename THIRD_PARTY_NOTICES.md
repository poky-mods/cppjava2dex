# Third-Party Notices

Runtime dependencies (fetched only in CI, pinned in `third_party/deps.cmake`):

| Component | Version | License | Upstream |
|---|---|---|---|
| tree-sitter | 0.24.7 | MIT | https://github.com/tree-sitter/tree-sitter |
| tree-sitter-java | 0.23.5 | MIT | https://github.com/tree-sitter/tree-sitter-java |
| miniz | 2.2.0 | MIT | https://github.com/richgel999/miniz |
| pugixml | 1.14 | MIT | https://github.com/zeux/pugixml |
| nlohmann/json | 3.11.3 | MIT | https://github.com/nlohmann/json |
| libcurl | 8.10.1 | curl license | https://curl.se/ |
| doctest (test-only) | 2.4.11 | MIT | https://github.com/doctest/doctest |

CI/local check tooling (never linked into native binaries, DEX checks only):
PyDex 1.1.0 (MIT) — https://github.com/poky-mods/pydex, installed from the pinned release wheel by `tools/install_pydex.py`.

CI-only reference tools (never linked into native binaries): OpenJDK/Temurin 17 (GPL-2.0+CE), Android SDK build-tools `d8`/`dexdump` (Apache-2.0), Android platform `android.jar` (Apache-2.0).

Full license texts are provided by the respective upstream distributions and are preserved in the CI dependency cache and release notices.
