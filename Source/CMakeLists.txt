cmake_minimum_required(VERSION 3.16)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(GCC_min_version 10)
set(CMAKE_OSX_DEPLOYMENT_TARGET "13.0")
project(dolphin-memory-engine)

set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# Tag run
if(DEFINED ENV{APP_VERSION})
    set(APP_VERSION $ENV{APP_VERSION})
endif()

# Non-tag run
if(NOT DEFINED APP_VERSION)
    if(DEFINED ENV{GITHUB_SHA})
        string(SUBSTRING "$ENV{GITHUB_SHA}" 0 7 VERSION_SHA)
        set(APP_VERSION ${VERSION_SHA})
    else()
        string(TIMESTAMP CURRENT_DATE "%Y-%m-%d")
        set(APP_VERSION dev-${CURRENT_DATE})
    endif()
endif()

configure_file(
    "${CMAKE_CURRENT_SOURCE_DIR}/include/version.h.in"
    "${CMAKE_CURRENT_BINARY_DIR}/include/version.h"
)

include_directories("${CMAKE_CURRENT_BINARY_DIR}/include")


if(WIN32)
    set(DolphinProcessSrc DolphinProcess/Windows/WindowsDolphinProcess.cpp)
    set(ExeIconSrc Resources/exeicon.rc)
endif(WIN32)

if(UNIX AND NOT APPLE)
   set(DolphinProcessSrc DolphinProcess/Linux/LinuxDolphinProcess.cpp)
   set(DesktopEntrySrc GUI/DesktopEntry.cpp)
endif(UNIX AND NOT APPLE)

if(APPLE)
   set(DolphinProcessSrc DolphinProcess/Mac/MacDolphinProcess.cpp)
endif(APPLE)

set(SRCS ${DolphinProcessSrc}
         DolphinProcess/DolphinAccessor.cpp
         Common/MemoryCommon.cpp
         Common/ExpressionEvaluator.cpp
         Common/PPC/PowerPCAssembler.cpp
         Common/PPC/PowerPCDisassembler.cpp
         MemoryWatch/MemWatchEntry.cpp
         MemoryWatch/MemWatchTreeNode.cpp
         CheatEngineParser/CheatEngineParser.cpp
         MemoryScanner/MemoryScanner.cpp
         GUI/GUICommon.cpp
         GUI/Settings/SConfig.cpp
         GUI/Settings/DlgSettings.cpp
         GUI/MemCopy/DlgCopy.cpp
         GUI/MemWatcher/MemWatchDelegate.cpp
         GUI/MemWatcher/MemWatchModel.cpp
         GUI/MemWatcher/Dialogs/DlgChangeType.cpp
         GUI/MemWatcher/Dialogs/DlgAddWatchEntry.cpp
         GUI/MemWatcher/MemWatchWidget.cpp
         GUI/MemWatcher/Dialogs/DlgImportCTFile.cpp
         GUI/MemWatcher/Dialogs/DlgOffsetWatches.cpp
         GUI/MemScanner/ResultsListModel.cpp
         GUI/MemScanner/MemScanWidget.cpp
         GUI/MemViewer/MemViewer.cpp
         GUI/MemViewer/MemViewerWidget.cpp
         GUI/MainWindow.cpp
         ${DesktopEntrySrc}
         GUI/Widgets/AddressInputWidget.cpp
				 GUI/StructEditor/StructEditorWidget.cpp
				 GUI/StructEditor/StructDetailModel.cpp
				 GUI/StructEditor/StructSelectModel.cpp
				 Structs/StructTreeNode.cpp
				 Structs/StructDef.cpp
				 Structs/FieldDef.cpp
         Resources/resource.qrc
         ${ExeIconSrc}
         main.cpp)

set(CMAKE_INCLUDE_CURRENT_DIR ON)

if (WIN32)
    set(USE_SYSTEM_QT6_DEFAULT OFF)
else ()
    set(USE_SYSTEM_QT6_DEFAULT ON)
endif ()
set(USE_SYSTEM_QT6 ${USE_SYSTEM_QT6_DEFAULT} CACHE STRING
    "Use system Qt 6 (ON/OFF/AUTO). The bundled static Qt is only available on Windows.")

# Prebuilt static Qt from dme-ext-win-qt releases
set(QT_REPO "https://github.com/dreamsyntax/dme-ext-win-qt")
set(QT_TAG 6.8.3)
set(QT_HASH_x64 "da3dd707b0c57dde4f77c5f11ce25a83459f849b167c926f263687b1c91e5a71")
set(QT_HASH_arm64 "e8e773ca54c4444fc7a11076461d28dd83e7b4f4e19218dc2d5669c1331f2c95")

if (POLICY CMP0135)
    cmake_policy(SET CMP0135 NEW)
endif ()

function(dme_windows_arch PROCESSOR OUTPUT_VAR)
    if (PROCESSOR MATCHES "^(ARM64|arm64|aarch64)$")
        set(${OUTPUT_VAR} arm64 PARENT_SCOPE)
    elseif (PROCESSOR MATCHES "^(x64|AMD64|amd64|x86_64)$")
        set(${OUTPUT_VAR} x64 PARENT_SCOPE)
    else ()
        message(FATAL_ERROR "No bundled Qt for architecture: ${PROCESSOR}")
    endif ()
endfunction()

