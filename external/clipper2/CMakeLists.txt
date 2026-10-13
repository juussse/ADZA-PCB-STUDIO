# Clipper2 2.0.1 (Angus Johnson) — Boost Software License 1.0, ver LICENSE.
# Fuente: https://github.com/AngusJohnson/Clipper2 (solo la biblioteca C++).
add_library(clipper2 STATIC
    src/clipper.engine.cpp
    src/clipper.offset.cpp
    src/clipper.rectclip.cpp
    src/clipper.triangulation.cpp
)
target_include_directories(clipper2 PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_compile_features(clipper2 PUBLIC cxx_std_17)
