add_executable(remaster_tests
    ${CMAKE_SOURCE_DIR}/src/remaster/tests/remaster_tests.cpp
    ${CMAKE_SOURCE_DIR}/src/remaster/tests/ideas_tests.cpp
    ${CMAKE_SOURCE_DIR}/src/remaster/tests/addons_tests.cpp
    ${CMAKE_SOURCE_DIR}/src/remaster/tests/addons_b_tests.cpp
    ${CMAKE_SOURCE_DIR}/src/remaster/tests/guest_tests.cpp
    ${CMAKE_SOURCE_DIR}/src/remaster/remaster.cpp
    ${CMAKE_SOURCE_DIR}/src/remaster/ideas.cpp
    ${CMAKE_SOURCE_DIR}/src/remaster/disc.cpp
    ${CMAKE_SOURCE_DIR}/src/remaster/xa.cpp
    ${CMAKE_SOURCE_DIR}/src/remaster/xa_voice.cpp
    ${CMAKE_SOURCE_DIR}/src/remaster/audio.cpp
    ${CMAKE_SOURCE_DIR}/src/remaster/upscale.cpp
    ${CMAKE_SOURCE_DIR}/src/remaster/addons.cpp
    ${CMAKE_SOURCE_DIR}/src/remaster/addons_b.cpp
    ${CMAKE_SOURCE_DIR}/src/remaster/guest_logic.cpp
    ${CMAKE_SOURCE_DIR}/src/remaster/dev_room.cpp
)
target_include_directories(remaster_tests PRIVATE
    ${CMAKE_SOURCE_DIR}/include
    ${CMAKE_SOURCE_DIR}/src/remaster
    ${CMAKE_SOURCE_DIR}/src/remaster/tests
)
target_compile_features(remaster_tests PRIVATE cxx_std_20)

add_executable(addons_b_tests
    ${CMAKE_SOURCE_DIR}/src/remaster/addons_b.cpp
    ${CMAKE_SOURCE_DIR}/src/remaster/tests/addons_b_tests.cpp
    ${CMAKE_SOURCE_DIR}/src/remaster/tests/addons_b_main.cpp
)
target_include_directories(addons_b_tests PRIVATE
    ${CMAKE_SOURCE_DIR}/include
    ${CMAKE_SOURCE_DIR}/src/remaster/tests
)
target_compile_features(addons_b_tests PRIVATE cxx_std_20)
