# Pinned third-party dependencies. Resolved by CMake FetchContent ONLY in CI
# (never downloaded or built in the local development environment).
include(FetchContent)
set(FETCHCONTENT_UPDATES_DISCONNECTED ON)
set(FETCHCONTENT_QUIET OFF)

FetchContent_Declare(
  tree_sitter
  GIT_REPOSITORY https://github.com/tree-sitter/tree-sitter.git
  GIT_TAG        v0.24.7
  GIT_SHALLOW    TRUE
)

FetchContent_Declare(
  tree_sitter_java
  GIT_REPOSITORY https://github.com/tree-sitter/tree-sitter-java.git
  GIT_TAG        v0.23.5
  GIT_SHALLOW    TRUE
)

FetchContent_Declare(
  miniz
  GIT_REPOSITORY https://github.com/richgel999/miniz.git
  GIT_TAG        2.2.0
  GIT_SHALLOW    TRUE
)

FetchContent_Declare(
  pugixml
  GIT_REPOSITORY https://github.com/zeux/pugixml.git
  GIT_TAG        v1.14
  GIT_SHALLOW    TRUE
)

FetchContent_Declare(
  nlohmann_json
  GIT_REPOSITORY https://github.com/nlohmann/json.git
  GIT_TAG        v3.11.3
  GIT_SHALLOW    TRUE
)

FetchContent_Declare(
  doctest
  GIT_REPOSITORY https://github.com/doctest/doctest.git
  GIT_TAG        v2.4.11
  GIT_SHALLOW    TRUE
)

# tree-sitter runtime: build only the C library, not CLI/tests/examples.
set(TS_BUILD_CLI OFF CACHE BOOL "" FORCE)
set(TS_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(TS_BUILD_DOCS OFF CACHE BOOL "" FORCE)
set(TS_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(PUGIXML_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(JSON_BuildTests OFF CACHE BOOL "" FORCE)
set(DOCTEST_WITH_TESTS OFF CACHE BOOL "" FORCE)
