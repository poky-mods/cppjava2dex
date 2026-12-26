add_library(cj2d_core STATIC
  src/common/access_flags.cpp
  src/common/ast.cpp
  src/common/diagnostics.cpp
  src/common/options.cpp
  src/common/source_manager.cpp
  src/dex/dex_writer.cpp
  src/frontend/tree_sitter_adapter.cpp
  src/ir/ir_builder.cpp
  src/sema/symbol_table.cpp
  src/sema/type_checker.cpp
  src/compiler.cpp
)
target_include_directories(cj2d_core PUBLIC
  "${CMAKE_CURRENT_SOURCE_DIR}/include"
  "${CMAKE_CURRENT_SOURCE_DIR}/src"
)
target_link_libraries(cj2d_core PUBLIC cj2d_ts_java cj2d_miniz cj2d_pugixml cj2d_json)
cj2d_apply_flags(cj2d_core)

if(CJ2D_BUILD_CLI)
  add_executable(cppjava2dex cli/main.cpp)
  target_link_libraries(cppjava2dex PRIVATE cj2d_core)
  cj2d_apply_flags(cppjava2dex)
endif()

if(CJ2D_BUILD_ANDROID)
  add_subdirectory(jni)
endif()

if(CJ2D_BUILD_LSP)
  add_subdirectory(lsp)
endif()
