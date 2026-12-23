oa_add_module(highgui
  DEPENDS audioio features dsp core
  SOURCES
    src/highgui.cpp
    src/deflate.cpp
    src/png_writer.cpp
    src/x11_window.cpp
)

# X11 is dlopen'd, not linked; only the loader needs to be resolvable.
target_link_libraries(oa_highgui PRIVATE ${CMAKE_DL_LIBS})

# Shared internal atomic-write helper (internal/oa_internal/) — PRIVATE,
# never installed, never part of the public API.
target_include_directories(oa_highgui PRIVATE ${PROJECT_SOURCE_DIR}/internal)
