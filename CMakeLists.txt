cmake_minimum_required(VERSION 3.21)
project(MultiSerialQt VERSION 1.0.0.1 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
find_package(Qt6 6.5 REQUIRED COMPONENTS Widgets SerialPort Network)

add_library(multi_serial_core
    src/core/serialtypes.h
    src/core/language.h src/core/language.cpp
    src/core/frameparser.h src/core/frameparser.cpp
    src/core/serialchannel.h src/core/serialchannel.cpp
    src/core/fielddecoder.h src/core/fielddecoder.cpp
)
target_include_directories(multi_serial_core PUBLIC src)
target_link_libraries(multi_serial_core PUBLIC Qt6::Core Qt6::SerialPort)
if(MSVC)
    target_compile_options(multi_serial_core PUBLIC /utf-8 /W4)
else()
    target_compile_options(multi_serial_core PRIVATE -Wall -Wextra -Wpedantic)
endif()

# Every UI source except main.cpp is built once here; the application and the UI tests link it.
add_library(multi_serial_ui STATIC
    src/mainwindow.h src/mainwindow.cpp src/aboutdialog.cpp
    src/mcp/diagnostics.h src/mcp/diagnostics.cpp
    src/mcp/server.h src/mcp/server.cpp src/mcp/dialog.cpp
    src/portpanel.h src/portpanel.cpp
    src/portpanelview.cpp
    src/ui/language.h src/ui/languagewidgets.cpp
    src/ui/theme.h src/ui/theme.cpp
    src/ui/motion.h src/ui/motion.cpp
    src/ui/portalias.h src/ui/portalias.cpp
    src/ui/quickcommands.h src/ui/quickcommands.cpp
    src/ui/logexport.h src/ui/logexport.cpp
    src/ui/logfilter.h src/ui/logfilter.cpp
    src/ui/textlogstream.h src/ui/textlogstream.cpp
    src/ui/textlogfile.h src/ui/textlogfile.cpp
)
target_link_libraries(multi_serial_ui PUBLIC multi_serial_core Qt6::Widgets Qt6::Network)
target_compile_definitions(multi_serial_ui PRIVATE MULTISERIAL_VERSION="${PROJECT_VERSION}")
if(WIN32)
    target_link_libraries(multi_serial_ui PUBLIC dwmapi)
endif()
# A linker drops resource objects from a static library because nothing refers to them,
# so the compiled .qrc is handed to every consumer as an object file instead.
# qt_add_resources is used because AUTORCC output is not visible to TARGET_OBJECTS
# with the Visual Studio generators.
qt_add_resources(MULTI_SERIAL_UI_QRC src/ui/controls.qrc)
add_library(multi_serial_ui_resources OBJECT ${MULTI_SERIAL_UI_QRC})
set_target_properties(multi_serial_ui_resources PROPERTIES AUTOMOC OFF AUTORCC OFF)
target_link_libraries(multi_serial_ui_resources PRIVATE Qt6::Core)
target_sources(multi_serial_ui INTERFACE $<TARGET_OBJECTS:multi_serial_ui_resources>)

# Keep the notices readable even when only the executable and its DLLs are copied.
set(APP_SOURCE "开发构建。请向分发者索取本次构建的源码。 · Development build. Ask the distributor for the exact sources.")
if(MULTISERIAL_SOURCE_REVISION)
    string(LENGTH "${MULTISERIAL_SOURCE_REVISION}" revision_length)
    if(NOT revision_length EQUAL 40 OR NOT MULTISERIAL_SOURCE_REVISION MATCHES "^[0-9a-f]+$")
        message(FATAL_ERROR "Expected a full Git commit ID")
    endif()
    set(repo "https://github.com/usejuyotemu82-boop/MultiSerial")
    set(APP_SOURCE "[对应源码 · Download source](${repo}/archive/${MULTISERIAL_SOURCE_REVISION}.tar.gz) · [构建说明 · Build instructions](${repo}/blob/${MULTISERIAL_SOURCE_REVISION}/README.md)\n\nGit · ${MULTISERIAL_SOURCE_REVISION}")
endif()
if(Qt6_VERSION VERSION_EQUAL "6.8.3")
    set(QT_SOURCE_NOTE "官方构建使用以下两个未修改的模块。 · The reference build uses these two unmodified modules.")
else()
    set(QT_SOURCE_NOTE "**当前构建与下方 6.8.3 示例不匹配，请另行提供匹配的 Qt 源码。 · This build differs from the 6.8.3 example below. Supply matching Qt sources separately.**")
endif()
configure_file(docs/SOURCES.md.in generated/SOURCES.md @ONLY)
qt_add_resources(multi_serial_ui_resources "source_info"
    PREFIX "/legal" BASE "${CMAKE_CURRENT_BINARY_DIR}/generated"
    FILES "${CMAKE_CURRENT_BINARY_DIR}/generated/SOURCES.md")

qt_add_executable(MultiSerialQt WIN32 src/main.cpp)
target_link_libraries(MultiSerialQt PRIVATE multi_serial_ui)
if(WIN32)
    enable_language(RC)
    set(APP_ICON_FILE "${CMAKE_CURRENT_SOURCE_DIR}/src/ui/assets/app.ico")
    configure_file(src/windows/app.rc.in generated/app.rc @ONLY)
    target_sources(MultiSerialQt PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/generated/app.rc")
endif()

include(CTest)
if(BUILD_TESTING)
    find_package(Qt6 REQUIRED COMPONENTS Test)
    qt_add_executable(coretests tests/coretests.cpp)
    target_link_libraries(coretests PRIVATE multi_serial_core Qt6::Test)
    add_test(NAME serial_core COMMAND coretests)
    qt_add_executable(fielddecodertests tests/fielddecodertests.cpp)
    target_link_libraries(fielddecodertests PRIVATE multi_serial_core Qt6::Test)
    add_test(NAME field_decoder COMMAND fielddecodertests)
    qt_add_executable(uitests tests/uitests.cpp)
    # The test compares the version shown by the application with the project() line above.
    target_compile_definitions(uitests PRIVATE MULTISERIAL_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
    target_link_libraries(uitests PRIVATE multi_serial_ui Qt6::Test)
    add_test(NAME ui_lifecycle COMMAND uitests -platform offscreen)
    qt_add_executable(logexporttests tests/logexporttests.cpp)
    target_link_libraries(logexporttests PRIVATE multi_serial_ui Qt6::Test)
    add_test(NAME log_export COMMAND logexporttests -platform offscreen)
    qt_add_executable(textlogstreamtests tests/textlogstreamtests.cpp)
    target_link_libraries(textlogstreamtests PRIVATE multi_serial_ui Qt6::Test)
    add_test(NAME text_log_stream COMMAND textlogstreamtests)
    qt_add_executable(mcptests tests/mcptests.cpp)
    target_link_libraries(mcptests PRIVATE multi_serial_ui Qt6::Test)
    target_compile_definitions(mcptests PRIVATE MULTISERIAL_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
    add_test(NAME mcp_diagnostics COMMAND mcptests -platform offscreen)
    if(WIN32)
        # Qt no longer ships fonts; the offscreen platform must be pointed at the system font directory.
        file(TO_CMAKE_PATH "$ENV{WINDIR}/Fonts" _ms_font_dir)
        set_tests_properties(ui_lifecycle log_export mcp_diagnostics PROPERTIES ENVIRONMENT "QT_QPA_FONTDIR=${_ms_font_dir}")
    endif()
endif()

install(TARGETS MultiSerialQt RUNTIME DESTINATION .)
install(FILES LICENSE THIRD_PARTY_NOTICES.md "${CMAKE_CURRENT_BINARY_DIR}/generated/SOURCES.md"
    DESTINATION . COMPONENT Notices)
install(DIRECTORY licenses DESTINATION . COMPONENT Notices)
