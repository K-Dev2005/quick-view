cmake_minimum_required(VERSION 3.21)

find_package(Qt6 REQUIRED COMPONENTS Test)

add_executable(quickview_stage1_tests
    stage1_tests.cpp
)

target_link_libraries(quickview_stage1_tests PRIVATE
    quickview_core
    Qt6::Test
)

if(MSVC)
    target_compile_options(quickview_stage1_tests PRIVATE
        /W4
        /permissive-
        /utf-8
        /Zc:__cplusplus
    )
endif()

set_target_properties(quickview_stage1_tests PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
)

add_test(NAME stage1_tests COMMAND quickview_stage1_tests)

add_executable(quickview_stage2_tests
    stage2_tests.cpp
)

target_link_libraries(quickview_stage2_tests PRIVATE
    quickview_core
    Qt6::Test
)

if(MSVC)
    target_compile_options(quickview_stage2_tests PRIVATE
        /W4
        /permissive-
        /utf-8
        /Zc:__cplusplus
    )
endif()

set_target_properties(quickview_stage2_tests PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
)

add_test(NAME stage2_tests COMMAND quickview_stage2_tests)
