cmake_minimum_required(VERSION 3.16)
project(oa_consumer_demo CXX)

include(FetchContent)
FetchContent_Declare(
  OpenAudio
  GIT_REPOSITORY https://github.com/wangqiqi/OpenAudio.git
  GIT_TAG        v1.10.0  # pin the release, not a moving branch
  # In-tree builds are also fine: point FETCHCONTENT_SOURCE_DIR_OPENAUDIO
  # at a local checkout to consume it without the network.
)
FetchContent_MakeAvailable(OpenAudio)

add_executable(consumer main.cpp)
target_link_libraries(consumer PRIVATE OpenAudio::OpenAudio)
