cmake_minimum_required(VERSION 3.22)
project(android_container_codec LANGUAGES C CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
find_package(Python3 REQUIRED COMPONENTS Interpreter)
find_package(Threads REQUIRED)
foreach(required GFXSTREAM_ROOT MESA_IOSTREAM_INCLUDE PROTOBUF_ROOT PROTOBUF_LITE_LIBRARY PROTOC)
    if(NOT DEFINED ${required})
        message(FATAL_ERROR "Pass -D${required}=... (or use build.py)")
    endif()
endforeach()
set(G "${GFXSTREAM_ROOT}")
file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/generated")
set(GEN "${CMAKE_CURRENT_BINARY_DIR}/generated")
add_custom_command(OUTPUT "${GEN}/ProgramBinary.pb.cc" "${GEN}/ProgramBinary.pb.h"
    COMMAND "${PROTOC}" "--proto_path=${G}/guest/GLESv2_enc" "--cpp_out=lite:${GEN}"
        "${G}/guest/GLESv2_enc/ProgramBinary.proto"
    DEPENDS "${G}/guest/GLESv2_enc/ProgramBinary.proto" VERBATIM)
add_custom_command(OUTPUT "${GEN}/direct_decoder_wrappers.inc"
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tools/gen_direct_decoder.py"
        "${G}" "${GEN}/direct_decoder_wrappers.inc"
    DEPENDS tools/gen_direct_decoder.py src/direct_decoder.cpp "${G}/host/gl/gles2_dec/gles2_dec.cpp"
        "${G}/host/gl/gles2_dec/gles2_server_proc.h" VERBATIM)

add_library(codec_common STATIC "${G}/common/logging/logging.cpp")
target_include_directories(codec_common PUBLIC "${G}/common/logging/include")
if(ANDROID)
    target_link_libraries(codec_common PUBLIC log)
endif()
add_library(codec_guest STATIC
    "${G}/guest/GLESv2_enc/GL2Encoder.cpp"
    "${G}/guest/GLESv2_enc/GL2EncoderUtils.cpp"
    "${G}/guest/GLESv2_enc/GLESv2Validation.cpp"
    "${G}/guest/GLESv2_enc/gl2_client_context.cpp"
    "${G}/guest/GLESv2_enc/gl2_enc.cpp"
    "${G}/guest/GLESv2_enc/IOStream2.cpp"
    "${G}/guest/OpenglCodecCommon/ChecksumCalculator.cpp"
    "${G}/guest/OpenglCodecCommon/EncoderDebug.cpp"
    "${G}/guest/OpenglCodecCommon/GLClientState.cpp"
    "${G}/guest/OpenglCodecCommon/GLESTextureUtils.cpp"
    "${G}/guest/OpenglCodecCommon/GLSharedGroup.cpp"
    "${G}/guest/OpenglCodecCommon/glUtils.cpp"
    "${G}/guest/OpenglCodecCommon/IndexRangeCache.cpp"
    "${G}/common/etc/etc.cpp"
    "${G}/guest/android-emu/aemu/base/Tracing.cpp"
    "${GEN}/ProgramBinary.pb.cc" src/guest_unix_stream.cpp)
target_include_directories(codec_guest PUBLIC
    "${G}/guest/GLESv2_enc" "${G}/guest/OpenglCodecCommon/include"
    "${G}/guest/OpenglCodecCommon" "${G}/guest/android-emu"
    "${G}/common/etc/include" "${G}/third_party/opengl/include"
    "${MESA_IOSTREAM_INCLUDE}" "${PROTOBUF_ROOT}/src" "${GEN}" src
    PRIVATE compat/include)
target_link_libraries(codec_guest PUBLIC codec_common "${PROTOBUF_LITE_LIBRARY}" Threads::Threads)
# The standalone upstream source relies on a transitive memcpy declaration.
set_source_files_properties("${G}/guest/OpenglCodecCommon/GLSharedGroup.cpp"
    PROPERTIES COMPILE_OPTIONS "-include;cstring")
add_library(codec_host STATIC
    "${G}/host/gl/gles2_dec/gles2_dec.cpp"
    "${G}/host/gl/gles2_dec/gles2_server_context.cpp"
    "${G}/host/decoder_common/ChecksumCalculator.cpp"
    "${G}/host/decoder_common/ChecksumCalculatorThreadInfo.cpp"
    "${G}/common/base/Tracing.cpp"
    "${GEN}/direct_decoder_wrappers.inc"
    src/host_unix_stream.cpp src/direct_decoder.cpp src/decoder_transport.cpp)
target_include_directories(codec_host PUBLIC
    "${G}/host/iostream/include" "${G}/host/include"
    "${G}/host/decoder_common/include" "${G}/host/gl/gles2_dec"
    "${G}/common/base/include" "${G}/third_party/opengl/include" src
    PRIVATE "${GEN}")
target_link_libraries(codec_host PUBLIC codec_common EGL GLESv2 dl Threads::Threads)
if(ANDROID)
    set(VNDK_INCLUDE "$ENV{HOME}/.cache/android-container/vndk33/arm64/include" CACHE PATH "VNDK33 headers")
    set(WINDOW_HEADERS
        "${VNDK_INCLUDE}/frameworks/native/libs/nativewindow/include"
        "${VNDK_INCLUDE}/frameworks/native/libs/nativebase/include"
        "${VNDK_INCLUDE}/system/core/libcutils/include"
        "${VNDK_INCLUDE}/system/core/libsystem/include"
        "${VNDK_INCLUDE}/system/core/libutils/include"
        "${VNDK_INCLUDE}/frameworks/native/libs/arect/include"
        "${VNDK_INCLUDE}/hardware/libhardware/include")
    # Link complete components to catch missing upstream dependencies.
    add_library(container_gles2_guest SHARED "${G}/guest/GLESv2_enc/gl2_entry.cpp"
        src/guest_egl.cpp ../guest/frame_protocol.c)
    target_include_directories(container_gles2_guest PRIVATE ../guest ${WINDOW_HEADERS})
    target_link_libraries(container_gles2_guest PRIVATE -Wl,--whole-archive codec_guest -Wl,--no-whole-archive)
    target_link_options(container_gles2_guest PRIVATE -Wl,--no-undefined -Wl,-Bsymbolic)
    set_target_properties(container_gles2_guest PROPERTIES OUTPUT_NAME GLES_codec)
    add_library(container_gles2_host SHARED src/host_component.cpp src/app_host.cpp ../guest/frame_protocol.c)
    target_include_directories(container_gles2_host PRIVATE ../guest)
    target_link_libraries(container_gles2_host PRIVATE -Wl,--whole-archive codec_host -Wl,--no-whole-archive)
    target_link_libraries(container_gles2_host PRIVATE android)
    target_link_options(container_gles2_host PRIVATE -Wl,--no-undefined)
else()
    # Exclude gl2_entry so native GLES symbols remain native.
    add_executable(codec_roundtrip tests/roundtrip.cpp src/host_bridge.cpp)
    target_link_libraries(codec_roundtrip PRIVATE codec_guest codec_host)
    add_executable(codec_protocol_test tests/protocol.cpp)
    target_link_libraries(codec_protocol_test PRIVATE codec_guest codec_host)
    add_executable(codec_image_lifetime_test tests/image_lifetime.cpp)
    target_link_libraries(codec_image_lifetime_test PRIVATE codec_host)
    add_executable(codec_texture_image_test tests/texture_images.cpp)
    target_link_libraries(codec_texture_image_test PRIVATE codec_host)
endif()
