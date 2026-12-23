oa_add_module(gui
  DEPENDS annotation core
  SOURCES
    src/annotation_editor.cpp
    src/annotation_layer.cpp
    src/app.cpp
    src/button.cpp
    src/font.cpp
    src/help_overlay.cpp
    src/slider.cpp
    src/stack.cpp
    src/surface.cpp
    src/tier_lane.cpp
    src/widget.cpp
    src/waveform_view.cpp
    src/x11_backend.cpp
)

# Shared internal X11 dlopen loader (internal/oa_internal/) — PRIVATE,
# same pattern as highgui/annotation/audiocodecs.
target_include_directories(oa_gui PRIVATE ${PROJECT_SOURCE_DIR}/internal)

# X11 is dlopen'd, not linked; only the loader needs to be resolvable
# (same pattern as highgui).
target_link_libraries(oa_gui PRIVATE ${CMAKE_DL_LIBS})

# The backend includes <X11/Xlib.h> at compile time for the type names only
# (the library itself is loaded at runtime, never linked). We need a *complete*
# X11 header tree, and we must give it priority over any toolchain-injected
# include tree — without dragging the rest of the system headers along:
#  - Anchor find_path on X11/X.h. Some toolchain include trees (e.g. a conda
#    env's) ship X11/Xlib.h but omit X11/X.h, which Xlib.h then #includes;
#    anchoring on the missing file skips those broken trees for a complete one.
#  - Stage the tree through a link farm (<farm>/X11 -> <dir>/X11) and put the
#    farm on the include path. Adding the system dir itself (/usr/include)
#    would shadow glibc headers such as <dlfcn.h>, which this toolchain
#    otherwise resolves correctly from its own sysroot; a dir holding just
#    X11/ avoids that. GCC searches -I dirs before -isystem dirs regardless of
#    order, so the farm also wins over a wrapper compiler's -isystem tree.
#  - No complete tree (or the farm can't be staged): compile the backend to its
#    NotImplemented stub; the module stays fully usable headless.
find_path(OA_X11_INCLUDE_DIR
  NAMES X11/X.h
  PATHS /usr/include /usr/local/include
)
set(OA_X11_FARM ${CMAKE_CURRENT_BINARY_DIR}/oa_x11_include)
if(OA_X11_INCLUDE_DIR)
  file(MAKE_DIRECTORY ${OA_X11_FARM})
  if(NOT EXISTS ${OA_X11_FARM}/X11)
    file(CREATE_LINK ${OA_X11_INCLUDE_DIR}/X11 ${OA_X11_FARM}/X11 SYMBOLIC RESULT oa_x11_link)
  endif()
endif()
if(OA_X11_INCLUDE_DIR AND EXISTS ${OA_X11_FARM}/X11)
  target_compile_definitions(oa_gui PRIVATE OA_GUI_X11_HEADERS=1)
  target_include_directories(oa_gui PRIVATE ${OA_X11_FARM})
else()
  message(WARNING "OpenAudio: no usable complete X11 headers; gui::run_x11 will report NotImplemented")
  target_compile_definitions(oa_gui PRIVATE OA_GUI_X11_HEADERS=0)
endif()