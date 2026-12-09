set(APP_BIN_INSTALL_DIR ${CMAKE_INSTALL_PREFIX}/bin/)
set(BIN_NAME ${CMAKE_PROJECT_NAME})

set(CMAKE_INCLUDE_CURRENT_DIR ON)

set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
set(CMAKE_AUTOUIC ON)

if (CMAKE_BUILD_TYPE STREQUAL "Debug")
    add_definitions(-DQT_QML_DEBUG_NO_WARNING)
endif()

# using for linglnog
add_definitions(-DINSTALL_LIB_PATH="${CMAKE_INSTALL_LIBDIR}")

list(APPEND RESOURCES ${CMAKE_PROJECT_NAME}.qrc deepin-voice-note-web.qrc deepin-voice-note-tiptap.qrc webkit/wpe.qrc)

# 检测架构并选择对应的 Qt 版本
if(CMAKE_SYSTEM_PROCESSOR MATCHES "mips.*")
    message(STATUS "Building for MIPS architecture, using Qt5")
    add_definitions(-DUSE_QT5)
    find_package(Qt5 5.15 REQUIRED COMPONENTS Core Widgets Quick DBus Sql WebEngine WebEngineWidgets Multimedia)
    find_package(Dtk COMPONENTS Core Widget Gui REQUIRED)
else()
    message(STATUS "Building for Non-MIPS architecture, using Qt6")
    find_package(Qt6 6.6 REQUIRED COMPONENTS Core Widgets Quick DBus Sql WebChannel Multimedia)
    find_package(Dtk6 COMPONENTS Core Widget Gui REQUIRED)
endif()

find_package(PkgConfig REQUIRED)
pkg_check_modules(LIBXML2 REQUIRED libxml-2.0)

# WPE WebKit：QML 侧 WPEQtView + C++ 侧传输桥（详见 src/webkit/）
pkg_check_modules(WPE_DEPS REQUIRED IMPORTED_TARGET gobject-2.0 libsoup-3.0 wpe-1.0 wpe-webkit-2.0)
set(QTWPE_PLUGIN_DIR "/usr/lib/${CMAKE_LIBRARY_ARCHITECTURE}/qt6/qml/org/wpewebkit/qtwpe"
    CACHE PATH "path to qtwpe QML plugin directory")
find_library(QTWPE_LIBRARY NAMES qtwpe PATHS ${QTWPE_PLUGIN_DIR} NO_DEFAULT_PATH)
if(NOT QTWPE_LIBRARY)
    message(FATAL_ERROR "libqtwpe.so not found in ${QTWPE_PLUGIN_DIR} (install libqtwpe0)")
endif()

# 保证 src 目录下头文件全局可见
include_directories(src)
include_directories(./dbusservice)
include_directories(./gui)
include_directories(./common)
include_directories(./importolddata/tiptapmigration)
include_directories(./importolddata/dbmigration)
include_directories(./db)
include_directories(./handler)
include_directories(./webkit)
include_directories(./search)
include_directories(./audio)
include_directories(${LIBXML2_INCLUDE_DIRS})

aux_source_directory(./ ALLSOURCE)
aux_source_directory(./dbusservice ALLSOURCE)
aux_source_directory(./dbus ALLSOURCE)
aux_source_directory(./common ALLSOURCE)
aux_source_directory(./importolddata/tiptapmigration ALLSOURCE)
aux_source_directory(./importolddata/dbmigration ALLSOURCE)
aux_source_directory(./db ALLSOURCE)
aux_source_directory(./gui ALLSOURCE)
aux_source_directory(./task ALLSOURCE)
aux_source_directory(./handler ALLSOURCE)
aux_source_directory(./search ALLSOURCE)
aux_source_directory(./audio ALLSOURCE)
aux_source_directory(./webkit ALLSOURCE)

add_executable(${BIN_NAME} ${ALLSOURCE} ${RESOURCES})
set_property(TARGET ${BIN_NAME} APPEND PROPERTY BUILD_RPATH "${QTWPE_PLUGIN_DIR}")
set_property(TARGET ${BIN_NAME} APPEND PROPERTY INSTALL_RPATH "${QTWPE_PLUGIN_DIR}")

# 根据架构链接不同的 Qt 库
if(CMAKE_SYSTEM_PROCESSOR MATCHES "mips.*")
    target_link_libraries(${BIN_NAME} PRIVATE
        Qt5::Core
        Qt5::Widgets
        Qt5::Quick
        Qt5::DBus
        Qt5::Sql
        Qt5::WebEngine
        Qt5::WebEngineWidgets
        Qt5::Multimedia
        Dtk::Core
        Dtk::Gui
        Dtk::Widget
    )
else()
    target_link_libraries(${BIN_NAME} PRIVATE
        Qt6::Core
        Qt6::Widgets
        Qt6::Quick
        Qt6::DBus
        Qt6::Sql
        Qt6::WebChannel
        Qt6::Multimedia
        PkgConfig::WPE_DEPS
        ${QTWPE_LIBRARY}
        Dtk6::Core
        Dtk6::Gui
        Dtk6::Widget
    )
endif()

if(SUPPROT_DMR)
    add_definitions(-DMPV_PLAYENGINE)

    message("-- Build with libdmr")
else()
    pkg_check_modules(LIBVLC REQUIRED libvlc)
    include_directories(${LIBVLC_INCLUDE_DIRS})
    target_link_libraries(${BIN_NAME} PRIVATE ${LIBVLC_LIBRARIES})

    message("-- Build with libvlc, found:" ${LIBVLC_FOUND})
endif()
pkg_check_modules(GSTREAMER REQUIRED gstreamer-1.0)
include_directories(${GSTREAMER_INCLUDE_DIRS})
target_link_libraries(${BIN_NAME} PRIVATE ${GSTREAMER_LIBRARIES})
target_link_libraries(${BIN_NAME} PRIVATE ${LIBXML2_LIBRARIES})

# Add install rule
install(TARGETS ${BIN_NAME} DESTINATION ${APP_BIN_INSTALL_DIR})

# 安装 DConfig 配置文件（调试模式动态日志规则），参考 deepin-reader
set(DCONFIG_APPID org.deepin.voice-note)
file(GLOB DCONFIG_FILES "${CMAKE_SOURCE_DIR}/assets/configs/*.json")
if(CMAKE_SYSTEM_PROCESSOR MATCHES "mips.*")
    # MIPS/Qt5(DTK5) 环境：dtk_add_config_meta_files 由 Dtk6DConfig 提供，这里直接 install
    install(FILES ${DCONFIG_FILES}
        DESTINATION ${CMAKE_INSTALL_PREFIX}/share/dsg/configs/${DCONFIG_APPID})
else()
    dtk_add_config_meta_files(APPID ${DCONFIG_APPID} FILES ${DCONFIG_FILES})
endif()
