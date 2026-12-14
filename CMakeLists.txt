cmake_minimum_required(VERSION 3.21)
project(CamRelay VERSION 0.1.4 LANGUAGES C CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
find_package(Qt6 6.5 REQUIRED COMPONENTS Widgets Network Multimedia)
include(native/opus.cmake)
include(FetchContent)
# Header-only import for the optional, user-installed native decoder.
FetchContent_Declare(openh264_headers
  GIT_REPOSITORY https://github.com/cisco/openh264.git
  GIT_TAG v2.7.0
  GIT_SHALLOW TRUE
  SOURCE_SUBDIR camrelay-headers-only)
FetchContent_MakeAvailable(openh264_headers)
FetchContent_Declare(qrcode
  GIT_REPOSITORY https://github.com/nayuki/QR-Code-generator.git
  GIT_TAG v1.8.0
  GIT_SHALLOW TRUE)
FetchContent_MakeAvailable(qrcode)
add_executable(camrelay WIN32 desktop/main.cpp ${qrcode_SOURCE_DIR}/cpp/qrcodegen.cpp)
target_include_directories(camrelay PRIVATE ${qrcode_SOURCE_DIR}/cpp)
target_include_directories(camrelay PRIVATE native ${openh264_headers_SOURCE_DIR}/codec/api)
target_link_libraries(camrelay PRIVATE Qt6::Widgets Qt6::Network Qt6::Multimedia opus)
include(CTest)
if(BUILD_TESTING)
  add_executable(codec_test tests/codec_test.cpp)
  target_include_directories(codec_test PRIVATE native)
  target_link_libraries(codec_test PRIVATE opus)
  add_test(NAME opus_roundtrip COMMAND codec_test)
endif()

if(WIN32)
  enable_language(RC)
  set(CAMRELAY_ICO "${CMAKE_CURRENT_SOURCE_DIR}/packaging/windows/camrelay.ico")
  configure_file(packaging/windows/app_icon.rc.in ${CMAKE_CURRENT_BINARY_DIR}/app_icon.rc @ONLY)
  target_sources(camrelay PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/app_icon.rc)
  target_link_libraries(camrelay PRIVATE ole32 uuid mfplat advapi32)
  if(BUILD_TESTING)
    add_executable(camera_smoke tests/windows_camera_smoke.cpp)
    target_link_libraries(camera_smoke PRIVATE ole32 oleaut32 strmiids uuid)
    add_executable(mf_camera_pipe_smoke tests/windows_mf_camera_smoke.cpp)
    target_link_libraries(mf_camera_pipe_smoke PRIVATE advapi32)
    add_test(NAME mf_camera_pipe COMMAND mf_camera_pipe_smoke)
    add_executable(mf_camera_format_smoke tests/windows_mf_format_smoke.cpp)
    target_link_libraries(mf_camera_format_smoke PRIVATE ole32 mfplat mfuuid)
  endif()
endif()
