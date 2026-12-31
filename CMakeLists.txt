cmake_minimum_required(VERSION 3.16)
project(IndustrialDefectInspection VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
option(INSPECTION_SQLITE "默认使用本地 SQLite 文件，关闭时默认 MySQL" OFF)
option(BUILD_GUI "构建 Qt 图形界面" ON)
option(BUILD_SIMULATOR "构建 Qt Core 虚拟产线和压测程序" ${BUILD_GUI})
option(BUILD_SERVICES "构建 Qt SQL 数据访问层和业务层" ${BUILD_GUI})

# 在 Qt Creator 的 CMake 参数或命令行传入 -D变量名=路径。使用正斜杠。
# 例如 D:/Qt/5.12.11/msvc2017_64、D:/opencv/build/x64/vc16/lib、
# D:/sdk/onnxruntime-win-x64-1.23.2。留空时使用工具链和系统默认搜索路径。
set(QT_ROOT "" CACHE PATH "Qt 5.12.11 套件根目录（含 lib/cmake/Qt5）")
set(OpenCV_DIR "" CACHE PATH "包含 OpenCVConfig.cmake 的目录")
set(ONNXRUNTIME_ROOT "" CACHE PATH "ONNX Runtime 解压目录（含 include 和 lib）")
if(QT_ROOT)
    list(PREPEND CMAKE_PREFIX_PATH "${QT_ROOT}")
endif()

if(BUILD_GUI)
    find_package(Qt5 5.12 COMPONENTS Widgets Charts Sql REQUIRED)
    find_package(Qt5 5.12 COMPONENTS Concurrent REQUIRED)
    if(NOT BUILD_SERVICES OR NOT BUILD_SIMULATOR)
        message(FATAL_ERROR "BUILD_GUI requires BUILD_SERVICES=ON and BUILD_SIMULATOR=ON")
    endif()
endif()
if(BUILD_SIMULATOR)
    find_package(Qt5 5.12 REQUIRED COMPONENTS Core)
endif()
find_package(OpenCV 4 REQUIRED COMPONENTS core imgproc imgcodecs dnn videoio)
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

# 仅构建核心库和单图程序时同时关闭 BUILD_GUI、BUILD_SIMULATOR，无需安装 Qt。
add_library(defect_detector STATIC src/core/DefectDetector.h src/core/DefectDetector.cpp)
target_include_directories(defect_detector PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/src" ${OpenCV_INCLUDE_DIRS})
target_link_libraries(defect_detector PUBLIC ${OpenCV_LIBS} PRIVATE ONNXRuntime::Runtime)
add_executable(main_test tests/main_test.cpp)
target_link_libraries(main_test PRIVATE defect_detector)

if(BUILD_SERVICES)
    find_package(Qt5 5.12 REQUIRED COMPONENTS Core Sql)
    add_library(inspection_services STATIC
        src/model/BusinessTypes.h src/core/ModuleServices.h
        src/core/MonitorServices.cpp src/dao/MonitorDao.cpp src/dao/MonitorDao.h
        sql/schema_sqlite.qrc
        src/core/Password.cpp src/core/Password.h
        src/core/UserService.cpp src/core/UserService.h
        src/core/TaskThresholds.cpp src/dao/TaskDao.cpp src/dao/TaskDao.h
        src/core/DefectService.cpp src/core/DefectService.h
        src/dao/DBManager.cpp src/dao/DBManager.h
        src/dao/UserDao.cpp src/dao/UserDao.h
        src/dao/DefectDao.cpp src/dao/DefectDao.h
        src/dao/AlertDao.cpp src/dao/AlertDao.h
        src/dao/LogDao.cpp src/dao/LogDao.h src/dao/ModuleSql.h)
    set_target_properties(inspection_services PROPERTIES AUTORCC ON)
    if(INSPECTION_SQLITE)
        target_compile_definitions(inspection_services PUBLIC INSPECTION_SQLITE)
    endif()
    target_link_libraries(inspection_services PUBLIC Qt5::Core Qt5::Sql defect_detector)
    if(WIN32)
        target_link_libraries(inspection_services PRIVATE bcrypt)
    else()
        find_package(OpenSSL REQUIRED)
        target_link_libraries(inspection_services PRIVATE OpenSSL::Crypto)
    endif()
endif()

if(BUILD_SIMULATOR)
    add_library(virtual_line STATIC
        src/simulator/VirtualLineSimulator.h src/simulator/VirtualLineSimulator.cpp
        src/simulator/BenchmarkPlan.cpp src/simulator/FrameQueue.h
        src/simulator/BenchmarkReport.h src/simulator/BenchmarkReport.cpp)
    target_link_libraries(virtual_line PUBLIC Qt5::Core defect_detector)
    add_executable(line_benchmark src/simulator/main_benchmark.cpp)
    target_link_libraries(line_benchmark PRIVATE virtual_line)
    add_executable(predict_neu tools/predict_neu.cpp)
    target_link_libraries(predict_neu PRIVATE virtual_line)
endif()

if(BUILD_GUI)
    add_library(desktop_ui STATIC
        src/ui/UiKit.cpp src/ui/ui_assets.qrc
        src/ui/LoginDialog.cpp src/ui/MainWindow.cpp
        src/ui/SamplePart.cpp src/ui/LivePage.cpp src/ui/StatsPage.cpp
        src/ui/SimulatePage.cpp src/ui/DefectPage.cpp
        src/ui/TaskPage.cpp src/ui/SystemPage.cpp
        src/core/LiveInspection.cpp)
    set_target_properties(desktop_ui PROPERTIES AUTORCC ON)
    target_link_libraries(desktop_ui PUBLIC inspection_services virtual_line Qt5::Widgets Qt5::Charts Qt5::Concurrent)
    add_custom_command(TARGET desktop_ui POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:desktop_ui>/models"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/inspection_sample.onnx"
            "$<TARGET_FILE_DIR:desktop_ui>/models/inspection_sample.onnx"
        VERBATIM)
    add_executable(DefectInspection WIN32 src/main.cpp)
    target_link_libraries(DefectInspection PRIVATE desktop_ui ONNXRuntime::Runtime)
endif()

if(WIN32)
    get_filename_component(_ort_libdir "${ONNXRUNTIME_LIBRARY}" DIRECTORY)
    find_file(ONNXRUNTIME_DLL NAMES onnxruntime.dll
        HINTS "${_ort_libdir}" "${_ort_libdir}/../bin"
              "${ONNXRUNTIME_ROOT}/lib" "${ONNXRUNTIME_ROOT}/bin")
    if(ONNXRUNTIME_DLL)
        # 同一配置的程序共用输出目录，依赖库构建后只复制一次 DLL。
        add_custom_command(TARGET defect_detector POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "${ONNXRUNTIME_DLL}" "$<TARGET_FILE_DIR:defect_detector>"
            VERBATIM)
    else()
        message(WARNING "Set ONNXRUNTIME_DLL or put onnxruntime.dll on PATH before running.")
    endif()
endif()

include(CTest)
if(BUILD_TESTING)
    if(BUILD_SERVICES)
        find_package(Qt5 5.12 REQUIRED COMPONENTS Test)
    endif()
    if(BUILD_GUI)
        add_test(NAME dependencies COMMAND DefectInspection --check-dependencies)
        add_executable(test_ui tests/test_ui.cpp)
        target_link_libraries(test_ui PRIVATE desktop_ui)
        add_test(NAME desktop COMMAND test_ui)
        add_executable(qtest_integration tests/qtest_integration.cpp)
        set_target_properties(qtest_integration PROPERTIES AUTOMOC ON)
        target_link_libraries(qtest_integration PRIVATE desktop_ui Qt5::Test)
        add_test(NAME qtest_integration COMMAND qtest_integration -v2)
        set_tests_properties(dependencies desktop qtest_integration
            PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 90)
    endif()
    add_executable(test_detector tests/test_detector.cpp)
    target_link_libraries(test_detector PRIVATE defect_detector)
    set(fixtures "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures")
    if(BUILD_SERVICES)
        foreach(test IN ITEMS test_service_units test_services_mysql test_sqlite)
            add_executable(${test} tests/${test}.cpp)
            target_link_libraries(${test} PRIVATE inspection_services)
            add_test(NAME ${test} COMMAND ${test})
        endforeach()
        add_executable(qtest_units tests/qtest_units.cpp)
        set_target_properties(qtest_units PROPERTIES AUTOMOC ON)
        target_link_libraries(qtest_units PRIVATE inspection_services Qt5::Test)
        add_test(NAME qtest_units COMMAND qtest_units -v2)
        set_tests_properties(test_services_mysql PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 150)
    endif()
    if(BUILD_SIMULATOR)
        add_executable(test_simulator tests/test_simulator.cpp)
        target_link_libraries(test_simulator PRIVATE virtual_line)
        add_test(NAME simulator COMMAND test_simulator "${fixtures}")
        set_tests_properties(simulator PROPERTIES TIMEOUT 45)
    endif()
    add_test(NAME detector COMMAND test_detector "${fixtures}")
    set_tests_properties(detector PROPERTIES FIXTURES_SETUP input_image)
    add_test(NAME single_image COMMAND main_test "${fixtures}/v8.onnx" fixture.png marked.png scratch dent)
    set_tests_properties(single_image PROPERTIES FIXTURES_REQUIRED input_image PASS_REGULAR_EXPRESSION "detections=3")
endif()

foreach(target IN ITEMS defect_detector main_test test_detector DefectInspection
                        virtual_line line_benchmark test_simulator predict_neu
                        inspection_services test_service_units test_services_mysql test_sqlite
                        desktop_ui test_ui qtest_units qtest_integration)
    if(TARGET ${target})
        if(MSVC)
            target_compile_options(${target} PRIVATE /utf-8 /W4)
        else()
            target_compile_options(${target} PRIVATE -Wall -Wextra)
        endif()
    endif()
endforeach()
