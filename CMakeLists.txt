cmake_minimum_required(VERSION 3.20)
project(FivemEsp LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
add_executable(fivem_esp src/main.cpp)
target_include_directories(fivem_esp PRIVATE src)
target_compile_definitions(fivem_esp PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX)
target_compile_options(fivem_esp PRIVATE /W4 /permissive- /utf-8)
target_link_libraries(fivem_esp PRIVATE user32 gdi32)
# keep offsets.ini next to the exe
add_custom_command(TARGET fivem_esp POST_BUILD
  COMMAND ${CMAKE_COMMAND} -E copy_if_different ${CMAKE_SOURCE_DIR}/offsets.ini $<TARGET_FILE_DIR:fivem_esp>)
