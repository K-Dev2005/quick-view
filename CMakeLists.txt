cmake_minimum_required(VERSION 3.21)

project(QuickView
    VERSION 0.1.0
    DESCRIPTION "Fast native Windows file preview and light editing app"
    LANGUAGES CXX
)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
set(CMAKE_AUTOUIC ON)

find_package(Qt6 REQUIRED COMPONENTS Core Gui Widgets)

# Use qt_standard_project_setup only if available (Qt 6.3+)
if(COMMAND qt_standard_project_setup)
    qt_standard_project_setup(REQUIRES 6.5)
endif()

add_library(quickview_core STATIC
    src/app/AppInfo.h
    src/app/MainWindow.h
    src/app/MainWindow.cpp
    src/viewers/IViewer.h
    src/viewers/StatusViewer.h
    src/viewers/StatusViewer.cpp
    src/viewers/ViewerRegistry.h
    src/viewers/ViewerRegistry.cpp
)

target_include_directories(quickview_core PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/src
)

target_link_libraries(quickview_core PUBLIC
    Qt6::Core
    Qt6::Gui
    Qt6::Widgets
)

if(MSVC)
    target_compile_options(quickview_core PUBLIC
        /W4
        /permissive-
        /utf-8
        /Zc:__cplusplus
        /EHsc
    )
endif()

qt_add_executable(QuickView
    WIN32
    src/app/main.cpp
)

target_link_libraries(QuickView PRIVATE
    quickview_core
)

set_target_properties(QuickView PROPERTIES
    OUTPUT_NAME "QuickView"
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
)

if(MSVC)
    target_compile_options(QuickView PRIVATE
        /W4
        /permissive-
        /utf-8
        /Zc:__cplusplus
    )
endif()

enable_testing()
add_subdirectory(tests)
