# Consumer example — using OpenAudio from a downstream project

A minimal downstream project that consumes OpenAudio and links
`OpenAudio::OpenAudio`. Build it from this directory:

```bash
cmake -S . -B build \
  -DFETCHCONTENT_SOURCE_DIR_OPENAUDIO=/path/to/OpenAudio   # local checkout
cmake --build build -j
./build/consumer /path/to/samples/testdata/speech/sample-speech-short.wav
```

Without the override, `FetchContent` pulls the repository from GitHub at
the release tag pinned in `CMakeLists.txt` (v1.10.1 at the time of
writing). The build verifies the
as-a-subproject path end to end — CMake config, the umbrella header, the
generated `oa/core/version.hpp`, and the `OpenAudio::<module>` targets.

After `cmake --install`, consumers can equally use `find_package`:

```cmake
find_package(OpenAudio CONFIG REQUIRED)
target_link_libraries(app PRIVATE OpenAudio::OpenAudio)
```
