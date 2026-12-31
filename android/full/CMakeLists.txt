cmake_minimum_required(VERSION 3.22)
project(PocketTama LANGUAGES C CXX)
find_package(Qt6 REQUIRED COMPONENTS Quick Multimedia Svg Xml)
qt_standard_project_setup()
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_AUTORCC ON)
get_filename_component(ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../.." ABSOLUTE)
file(GLOB GP "${ROOT}/backends/digicolr/unsp*.cpp")
file(GLOB PORT "${CMAKE_BINARY_DIR}/src/*.cpp" "${CMAKE_BINARY_DIR}/src/*.h")
set(CORE cpu device disasm lcd link mem nfcpeer periph pn512 savepath state)
list(TRANSFORM CORE PREPEND "${ROOT}/vendor/core/")
list(TRANSFORM CORE APPEND ".c")
qt_add_big_resources(ART ${ROOT}/qml-local-artwork.qrc)
qt_add_executable(PocketTama ${PORT} bridge.cpp bridge.h camera.cpp album.cpp
 ${CORE} ${GP} ${ROOT}/backends/digicolr/gpce4.cpp
 ${ROOT}/vendor/connection-v3/v3cpu.c ${ROOT}/src/p1core.c ${ROOT}/src/session.c
 ${ROOT}/vendor/dlc/dlc.c ${ROOT}/vendor/dlc/dlc_names_4u.c
 ${ROOT}/vendor/miniz/miniz.c ${ROOT}/vendor/miniz/miniz_zip.c ${ROOT}/vendor/miniz/miniz_tinfl.c ${ROOT}/vendor/miniz/miniz_tdef.c
 ${CMAKE_BINARY_DIR}/qml.qrc ${ART})
target_include_directories(PocketTama PRIVATE . ${CMAKE_BINARY_DIR}/src ${ROOT}/src ${ROOT}/vendor/core ${ROOT}/vendor/dlc ${ROOT}/backends/digicolr)
target_compile_definitions(PocketTama PRIVATE LINK_LEAD_US=1500 MINIZ_NO_ARCHIVE_WRITING_APIS MINIZ_NO_ZLIB_COMPATIBLE_NAMES)
target_compile_options(PocketTama PRIVATE -fno-strict-aliasing -ffp-contract=off)
target_link_options(PocketTama PRIVATE "-Wl,-z,max-page-size=16384")
target_link_libraries(PocketTama PRIVATE Qt6::Quick Qt6::Multimedia Qt6::Svg Qt6::Xml m)
set_target_properties(PocketTama PROPERTIES QT_ANDROID_PACKAGE_SOURCE_DIR "${CMAKE_BINARY_DIR}/package" QT_ANDROID_PACKAGE_NAME org.ready500.pockettama QT_ANDROID_MIN_SDK_VERSION 28 QT_ANDROID_TARGET_SDK_VERSION 36 QT_QML_IMPORT_PATH "${CMAKE_BINARY_DIR}/qml" QT_QML_ROOT_PATH "${CMAKE_BINARY_DIR}/qml")
