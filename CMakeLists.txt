cmake_minimum_required(VERSION 3.21)

project(QuickGlance
    VERSION 1.0.0
    DESCRIPTION "Fast native Windows file preview and light editing app"
    LANGUAGES CXX
)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
set(CMAKE_AUTOUIC ON)

find_package(Qt6 REQUIRED COMPONENTS Core Gui Widgets Network Multimedia MultimediaWidgets)
find_package(unofficial-libmupdf CONFIG REQUIRED)

include(FetchContent)
set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
FetchContent_Declare(
    QXlsx
    GIT_REPOSITORY https://github.com/QtExcel/QXlsx.git
    GIT_TAG        v1.5.1.1
    GIT_SHALLOW    TRUE
    SOURCE_SUBDIR  QXlsx
)
FetchContent_MakeAvailable(QXlsx)
if(TARGET QXlsx AND MSVC)
    target_compile_options(QXlsx PRIVATE /W0 /utf-8)
endif()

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
    src/viewers/pdf/PdfTypes.h
    src/viewers/pdf/PdfCommands.h
    src/viewers/pdf/PdfDocumentWorker.h
    src/viewers/pdf/PdfDocumentWorker.cpp
    src/viewers/pdf/PdfThumbnailModel.h
    src/viewers/pdf/PdfThumbnailModel.cpp
    src/viewers/pdf/PdfView.h
    src/viewers/pdf/PdfView.cpp
    src/viewers/pdf/PdfViewer.h
    src/viewers/pdf/PdfViewer.cpp
    src/viewers/image/ImageCommands.h
    src/viewers/image/ImageCanvas.h
    src/viewers/image/ImageCanvas.cpp
    src/viewers/image/ImageDialogs.h
    src/viewers/image/ImageDialogs.cpp
    src/viewers/image/ImageViewer.h
    src/viewers/image/ImageViewer.cpp
    src/viewers/video/VideoViewer.h
    src/viewers/video/VideoViewer.cpp
    src/viewers/sheet/SheetModel.h
    src/viewers/sheet/SheetModel.cpp
    src/viewers/sheet/SheetViewer.h
    src/viewers/sheet/SheetViewer.cpp
    src/viewers/office/OfficeDaemon.h
    src/viewers/office/OfficeDaemon.cpp
    src/viewers/office/OfficeViewer.h
    src/viewers/office/OfficeViewer.cpp
    src/shell/SingleInstanceGuard.h
    src/shell/SingleInstanceGuard.cpp
    src/shell/GlobalHotkey.h
    src/shell/GlobalHotkey.cpp
    src/shell/HotkeyDialog.h
    src/shell/HotkeyDialog.cpp
    src/shell/ExplorerSelection.h
    src/shell/ExplorerSelection.cpp
    src/shell/TrayController.h
    src/shell/TrayController.cpp
)

target_include_directories(quickview_core PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/src
)

target_link_libraries(quickview_core PUBLIC
    Qt6::Core
    Qt6::Gui
    Qt6::Widgets
    Qt6::Network
    Qt6::Multimedia
    Qt6::MultimediaWidgets
    unofficial::libmupdf::libmupdf
    QXlsx::QXlsx
)

if(WIN32)
    target_link_libraries(quickview_core PUBLIC
        ole32
        oleaut32
        shell32
        uuid
        uiautomationcore
    )
endif()

if(MSVC)
    target_compile_options(quickview_core PUBLIC
        /W4
        /permissive-
        /utf-8
        /Zc:__cplusplus
        /EHsc
    )
    target_compile_options(quickview_core PRIVATE /external:W0)
endif()

set(QUICKVIEW_APP_SOURCES src/app/main.cpp)
if(WIN32)
    list(APPEND QUICKVIEW_APP_SOURCES src/app/quickview.rc)
endif()

qt_add_executable(QuickGlance
    WIN32
    ${QUICKVIEW_APP_SOURCES}
)

target_link_libraries(QuickGlance PRIVATE
    quickview_core
)

set_target_properties(QuickGlance PROPERTIES
    OUTPUT_NAME "QuickGlance"
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
)

if(MSVC)
    target_compile_options(QuickGlance PRIVATE
        /W4
        /permissive-
        /utf-8
        /Zc:__cplusplus
    )
endif()

enable_testing()
add_subdirectory(tests)
