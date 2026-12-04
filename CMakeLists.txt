cmake_minimum_required(VERSION 3.21)
project(CamRelay VERSION 0.1.0 LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
find_package(Qt6 6.5 REQUIRED COMPONENTS Widgets Network Multimedia)
include(FetchContent)
FetchContent_Declare(qrcode
  GIT_REPOSITORY https://github.com/nayuki/QR-Code-generator.git
  GIT_TAG v1.8.0
  GIT_SHALLOW TRUE)
FetchContent_MakeAvailable(qrcode)
add_executable(camrelay WIN32 desktop/main.cpp ${qrcode_SOURCE_DIR}/cpp/qrcodegen.cpp)
target_include_directories(camrelay PRIVATE ${qrcode_SOURCE_DIR}/cpp)
target_link_libraries(camrelay PRIVATE Qt6::Widgets Qt6::Network Qt6::Multimedia)

if(WIN32)
  target_link_libraries(camrelay PRIVATE ole32 uuid)
endif()
