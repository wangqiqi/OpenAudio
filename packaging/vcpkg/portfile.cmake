# vcpkg portfile template for OpenAudio.
#
# Submitting to microsoft/vcpkg: fork vcpkg, copy this directory to
# ports/openaudio/, fill in the REF/SHA512 of the release tarball, run
# `vcpkg install openaudio --dry-run` locally, then open a PR. Refresh the
# sha512 with `vcpkg install openaudio` after each release; bump version in
# vcpkg.json in lockstep with the CMake project() version.
vcpkg_download_distfile(ARCHIVE
    URLS "https://github.com/wangqiqi/OpenAudio/archive/refs/tags/v1.10.1.tar.gz"
    FILENAME "openaudio-1.10.1.tar.gz"
    SHA512 a4459a27249d581233cf29031c017838683e31ac9f596377ad886aaebfe952da552bbcb2b0e4809d3c31c96d7e1dc52f1c9b12b0e1e47973bfc86a806f32a0f6
)
vcpkg_extract_source_archive(
    SOURCE_PATH
    ARCHIVE "${ARCHIVE}"
)

vcpkg_cmake_configure(
    SOURCE_PATH "${SOURCE_PATH}"
    OPTIONS
        -DBUILD_OA_TESTS=OFF
        -DBUILD_OA_SAMPLES=OFF
        -DBUILD_OA_BENCH=OFF
        # Static triplets get a static C API; dynamic triplets still build
        # the shared one through BUILD_SHARED_LIBS.
        -DOPENAUDIO_CAPI_SHARED=OFF
        # Modules: the default list minus tests; audioio/highgui behind features.
        -DOPENAUDIO_BUILD_LIST=core,dsp,audiocodecs,features,analysis,capi
)
vcpkg_cmake_install()
vcpkg_cmake_config_fixup(PACKAGE_NAME OpenAudio CONFIG_PATH lib/cmake/OpenAudio)
vcpkg_copy_pdbs()

vcpkg_install_copyright(FILE_LIST "${SOURCE_PATH}/LICENSE")
