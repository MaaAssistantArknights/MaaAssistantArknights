file(GLOB_RECURSE maa_src *.h *.hpp *.cpp)

# Exclude the platform-specific OCR implementation that is not needed on this target
if(ANDROID)
    list(FILTER maa_src EXCLUDE REGEX "OcrPack\\.cpp$")
else()
    list(FILTER maa_src EXCLUDE REGEX "OcrPackNcnn\\.cpp$")
endif()

set(ARPS_NATIVE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/Controller/ArpsNative")

if(WITH_MAC_SCK)
    if(APPLE)
        list(APPEND maa_src Controller/MacSCKHelper.mm)
    else()
        message(WARNING "MacSCK is only supported on Apple platforms, ignoring")
        set(WITH_MAC_SCK OFF)
    endif()
endif()

add_library(MaaCore SHARED ${maa_src})

if(WITH_EMULATOR_EXTRAS)
    if(EXISTS ${PROJECT_SOURCE_DIR}/3rdparty/EmulatorExtras/Mumu)
        target_include_directories(MaaCore PUBLIC ${PROJECT_SOURCE_DIR}/3rdparty/EmulatorExtras)
    else()
        message(WARNING "EmulatorExtras not found, please run `git submodule update --init 3rdparty/EmulatorExtras`")
        set(WITH_EMULATOR_EXTRAS OFF)
    endif()
endif()

target_compile_definitions(MaaCore PRIVATE ASST_WITH_EMULATOR_EXTRAS=$<BOOL:${WITH_EMULATOR_EXTRAS}>)
target_compile_definitions(MaaCore PUBLIC ASST_WITH_EXTRA_CALLERS=$<BOOL:${WITH_EXTRA_CALLERS}>)
target_compile_definitions(MaaCore PRIVATE ASST_WITH_MAC_SCK=$<BOOL:${WITH_MAC_SCK}>)

target_include_directories(MaaCore PUBLIC ${PROJECT_SOURCE_DIR}/include PRIVATE
                           .
                           "${ARPS_NATIVE_DIR}/include")
set_property(SOURCE "${ARPS_NATIVE_DIR}/src/receiver.cpp" APPEND PROPERTY
             INCLUDE_DIRECTORIES "${PROJECT_SOURCE_DIR}/3rdparty/lz4")
add_dependencies(MaaCore MaaUtils)
if(ANDROID)
    find_package(ncnn REQUIRED)
    find_package(polyclipping CONFIG REQUIRED)
    target_link_libraries(MaaCore
        HeaderOnlyLibraries MaaUtils ${OpenCV_LIBS}
        MaaBackendApi
        ncnn
        polyclipping::polyclipping
        ONNXRuntime::ONNXRuntime ZLIB::ZLIB Boost::system)
    set_property(TARGET MaaCore PROPERTY NO_SYSTEM_FROM_IMPORTED TRUE)
    target_compile_options(MaaCore PRIVATE -Wno-c11-extensions)
else()
    target_link_libraries(MaaCore
        HeaderOnlyLibraries MaaUtils ${OpenCV_LIBS}
        MaaBackendApi
        fastdeploy_ppocr ONNXRuntime::ONNXRuntime ZLIB::ZLIB Boost::system)
endif()
target_sources(MaaCore PRIVATE "${PROJECT_SOURCE_DIR}/3rdparty/lz4/lz4.c")

if(WIN32)
    target_link_libraries(MaaCore ws2_32 dxgi)
endif()

if(WIN32 OR APPLE)
    # ORT 的 WebGPU EP 在 deviceId > 0 时要求调用方自带 Dawn 的 instance/device，MaaDeps 里带了 Dawn；
    # 缺失时只是不能选 WebGPU 后端，不影响其它后端
    find_package(Dawn CONFIG QUIET)
    if(TARGET dawn::webgpu_dawn)
        target_link_libraries(MaaCore dawn::webgpu_dawn)
        target_compile_definitions(MaaCore PRIVATE ASST_WITH_WEBGPU=1)
    else()
        message(WARNING "Dawn not found, the WebGPU inference backend will be unavailable")
    endif()
endif()

# Intel OpenVINO runtime lives in the standalone MaaOpenVino plugin under
# extensions/openvino so base MaaCore stays independent of OpenVINO DLLs.

if(LINUX)
    target_link_libraries(MaaCore pthread dl)
endif()

if(APPLE AND WITH_MAC_SCK)
    target_link_libraries(MaaCore "-framework Accelerate"
                                  "-framework Foundation"
                                  "-framework CoreGraphics"
                                  "-framework CoreMedia"
                                  "-framework CoreVideo"
                                  "-framework ScreenCaptureKit")
endif()

if(MSVC)
    set_target_properties(MaaCore PROPERTIES VS_DEBUGGER_VISUALIZER "${CMAKE_CURRENT_SOURCE_DIR}/meojson.natvis")
endif()

if(ANDROID)
    # Logger.hpp 直接调用 __android_log_*，需显式链接 liblog；
    # dl 由 ncnn 的 INTERFACE_LINK_LIBRARIES 传递，无需显式添加
    target_link_libraries(MaaCore log)
endif()

file(GLOB_RECURSE MaaCore_PUBLIC_HEADERS ${PROJECT_SOURCE_DIR}/include/*.h)
target_sources(MaaCore PUBLIC ${MaaCore_PUBLIC_HEADERS})
set_target_properties(MaaCore PROPERTIES PUBLIC_HEADER "${MaaCore_PUBLIC_HEADERS}")

source_group(TREE ${CMAKE_CURRENT_SOURCE_DIR} FILES ${maa_src})

# 收集resource/tasks目录下的所有文件作为资源
file(GLOB_RECURSE TASKS_RESOURCE_FILES
    "${PROJECT_SOURCE_DIR}/resource/tasks/*"
)
file(GLOB_RECURSE GLOBAL_TASKS_RESOURCE_FILES
    "${PROJECT_SOURCE_DIR}/resource/global/*/resource/tasks/*"
)

# 将资源文件添加到MaaCore目标，但不参与编译
target_sources(MaaCore PRIVATE ${TASKS_RESOURCE_FILES})
target_sources(MaaCore PRIVATE ${GLOBAL_TASKS_RESOURCE_FILES})

# 使用source_group创建正确的文件夹结构
source_group(TREE "${PROJECT_SOURCE_DIR}/resource/tasks"
    PREFIX "Resource Files/tasks/CN"
    FILES ${TASKS_RESOURCE_FILES}
)

# 为GLOBAL_TASKS_RESOURCE_FILES创建特殊的文件夹结构
foreach(GLOBAL_FILE ${GLOBAL_TASKS_RESOURCE_FILES})
    # 从完整路径中提取A部分：${PROJECT_SOURCE_DIR}/resource/global/A/resource/tasks/xxx
    string(REGEX REPLACE "${PROJECT_SOURCE_DIR}/resource/global/([^/]+)/resource/tasks/.*" "\\1" FOLDER_NAME "${GLOBAL_FILE}")

    # 获取相对于resource/tasks的文件路径部分
    string(REGEX REPLACE "${PROJECT_SOURCE_DIR}/resource/global/[^/]+/resource/tasks/(.*)" "\\1" REL_FILE_PATH "${GLOBAL_FILE}")

    # 获取文件的目录部分
    get_filename_component(FILE_DIR "${REL_FILE_PATH}" DIRECTORY)

    # 构建VS中的显示路径
    if(FILE_DIR)
        set(VS_GROUP "Resource Files/tasks/${FOLDER_NAME}/${FILE_DIR}")
    else()
        set(VS_GROUP "Resource Files/tasks/${FOLDER_NAME}")
    endif()

    # 设置单个文件的source_group
    source_group("${VS_GROUP}" FILES "${GLOBAL_FILE}")
endforeach()

if(WIN32)
    # 注意：相比VS版本缺少了 -D_CONSOLE -D_WINDLL 两项
    target_compile_definitions(MaaCore PRIVATE ASST_DLL_EXPORTS _UNICODE UNICODE)
endif()

if(APPLE)
    set_target_properties(MaaCore PROPERTIES INSTALL_RPATH "@loader_path/")
    set_target_properties(MaaCore PROPERTIES BUILD_WITH_INSTALL_RPATH TRUE)
    set_target_properties(MaaUtils PROPERTIES BUILD_WITH_INSTALL_RPATH TRUE)
elseif(UNIX)
    set_target_properties(MaaCore PROPERTIES INSTALL_RPATH "$ORIGIN/")
endif()

maadeps_install(.)
install(TARGETS MaaUtils ${MaaCore_install_flatten_args})
install(TARGETS MaaCore ${MaaCore_install_flatten_args})

# The bundled MaaDeps runtime carries a full OpenVINO/TBB set next to MaaCore.
# The split distribution keeps those binaries inside extensions/openvino instead,
# so strip them from the main install root. Subdirectories are untouched, which
# keeps a locally installed extensions/openvino intact.
file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/purge_openvino_runtime.cmake" "
file(GLOB _maa_ov_runtime_files
    \"\${CMAKE_INSTALL_PREFIX}/openvino*.dll\"
    \"\${CMAKE_INSTALL_PREFIX}/onnxruntime_providers_openvino*.dll\"
    \"\${CMAKE_INSTALL_PREFIX}/tbb*.dll\"
    \"\${CMAKE_INSTALL_PREFIX}/msvc-debug/openvino*.dll\"
    \"\${CMAKE_INSTALL_PREFIX}/msvc-debug/onnxruntime_providers_openvino*.dll\"
    \"\${CMAKE_INSTALL_PREFIX}/msvc-debug/tbb*.dll\"
    \"\${CMAKE_INSTALL_PREFIX}/libopenvino*.so*\"
    \"\${CMAKE_INSTALL_PREFIX}/libonnxruntime_providers_openvino*.so*\"
    \"\${CMAKE_INSTALL_PREFIX}/libtbb*.so*\"
)
if(_maa_ov_runtime_files)
    message(STATUS \"Removing OpenVINO/TBB runtime from the main install: \${_maa_ov_runtime_files}\")
    file(REMOVE \${_maa_ov_runtime_files})
endif()
")
install(SCRIPT "${CMAKE_CURRENT_BINARY_DIR}/purge_openvino_runtime.cmake")

if(WIN32)
    add_custom_command(
        TARGET MaaCore
        POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_directory_if_different
        "${MAADEPS_DIR}/runtime/${MAADEPS_TRIPLET}/$<$<CONFIG:Debug>:msvc-debug/>"
        $<TARGET_FILE_DIR:MaaCore>
        COMMAND_EXPAND_LISTS)
endif()

if(ANDROID)
    if(CMAKE_STRIP)
        add_custom_command(
            TARGET MaaCore
            POST_BUILD
            COMMAND ${CMAKE_STRIP} --strip-all $<TARGET_FILE:MaaCore>
            COMMENT "Stripping MaaCore for Android")
    else()
        message(WARNING "CMAKE_STRIP not found, Android library will not be stripped")
    endif()
endif()
