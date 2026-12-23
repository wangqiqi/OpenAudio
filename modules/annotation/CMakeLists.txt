oa_add_module(annotation
  DEPENDS core
  SOURCES
    src/annotation.cpp
    src/formats/io.cpp
    src/formats/json.cpp
    src/formats/json_parser.cpp
    src/formats/json_schema.cpp
    src/formats/textgrid.cpp
    src/formats/textgrid_parser.cpp
    src/formats/rttm.cpp
    src/formats/ctm.cpp
)

# Shared internal atomic-write helper (internal/oa_internal/) — PRIVATE,
# never installed, never part of the public API.
target_include_directories(oa_annotation PRIVATE ${PROJECT_SOURCE_DIR}/internal)