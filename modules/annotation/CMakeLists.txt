oa_add_module(annotation
  DEPENDS core
  SOURCES
    src/annotation.cpp
    src/formats/io.cpp
    src/formats/json.cpp
    src/formats/textgrid.cpp
    src/formats/rttm.cpp
    src/formats/ctm.cpp
)