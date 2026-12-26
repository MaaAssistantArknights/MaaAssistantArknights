cmake_minimum_required(VERSION 3.28)

project(MAA)

option(BUILD_WPF_GUI "build MaaWpfGui" ${WIN32})
option(BUILD_DEBUG_DEMO "build debug demo" OFF)
option(BUILD_XCFRAMEWORK "build xcframework for macOS app" OFF)
option(BUILD_SMOKE_TEST "build smoke_test" OFF)
option(INSTALL_PYTHON "install python ffi" OFF)
option(INSTALL_RESOURCE "install resource" OFF)
option(INSTALL_FLATTEN "do not use bin lib include directory" ON)
option(WITH_EMULATOR_EXTRAS "build with emulator extras" ${WIN32})
option(WITH_EXTRA_CALLERS "build with extra callers" ${APPLE})
option(WITH_MAC_SCK "build with macOS ScreenCaptureKit" ${APPLE})
option(WITH_HASH_VERSION "generate version from git hash" OFF)
option(BUILD_RESOURCE_UPDATER "build resource updater tool" OFF)

if(INSTALL_FLATTEN)
    set(RPATH_LIBRARY_INSTALL_DIR .)
    set(MaaCore_install_flatten_args RUNTIME DESTINATION . LIBRARY DESTINATION . PUBLIC_HEADER DESTINATION .)
endif()

# Android 端统一使用 ncnn 推理，MaaDeps 的 Android 包不含 fastdeploy 与 onnxruntime
if(ANDROID)
    set(MAAUTILS_FIND_ORT OFF)
endif()

include(src/MaaUtils/MaaUtils.cmake)
list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_LIST_DIR}/cmake/modules")
include(${PROJECT_SOURCE_DIR}/cmake/config.cmake)
include(${PROJECT_SOURCE_DIR}/cmake/utils.cmake)

if(APPLE)
    include(${PROJECT_SOURCE_DIR}/cmake/macos.cmake)
endif()

add_library(HeaderOnlyLibraries INTERFACE)
target_include_directories(HeaderOnlyLibraries INTERFACE 3rdparty/include)

add_subdirectory(src/MaaCore)

if(BUILD_WPF_GUI)
    add_subdirectory(src/MaaUpdater)
    add_subdirectory(src/MaaAppHostStub)

    include_external_msproject(MaaWpfGui ${PROJECT_SOURCE_DIR}/src/MaaWpfGui/MaaWpfGui.csproj)

    add_dependencies(MaaWpfGui MaaCore)
    add_dependencies(MaaWpfGui MAA.Updater)
    if(DEFINED ENV{VSCODE_PID})
        add_custom_target(run-MaaWpfGui
            COMMAND "${CMAKE_BINARY_DIR}/bin/$<CONFIG>/MAA.exe"
            WORKING_DIRECTORY "${CMAKE_BINARY_DIR}/bin/$<CONFIG>"
        )
        add_dependencies(run-MaaWpfGui MaaCore MaaWpfGui)
    endif()
endif()

if (ANDROID)
    add_library(stdc++fs INTERFACE)
    add_compile_options(-Wno-unused-parameter)
    add_compile_options(-ffunction-sections -fdata-sections)
    add_link_options(-Wl,--gc-sections)
endif()

if(INSTALL_PYTHON)
    install(DIRECTORY src/Python DESTINATION .)
endif()

if(INSTALL_RESOURCE)
    if(ANDROID)
        # Android 推理统一用 ncnn，以 resource_android/ 替换全部 onnx 模型
        install(DIRECTORY resource DESTINATION . REGEX "/((det|rec)/inference|onnx/[^/]+)\\.onnx$" EXCLUDE)
        install(DIRECTORY resource_android/ DESTINATION resource)
    else()
        install(DIRECTORY resource DESTINATION .)
    endif()
endif()

if(BUILD_DEBUG_DEMO OR BUILD_SMOKE_TEST)
    add_subdirectory(src/Cpp)
endif()

if(BUILD_RESOURCE_UPDATER)
    add_subdirectory(tools/ResourceUpdater)
endif()
