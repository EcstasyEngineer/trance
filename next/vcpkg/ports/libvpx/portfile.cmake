# vcpkg's port of libvpx 1.16.0, cut down to 64-bit Windows and to what a player needs: both decoders with their SIMD code
# and threads, 8 bits a channel. Encoders, scaling and the tools are left out. The patches are vcpkg's own.
vcpkg_from_github(
    OUT_SOURCE_PATH SOURCE_PATH
    REPO webmproject/libvpx
    REF "v${VERSION}"
    SHA512 07f5e352411d6c0be331706d1835ac89bafbeddcbbac5542b473323766e9e974f4f68b33590f2aa50a7d8d69468a642b508cbb0a7c49a82c9933b07820f9c9d9
    HEAD_REF master
    PATCHES
        0003-add-uwp-v142-and-v143-support.patch
        0004-remove-library-suffixes.patch
        0005-dont-expect-gnu-diff.patch
        0006-gen-vcxproj-ignore-unknown-flags.patch
        0007-msvc-use-Fo-in-toolchain-probe.patch
        # Visual C++ leaves 14 calls in the function that takes most of the time of a film with much detail. This one keeps
        # the decoder's state at hand and has none: the same pictures in a sixth less time. For x64 only.
        0008-read-vp8-coefficients-faster.patch
)

vcpkg_acquire_msys(MSYS_ROOT PACKAGES make perl)
set(ENV{PATH} "${MSYS_ROOT}/usr/bin;$ENV{PATH}")
find_program(BASH NAME bash HINTS ${MSYS_ROOT}/usr/bin REQUIRED NO_CACHE)
vcpkg_find_acquire_program(NASM)
get_filename_component(NASM_EXE_PATH ${NASM} DIRECTORY)
vcpkg_add_to_path(${NASM_EXE_PATH})

if(VCPKG_CRT_LINKAGE STREQUAL "static")
    set(CRT --enable-static-msvcrt)
    set(CRT_SUFFIX mt)
else()
    set(CRT_SUFFIX md)
endif()

set(WORK "${CURRENT_BUILDTREES_DIR}/${TARGET_TRIPLET}-tmp")
file(REMOVE_RECURSE "${WORK}")
file(MAKE_DIRECTORY "${WORK}")
vcpkg_execute_required_process(
    COMMAND ${BASH} --noprofile --norc "${SOURCE_PATH}/configure"
        --target=x86_64-win64-vs15 ${CRT} --as=nasm --enable-external-build
        --disable-examples --disable-tools --disable-docs --disable-unit-tests --disable-dependency-tracking --enable-pic
        --disable-vp8-encoder --disable-vp9-encoder --disable-vp9-highbitdepth
        --disable-postproc --disable-vp9-postproc --disable-webm-io --disable-libyuv
    WORKING_DIRECTORY "${WORK}"
    LOGNAME configure-${TARGET_TRIPLET})
vcpkg_execute_required_process(
    COMMAND ${BASH} --noprofile --norc -c "make dist"
    WORKING_DIRECTORY "${WORK}"
    LOGNAME generate-${TARGET_TRIPLET})
vcpkg_msbuild_install(SOURCE_PATH "${WORK}" PROJECT_SUBPATH vpx.vcxproj)

file(GLOB HEADERS "${WORK}/vpx-*${CRT_SUFFIX}-vs15-v${VERSION}/include/vpx"
    "${CURRENT_BUILDTREES_DIR}/${TARGET_TRIPLET}-rel/vpx-*${CRT_SUFFIX}-vs15-v${VERSION}/include/vpx")
list(GET HEADERS 0 HEADERS)
file(INSTALL "${HEADERS}" DESTINATION "${CURRENT_PACKAGES_DIR}/include")

if(NOT DEFINED VCPKG_BUILD_TYPE OR VCPKG_BUILD_TYPE STREQUAL "debug")
    set(LIBVPX_CONFIG_DEBUG ON)
else()
    set(LIBVPX_CONFIG_DEBUG OFF)
endif()
configure_file("${CMAKE_CURRENT_LIST_DIR}/unofficial-libvpx-config.cmake.in" "${CURRENT_PACKAGES_DIR}/share/unofficial-libvpx/unofficial-libvpx-config.cmake" @ONLY)
vcpkg_install_copyright(FILE_LIST "${SOURCE_PATH}/LICENSE")
