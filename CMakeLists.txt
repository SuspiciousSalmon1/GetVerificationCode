cmake_minimum_required(VERSION 3.20)
project(GetVerificationCode LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

include(FetchContent)
FetchContent_Declare(json URL https://github.com/nlohmann/json/releases/download/v3.11.3/json.tar.xz)
FetchContent_MakeAvailable(json)

add_compile_definitions(UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
if(MSVC)
  add_compile_options(/utf-8 /W4 /permissive-)
endif()

add_library(mailtext STATIC src/code_extract.cpp src/mime.cpp)
target_include_directories(mailtext PUBLIC src)

add_executable(GetVerificationCode WIN32
  src/main.cpp
  src/http.cpp
  src/auth.cpp
  src/tls.cpp
  src/imap.cpp
  src/notify.cpp)
target_link_libraries(GetVerificationCode PRIVATE
  mailtext nlohmann_json::nlohmann_json winhttp crypt32 secur32 ws2_32 shell32 user32)
if(MINGW)
  target_link_options(GetVerificationCode PRIVATE -municode)
endif()

enable_testing()
add_executable(mail_test tests/mail_test.cpp)
target_link_libraries(mail_test PRIVATE mailtext)
add_test(NAME mail_test COMMAND mail_test)
