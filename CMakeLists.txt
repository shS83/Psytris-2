cmake_minimum_required(VERSION 3.16)
project(Psytris LANGUAGES CXX)

find_package(PkgConfig REQUIRED)
pkg_check_modules(SDL2 REQUIRED IMPORTED_TARGET sdl2)
pkg_check_modules(TTF REQUIRED IMPORTED_TARGET SDL2_ttf)
pkg_check_modules(MIXER REQUIRED IMPORTED_TARGET SDL2_mixer)

add_executable(psytris psytris.cpp)
target_compile_features(psytris PRIVATE cxx_std_17)
target_compile_options(psytris PRIVATE -Wall -Wextra -Wpedantic)
target_link_libraries(psytris PRIVATE PkgConfig::SDL2 PkgConfig::TTF PkgConfig::MIXER)
# Resurssit löytyvät myös silloin, kun ohjelma käynnistetään toisesta hakemistosta.
add_custom_command(TARGET psytris POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory
    ${CMAKE_CURRENT_SOURCE_DIR}/assets $<TARGET_FILE_DIR:psytris>/assets)

include(CTest)
if(BUILD_TESTING)
    add_executable(psytris-tests game_tests.cpp)
    target_compile_features(psytris-tests PRIVATE cxx_std_17)
    target_compile_options(psytris-tests PRIVATE -Wall -Wextra -Wpedantic)
    add_test(NAME game-rules COMMAND psytris-tests)
    add_test(NAME ui-flow COMMAND psytris --test-ui --benchmark
        --scores ${CMAKE_CURRENT_BINARY_DIR}/ui-test-scores.txt)
    set_tests_properties(ui-flow PROPERTIES
        ENVIRONMENT "SDL_VIDEODRIVER=dummy;SDL_AUDIODRIVER=dummy"
        TIMEOUT 45)
    add_test(NAME ui-fixed-resolution COMMAND psytris --test-ui --benchmark --resolution 1920x1080
        --scores ${CMAKE_CURRENT_BINARY_DIR}/ui-resolution-test-scores.txt)
    set_tests_properties(ui-fixed-resolution PROPERTIES
        ENVIRONMENT "SDL_VIDEODRIVER=dummy;SDL_AUDIODRIVER=dummy"
        TIMEOUT 60)
endif()