function(dme_fetch_qt ARCH OUTPUT_VAR)
    include(FetchContent)
    FetchContent_Declare(qt-${ARCH}
        URL ${QT_REPO}/releases/download/${QT_TAG}/qt-windows-${ARCH}.7z
        URL_HASH SHA256=${QT_HASH_${ARCH}}
        # Prebuilt binaries only, nothing to add_subdirectory()
        SOURCE_SUBDIR NoCMakeLists
    )
    FetchContent_MakeAvailable(qt-${ARCH})
    set(${OUTPUT_VAR} "${qt-${ARCH}_SOURCE_DIR}" PARENT_SCOPE)
endfunction()

macro(dme_use_bundled_qt6)
    if (NOT WIN32)
        message(FATAL_ERROR "Bundled Qt is only available on Windows. Install Qt 6 and set USE_SYSTEM_QT6=ON.")
    endif ()
    dme_windows_arch("${CMAKE_CXX_COMPILER_ARCHITECTURE_ID}" QT_TARGET_ARCH)
    dme_windows_arch("${CMAKE_HOST_SYSTEM_PROCESSOR}" QT_HOST_ARCH)
    message(STATUS "Using bundled static Qt (${QT_TARGET_ARCH})")

    dme_fetch_qt(${QT_TARGET_ARCH} QT_INSTALL_DIR)
    if (NOT QT_TARGET_ARCH STREQUAL QT_HOST_ARCH)
        # Cross-compiling needs moc/rcc from a Qt that runs on the host
        dme_fetch_qt(${QT_HOST_ARCH} QT_HOST_PATH)
        set(QT_HOST_PATH "${QT_HOST_PATH}" CACHE PATH "" FORCE)
    endif ()

    set(Qt6_DIR "${QT_INSTALL_DIR}/lib/cmake/Qt6" CACHE PATH "" FORCE)
    list(PREPEND CMAKE_PREFIX_PATH "${QT_INSTALL_DIR}")
    find_package(Qt6 REQUIRED COMPONENTS Core Gui Widgets Svg)
    set(USE_STATIC_QT ON)
endmacro()

if (USE_SYSTEM_QT6 STREQUAL "ON")
    find_package(Qt6 REQUIRED COMPONENTS Core Gui Widgets Svg)
elseif (USE_SYSTEM_QT6 STREQUAL "OFF")
    dme_use_bundled_qt6()
else ()
    find_package(Qt6 QUIET COMPONENTS Core Gui Widgets Svg)
    if (NOT Qt6_FOUND)
        dme_use_bundled_qt6()
    endif ()
endif ()

message(STATUS "Using Qt ${Qt6_VERSION}")

set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)

IF(WIN32)
SET(GUI_TYPE WIN32)
ENDIF(WIN32)

if (UNIX)
    add_compile_options(
        -Wall
        -Wextra

        -Wconversion
        -Wsuggest-override

        -Werror
    )
endif ()

if (CMAKE_CXX_COMPILER_ID MATCHES "Clang" OR CMAKE_CXX_COMPILER_ID MATCHES "AppleClang")
    add_compile_options(
        -Wno-sign-conversion  # FIXME(CA): Too verbose at the moment, but worth fixing
    )
endif ()

if (CMAKE_CXX_COMPILER_ID MATCHES "MSVC")
    add_compile_options(
        -W4
    )
endif ()

add_executable(dolphin-memory-engine ${GUI_TYPE} ${SRCS})

target_link_libraries(dolphin-memory-engine Qt6::Widgets)
target_link_libraries(dolphin-memory-engine Qt6::Gui)
target_link_libraries(dolphin-memory-engine Qt6::Core)
target_link_libraries(dolphin-memory-engine Qt6::Svg)

if(WIN32)
    set_target_properties(dolphin-memory-engine PROPERTIES OUTPUT_NAME DolphinMemoryEngine)
    if (NOT USE_STATIC_QT)
        # Shared system Qt: copy the DLLs and plugins next to the executable
        get_target_property(QT_MOC_LOCATION Qt6::moc IMPORTED_LOCATION)
        get_filename_component(QT_BIN_DIR "${QT_MOC_LOCATION}" DIRECTORY)
        find_program(WINDEPLOYQT_EXE windeployqt HINTS "${QT_BIN_DIR}")
        if (NOT WINDEPLOYQT_EXE)
            message(FATAL_ERROR "windeployqt not found in ${QT_BIN_DIR}")
        endif ()
        add_custom_command(TARGET dolphin-memory-engine POST_BUILD
            COMMAND "${WINDEPLOYQT_EXE}"
                $<IF:$<CONFIG:Debug>,--debug,--release>
                --no-translations
                --no-compiler-runtime
                --no-system-d3d-compiler
                --no-opengl-sw
                "$<TARGET_FILE:dolphin-memory-engine>"
        )
    endif ()
endif(WIN32)

if(APPLE)
    set_target_properties(dolphin-memory-engine PROPERTIES
        MACOSX_BUNDLE TRUE
        MACOSX_BUNDLE_BUNDLE_NAME "Dolphin Memory Engine"
        MACOSX_BUNDLE_GUI_IDENTIFIER "com.aldelaro5.dolphin-memory-engine"
    )

    set(MACOSX_BUNDLE_ICON_FILE "logo.icns")
    set(app_icon_macos "Resources/logo.icns")
    set_source_files_properties(${app_icon_macos} PROPERTIES
           MACOSX_PACKAGE_LOCATION "Resources")
    configure_file(${app_icon_macos} ${CMAKE_BINARY_DIR}/dolphin-memory-engine.app/Contents/Resources/${MACOSX_BUNDLE_ICON_FILE} COPYONLY)
endif(APPLE)