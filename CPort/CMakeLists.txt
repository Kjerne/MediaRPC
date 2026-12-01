cmake_minimum_required(VERSION 3.21)

# Version lives in src/version.h (single source of truth, like mediarpc/version.py).
file(READ "${CMAKE_CURRENT_SOURCE_DIR}/src/version.h" _ver_h)
string(REGEX MATCH "MRPC_VERSION_STR \"([0-9]+\\.[0-9]+\\.[0-9]+)\"" _ "${_ver_h}")
set(MRPC_VER "${CMAKE_MATCH_1}")

project(MediaRPC VERSION ${MRPC_VER} LANGUAGES CXX
        DESCRIPTION "MediaRPC - Discord Rich Presence for your media (C++/Qt port)")

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

option(MRPC_DEPLOY "Run windeployqt after building (copies the Qt DLLs next to the exe)" ON)

# Qt location: CMAKE_PREFIX_PATH, or QT_ROOT_DIR from the environment.
if(DEFINED ENV{QT_ROOT_DIR})
    list(APPEND CMAKE_PREFIX_PATH "$ENV{QT_ROOT_DIR}")
endif()

find_package(Qt6 6.5 REQUIRED COMPONENTS Core Gui Widgets Network Sql)
qt_standard_project_setup()

add_compile_definitions(QT_NO_KEYWORDS UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN)

# Every .cpp/.h under src/ is part of the app. A new source (Emby, Plezy, Silage),
# the metadata provider or the updater only drops files into its own folder;
# CONFIGURE_DEPENDS re-globs on the next build. Sources self-register (see
# sources/source.h), so nothing shared has to be edited to add one.
file(GLOB_RECURSE MRPC_SOURCES CONFIGURE_DEPENDS
     "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp"
     "${CMAKE_CURRENT_SOURCE_DIR}/src/*.h")

set(MRPC_IMAGES "${CMAKE_CURRENT_SOURCE_DIR}/../mediarpc/Images")

qt_add_executable(MediaRPC WIN32 ${MRPC_SOURCES} resources/app.rc)
qt_add_resources(MediaRPC "icons"
    PREFIX "/icons"
    BASE "${MRPC_IMAGES}"
    FILES "${MRPC_IMAGES}/MediaRPC_Active.ico" "${MRPC_IMAGES}/MediaRPC_Inactive.ico")

target_include_directories(MediaRPC PRIVATE src)
target_link_libraries(MediaRPC PRIVATE Qt6::Core Qt6::Gui Qt6::Widgets Qt6::Network Qt6::Sql)
# Optional: Emby live session feed over WebSocket. Without the module the Emby
# source falls back to polling /Sessions (sources/emby/sessionfeed.h).
find_package(Qt6 QUIET COMPONENTS WebSockets)
if(TARGET Qt6::WebSockets)
    target_link_libraries(MediaRPC PRIVATE Qt6::WebSockets)
    target_compile_definitions(MediaRPC PRIVATE MRPC_HAVE_WEBSOCKETS=1)
endif()
if(WIN32)
    target_link_libraries(MediaRPC PRIVATE bcrypt wintrust crypt32
        # Netflix Store app source: Windows media controls (C++/WinRT) + UI Automation.
        windowsapp ole32 oleaut32 shell32
        dbghelp)   # crash log stack walk
endif()

if(MSVC)
    target_compile_options(MediaRPC PRIVATE /W4 /permissive- /utf-8 /bigobj)
endif()

if(MRPC_DEPLOY AND WIN32)
    get_target_property(_qmake Qt6::qmake IMPORTED_LOCATION)
    get_filename_component(_qtbin "${_qmake}" DIRECTORY)
    add_custom_command(TARGET MediaRPC POST_BUILD
        # No D3D/DXC shader compilers (dxcompiler.dll + dxil.dll, ~15 MB): the app is
        # plain QtWidgets and never loads them. No software OpenGL either.
        COMMAND "${_qtbin}/windeployqt.exe" --no-translations --no-system-d3d-compiler
                --no-system-dxc-compiler --no-opengl-sw "$<TARGET_FILE:MediaRPC>"
        COMMENT "windeployqt")
endif()
