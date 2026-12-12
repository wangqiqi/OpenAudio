# Optional: only added when WITH_OPENCV=ON and listed in OPENAUDIO_BUILD_LIST.

find_package(OpenCV REQUIRED COMPONENTS core imgproc)

oa_add_module(opencv_bridge
  DEPENDS core
  SOURCES
    src/opencv_bridge.cpp
    src/sync.cpp
)

target_link_libraries(oa_opencv_bridge PUBLIC ${OpenCV_LIBS})
target_include_directories(oa_opencv_bridge PUBLIC ${OpenCV_INCLUDE_DIRS})
