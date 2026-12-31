# vcpkg portfile template for OpenAudio.
#
# Submitting to microsoft/vcpkg: fork vcpkg, copy this directory to
# ports/openaudio/, fill in the REF/SHA512 of the release tarball, run
# `vcpkg install openaudio --dry-run` locally, then open a PR. Refresh the
# sha512 with `vcpkg install openaudio` after each release; bump version in
# vcpkg.json in lockstep with the CMake project() version.
vcpkg_download_distfile(ARCHIVE
    URLS "https://github.com/wangqiqi/OpenAudio/archive/refs/tags/v1.11.0.tar.gz"
    FILENAME "openaudio-1.11.0.tar.gz"
    SHA512 e9d471d8d9474900ed6484a542b8855c37c107b96864a8f56016b81faf0e0b92f0be9a93e94821f70710c58cc6974c1cd86ff6ee2015254c30d1a45e4e9e905e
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
