cmake_minimum_required(VERSION 3.22)
project(CppJava2Dex VERSION 0.1.0 LANGUAGES C CXX)

option(CJ2D_BUILD_CLI "Build the cppjava2dex command-line frontend" ON)
option(CJ2D_BUILD_TESTS "Build C++ unit and fixture tests" ON)
option(CJ2D_BUILD_ANDROID "Build the Android JNI shared library" OFF)
option(CJ2D_BUILD_LSP "Build the standalone LSP server" OFF)

list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")
include(CompilerFlags)

# Third-party dependencies are fetched only when configuring in CI (or when a
# developer explicitly opts into a toolchain-enabled build).
include(third_party/deps.cmake)

# Populate sources only: upstream CMakeLists (notably tree-sitter-java's
# parser.c regeneration rule requiring the tree-sitter CLI) is intentionally
# not executed. All third-party targets below are defined locally.
foreach(_dep tree_sitter tree_sitter_java miniz pugixml nlohmann_json doctest)
  string(TOLOWER "${_dep}" _dep_lc)
  FetchContent_GetProperties(${_dep})
  if(NOT ${_dep_lc}_POPULATED)
    FetchContent_Populate(${_dep})
  endif()
endforeach()

# --- Normalize third-party targets into a consistent set of CMake targets ---

add_library(cj2d_ts_runtime STATIC "${tree_sitter_SOURCE_DIR}/lib/src/lib.c")
target_include_directories(cj2d_ts_runtime PUBLIC "${tree_sitter_SOURCE_DIR}/lib/include")
cj2d_apply_flags(cj2d_ts_runtime)

add_library(cj2d_ts_java STATIC "${tree_sitter_java_SOURCE_DIR}/src/parser.c")
target_include_directories(cj2d_ts_java PUBLIC "${tree_sitter_java_SOURCE_DIR}/src")
target_link_libraries(cj2d_ts_java PUBLIC cj2d_ts_runtime)
if(EXISTS "${tree_sitter_java_SOURCE_DIR}/src/scanner.c")
  target_sources(cj2d_ts_java PRIVATE "${tree_sitter_java_SOURCE_DIR}/src/scanner.c")
endif()
cj2d_apply_flags(cj2d_ts_java)

add_library(cj2d_miniz STATIC
  "${miniz_SOURCE_DIR}/miniz.c"
  "${miniz_SOURCE_DIR}/miniz_zip.c"
  "${miniz_SOURCE_DIR}/miniz_tinfl.c"
  "${miniz_SOURCE_DIR}/miniz_tdef.c"
)
target_include_directories(cj2d_miniz PUBLIC
  "${miniz_SOURCE_DIR}"
  "${CMAKE_CURRENT_SOURCE_DIR}/native/compat"
)
cj2d_apply_flags(cj2d_miniz)

add_library(cj2d_pugixml STATIC "${pugixml_SOURCE_DIR}/src/pugixml.cpp")
target_include_directories(cj2d_pugixml PUBLIC "${pugixml_SOURCE_DIR}/src")
cj2d_apply_flags(cj2d_pugixml)

add_library(cj2d_json INTERFACE)
target_include_directories(cj2d_json INTERFACE "${nlohmann_json_SOURCE_DIR}/single_include")
target_compile_features(cj2d_json INTERFACE cxx_std_17)

add_library(cj2d_doctest INTERFACE)
target_include_directories(cj2d_doctest INTERFACE
  "${doctest_SOURCE_DIR}"
  "${doctest_SOURCE_DIR}/doctest"
)

add_subdirectory(native)

include(CTest)
if(BUILD_TESTING AND CJ2D_BUILD_TESTS)
  add_subdirectory(native/tests)
endif()
