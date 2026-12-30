cmake_minimum_required(VERSION 3.16)
project(IndustrialDefectInspection VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTOUIC ON)
set(CMAKE_AUTORCC ON)

# 在 Qt Creator 的 CMake 参数或命令行传入 -D变量名=路径。使用正斜杠。
# 例如 D:/Qt/6.8.3/msvc2022_64、D:/opencv/build/x64/vc16/lib、
# D:/sdk/onnxruntime-win-x64-1.23.2。留空时使用工具链和系统默认搜索路径。
set(QT_ROOT "" CACHE PATH "Qt 6 套件根目录（含 lib/cmake/Qt6）")
set(OpenCV_DIR "" CACHE PATH "包含 OpenCVConfig.cmake 的目录")
set(ONNXRUNTIME_ROOT "" CACHE PATH "ONNX Runtime 解压目录（含 include 和 lib）")
if(QT_ROOT)
    list(PREPEND CMAKE_PREFIX_PATH "${QT_ROOT}")
endif()

find_package(Qt6 REQUIRED COMPONENTS Widgets Charts Sql)
find_package(OpenCV 4 REQUIRED COMPONENTS core imgproc imgcodecs dnn)
if(NOT OpenCV_VERSION_MAJOR EQUAL 4)
    message(FATAL_ERROR "This project requires OpenCV 4.x")
endif()

# 兼容官方预编译包和将头文件装入嵌套目录的发行版。
find_path(ONNXRUNTIME_INCLUDE_DIR NAMES onnxruntime_cxx_api.h
    HINTS "${ONNXRUNTIME_ROOT}" ENV ONNXRUNTIME_ROOT
    PATH_SUFFIXES include include/onnxruntime include/onnxruntime/core/session)
find_library(ONNXRUNTIME_LIBRARY NAMES onnxruntime
    HINTS "${ONNXRUNTIME_ROOT}" ENV ONNXRUNTIME_ROOT
    PATH_SUFFIXES lib lib64)
if(NOT ONNXRUNTIME_INCLUDE_DIR OR NOT ONNXRUNTIME_LIBRARY)
    message(FATAL_ERROR "Set ONNXRUNTIME_ROOT or ONNXRUNTIME_INCLUDE_DIR and ONNXRUNTIME_LIBRARY (import library on Windows).")
endif()

# 将外部 SDK 封装为导入目标，避免全局修改头文件与链接搜索路径。
add_library(ONNXRuntime::Runtime UNKNOWN IMPORTED)
set_target_properties(ONNXRuntime::Runtime PROPERTIES
    IMPORTED_LOCATION "${ONNXRUNTIME_LIBRARY}"
    INTERFACE_INCLUDE_DIRECTORIES "${ONNXRUNTIME_INCLUDE_DIR}")

# 后续各层的 .cpp、带 Q_OBJECT 的 .h、.ui 和 .qrc 在此显式登记。
add_executable(DefectInspection WIN32
    src/main.cpp
)
target_include_directories(DefectInspection PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/src" ${OpenCV_INCLUDE_DIRS})
target_link_libraries(DefectInspection PRIVATE
    Qt6::Widgets Qt6::Charts Qt6::Sql ${OpenCV_LIBS} ONNXRuntime::Runtime)

if(MSVC)
    target_compile_options(DefectInspection PRIVATE /utf-8 /W4)
elseif(MINGW)
    target_compile_options(DefectInspection PRIVATE -Wall -Wextra -finput-charset=UTF-8)
endif()

if(WIN32)
    # Windows 链接导入库，运行时需要同一版本的 DLL。
    get_filename_component(_ort_libdir "${ONNXRUNTIME_LIBRARY}" DIRECTORY)
    find_file(ONNXRUNTIME_DLL NAMES onnxruntime.dll
        HINTS "${_ort_libdir}" "${_ort_libdir}/../bin"
              "${ONNXRUNTIME_ROOT}/lib" "${ONNXRUNTIME_ROOT}/bin")
    if(ONNXRUNTIME_DLL)
        add_custom_command(TARGET DefectInspection POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "${ONNXRUNTIME_DLL}" "$<TARGET_FILE_DIR:DefectInspection>"
            VERBATIM)
    else()
        message(WARNING "Set ONNXRUNTIME_DLL or put onnxruntime.dll on PATH before running.")
    endif()
endif()

include(CTest)
if(BUILD_TESTING)
    add_test(NAME dependencies COMMAND DefectInspection --check-dependencies)
    set_tests_properties(dependencies PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
endif()
