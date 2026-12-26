cmake_minimum_required(VERSION 3.21)

find_package(Qt6 REQUIRED COMPONENTS Test)

function(quickview_add_test target_name source_file)
    add_executable(${target_name} ${source_file})
    target_link_libraries(${target_name} PRIVATE
        quickview_core
        Qt6::Test
    )
    if(MSVC)
        target_compile_options(${target_name} PRIVATE
            /W4
            /permissive-
            /utf-8
            /Zc:__cplusplus
        )
    endif()
    set_target_properties(${target_name} PROPERTIES
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
    )
    add_test(NAME ${target_name} COMMAND ${target_name})
endfunction()

quickview_add_test(quickview_stage1_tests stage1_tests.cpp)
quickview_add_test(quickview_stage2_tests stage2_tests.cpp)
quickview_add_test(quickview_stage3_tests stage3_tests.cpp)
quickview_add_test(quickview_stage4_tests stage4_tests.cpp)
quickview_add_test(quickview_stage5_tests stage5_tests.cpp)
quickview_add_test(quickview_stage6_tests stage6_tests.cpp)
quickview_add_test(quickview_stage7_tests stage7_tests.cpp)
quickview_add_test(quickview_stage8_tests stage8_tests.cpp)
