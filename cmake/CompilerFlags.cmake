# Common compiler flags for host CI and Android NDK builds.
option(CJ2D_ENABLE_EXCEPTIONS "Enable C++ exceptions (required for JNI boundary)" ON)
option(CJ2D_STRIP_SYMBOLS "Enable section GC and dead stripping" ON)

function(cj2d_apply_flags target)
  target_compile_features(${target} PUBLIC cxx_std_17)
  set_target_properties(${target} PROPERTIES
    CXX_EXTENSIONS OFF
    POSITION_INDEPENDENT_CODE ON
  )
  if(MSVC)
    target_compile_options(${target} PRIVATE /W4 /permissive- /EHsc)
  else()
    target_compile_options(${target} PRIVATE
      -Wall -Wextra -Wpedantic -Wshadow
      $<$<BOOL:${CJ2D_ENABLE_EXCEPTIONS}>:-fexceptions>
      $<$<NOT:$<BOOL:${CJ2D_ENABLE_EXCEPTIONS}>>:-fno-exceptions>
    )
    if(CJ2D_STRIP_SYMBOLS AND NOT CMAKE_BUILD_TYPE STREQUAL "Debug")
      target_compile_options(${target} PRIVATE -ffunction-sections -fdata-sections)
      target_link_options(${target} PRIVATE -Wl,--gc-sections)
    endif()
  endif()
endfunction()
