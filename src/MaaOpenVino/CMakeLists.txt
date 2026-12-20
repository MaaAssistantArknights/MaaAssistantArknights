if(NOT WIN32 AND NOT CMAKE_SYSTEM_NAME STREQUAL "Linux")
    return()
endif()

find_package(OpenVINO CONFIG QUIET COMPONENTS Runtime ONNX)
if(NOT OpenVINO_FOUND)
    message(STATUS "MaaOpenVino: disabled (OpenVINO SDK not found)")
    return()
endif()

# The Linux SDK uses libstdc++, whereas the MaaDeps toolchain uses libc++.
# Only the C ABI crosses this boundary. Build the optional plugin separately
# so no C++ types from the SDK are compiled against the host's standard library.
if(LINUX AND MAADEPS_TRIPLET STREQUAL "maa-x64-linux")
    if(NOT CMAKE_HOST_SYSTEM_NAME STREQUAL "Linux" OR NOT CMAKE_HOST_SYSTEM_PROCESSOR MATCHES "^(x86_64|amd64|AMD64)$")
        message(STATUS "MaaOpenVino: the Linux x64 SDK requires a native x64 build")
        return()
    endif()
    set(_ov_build "${CMAKE_CURRENT_BINARY_DIR}/native/$<CONFIG>")
    add_custom_target(MaaOpenVino
        COMMAND "${CMAKE_COMMAND}" -S "${CMAKE_CURRENT_SOURCE_DIR}/linux" -B "${_ov_build}"
            -G Ninja -DCMAKE_CXX_COMPILER=g++ "-DCMAKE_BUILD_TYPE=$<CONFIG>"
            "-DOpenVINO_DIR=${OpenVINO_DIR}"
            "-DMAA_OV_OUTPUT=$<TARGET_FILE_DIR:MaaCore>/extensions/openvino"
        COMMAND "${CMAKE_COMMAND}" --build "${_ov_build}" --target MaaOpenVino
        VERBATIM
    )
    return()
endif()

add_library(MaaOpenVino SHARED EXCLUDE_FROM_ALL
    MaaOpenVino.cpp
    MaaBackendAdapter.cpp
)

target_compile_features(MaaOpenVino PRIVATE cxx_std_20)
foreach(_ov_target IN ITEMS openvino::runtime openvino::frontend::onnx TBB::tbb TBB::tbbmalloc TBB::tbbmalloc_proxy)
    if(TARGET ${_ov_target})
        set_target_properties(${_ov_target} PROPERTIES MAP_IMPORTED_CONFIG_DEBUG "Release")
        set_target_properties(${_ov_target} PROPERTIES MAP_IMPORTED_CONFIG_RELWITHDEBINFO "Release")
    endif()
endforeach()

target_link_libraries(MaaOpenVino PRIVATE
    MaaBackendApi
    openvino::runtime
    openvino::frontend::onnx
)

if(MSVC)
    # OpenVINO ships a release CRT (/MD) only. The C ABI isolates MaaOpenVino so
    # even Debug MaaCore builds (/MDd) can load the Release extension safely.
    # Strip inherited _DEBUG/MAA_DEBUG definitions here so STL headers match MultiThreadedDLL without D9025 warnings.
    get_directory_property(_maa_ov_dir_defs COMPILE_DEFINITIONS)
    list(FILTER _maa_ov_dir_defs EXCLUDE REGEX "(_DEBUG|MAA_DEBUG)")
    set_directory_properties(PROPERTIES COMPILE_DEFINITIONS "${_maa_ov_dir_defs}")

    set_target_properties(MaaOpenVino PROPERTIES
        MSVC_RUNTIME_LIBRARY "MultiThreadedDLL"
    )
    target_compile_options(MaaOpenVino PRIVATE
        /utf-8
        /W3
    )
    target_compile_definitions(MaaOpenVino PRIVATE
        $<$<CONFIG:Debug>:NDEBUG>
    )
else()
    # Fail during linking if the SDK and the extension disagree on the C++ ABI.
    target_link_options(MaaOpenVino PRIVATE "LINKER:-z,defs")
    set_target_properties(MaaOpenVino PROPERTIES
        INSTALL_RPATH "$ORIGIN"
        BUILD_WITH_INSTALL_RPATH TRUE
        CXX_VISIBILITY_PRESET hidden
        VISIBILITY_INLINES_HIDDEN YES
    )
endif()

if(TARGET MaaCore)
    set(_maa_ov_out_dir "$<TARGET_FILE_DIR:MaaCore>/extensions/openvino")
else()
    set(_maa_ov_out_dir "${MAA_OV_OUTPUT}")
endif()
set_target_properties(MaaOpenVino PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${_maa_ov_out_dir}"
    RUNTIME_OUTPUT_DIRECTORY_DEBUG "${_maa_ov_out_dir}"
    RUNTIME_OUTPUT_DIRECTORY_RELEASE "${_maa_ov_out_dir}"
    RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO "${_maa_ov_out_dir}"
    LIBRARY_OUTPUT_DIRECTORY "${_maa_ov_out_dir}"
    LIBRARY_OUTPUT_DIRECTORY_DEBUG "${_maa_ov_out_dir}"
    LIBRARY_OUTPUT_DIRECTORY_RELEASE "${_maa_ov_out_dir}"
    LIBRARY_OUTPUT_DIRECTORY_RELWITHDEBINFO "${_maa_ov_out_dir}"
)

if(WIN32)
    get_target_property(_ov_runtime_dll openvino::runtime IMPORTED_LOCATION_RELEASE)
    if(NOT _ov_runtime_dll)
        get_target_property(_ov_runtime_dll openvino::runtime IMPORTED_LOCATION_RELWITHDEBINFO)
    endif()
    if(NOT _ov_runtime_dll)
        get_target_property(_ov_runtime_dll openvino::runtime IMPORTED_LOCATION)
    endif()

    if(_ov_runtime_dll)
        get_filename_component(_ov_bin_dir "${_ov_runtime_dll}" DIRECTORY)
        set(_maa_ov_runtime_whitelist
            "openvino.dll"
            "openvino_onnx_frontend.dll"
            "openvino_intel_cpu_plugin.dll"
            "openvino_intel_npu_plugin.dll"
            "openvino_intel_npu_compiler.dll"
            "tbb12.dll"
            "tbbbind_2_5.dll"
        )
        set(_maa_ov_copy_files "")
        foreach(_dll_name IN LISTS _maa_ov_runtime_whitelist)
            if(EXISTS "${_ov_bin_dir}/${_dll_name}")
                list(APPEND _maa_ov_copy_files "${_ov_bin_dir}/${_dll_name}")
            endif()
        endforeach()

        if(_maa_ov_copy_files)
            add_custom_command(
                TARGET MaaOpenVino
                POST_BUILD
                COMMAND ${CMAKE_COMMAND} -E make_directory "${_maa_ov_out_dir}"
                COMMAND ${CMAKE_COMMAND} -E copy_if_different ${_maa_ov_copy_files} "${_maa_ov_out_dir}"
                COMMAND_EXPAND_LISTS
            )
        endif()
    else()
        message(WARNING "OpenVINO runtime DLL location could not be resolved for MaaOpenVino")
    endif()
elseif(UNIX AND NOT APPLE)
    get_target_property(_ov_runtime_so openvino::runtime IMPORTED_LOCATION_RELEASE)
    if(NOT _ov_runtime_so)
        get_target_property(_ov_runtime_so openvino::runtime IMPORTED_LOCATION_RELWITHDEBINFO)
    endif()
    if(NOT _ov_runtime_so)
        get_target_property(_ov_runtime_so openvino::runtime IMPORTED_LOCATION)
    endif()

    if(_ov_runtime_so)
        get_filename_component(_ov_lib_dir "${_ov_runtime_so}" DIRECTORY)
        file(GLOB _maa_ov_copy_files
            "${_ov_lib_dir}/libopenvino.so*"
            "${_ov_lib_dir}/libopenvino_onnx_frontend.so*"
            "${_ov_lib_dir}/libopenvino_intel_cpu_plugin.so*"
            "${_ov_lib_dir}/libopenvino_intel_npu_plugin.so*"
            "${_ov_lib_dir}/libopenvino_intel_npu_compiler.so*"
            "${_ov_lib_dir}/libtbb.so*"
            "${_ov_lib_dir}/libtbbbind*.so*"
        )
        if(_maa_ov_copy_files)
            add_custom_command(
                TARGET MaaOpenVino
                POST_BUILD
                COMMAND ${CMAKE_COMMAND} -E make_directory "${_maa_ov_out_dir}"
                COMMAND ${CMAKE_COMMAND} -E copy_if_different ${_maa_ov_copy_files} "${_maa_ov_out_dir}"
                COMMAND_EXPAND_LISTS
            )
        endif()
    endif()
endif()

# Generate plugins.xml and manifest.json inside extensions/openvino
if(CMAKE_SYSTEM_PROCESSOR MATCHES "(arm64|aarch64|ARM64)")
    set(_maa_ov_arch "arm64")
else()
    set(_maa_ov_arch "x64")
endif()

if(WIN32)
    set(_maa_ov_cpu_plugin "openvino_intel_cpu_plugin.dll")
    set(_maa_ov_npu_plugin "openvino_intel_npu_plugin.dll")
    set(_maa_ov_library "MaaOpenVino.dll")
    set(_maa_ov_preloads
        "tbbbind_2_5.dll"
        "tbb12.dll"
        "openvino.dll"
        "openvino_onnx_frontend.dll"
        "openvino_intel_cpu_plugin.dll"
        "openvino_intel_npu_compiler.dll"
        "openvino_intel_npu_plugin.dll"
    )
    list(JOIN _maa_ov_preloads "\", \"" _maa_ov_preload_json)
    set(_maa_ov_preload_json "\"${_maa_ov_preload_json}\"")
else()
    set(_maa_ov_cpu_plugin "libopenvino_intel_cpu_plugin.so")
    set(_maa_ov_npu_plugin "libopenvino_intel_npu_plugin.so")
    set(_maa_ov_library "libMaaOpenVino.so")
    set(_maa_ov_preload_json "")
endif()

configure_file(
    "${CMAKE_CURRENT_SOURCE_DIR}/plugins.xml.in"
    "${CMAKE_CURRENT_BINARY_DIR}/plugins.xml"
    @ONLY
)
configure_file(
    "${CMAKE_CURRENT_SOURCE_DIR}/manifest.json.in"
    "${CMAKE_CURRENT_BINARY_DIR}/manifest.json"
    @ONLY
)

add_custom_command(
    TARGET MaaOpenVino
    POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E make_directory "${_maa_ov_out_dir}"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_CURRENT_BINARY_DIR}/plugins.xml"
        "${CMAKE_CURRENT_BINARY_DIR}/manifest.json"
        "${_maa_ov_out_dir}"
)

file(
    GLOB _ov_license_files
    LIST_DIRECTORIES false
    "${OpenVINO_DIR}/../licensing/*"
    "${OpenVINO_DIR}/../docs/licensing/*"
    "${OpenVINO_DIR}/../*.dist-info/licenses/LICENSE"
    "${OpenVINO_DIR}/../*.dist-info/licenses/licensing/*"
    "${OpenVINO_DIR}/../../licensing/*"
    "${OpenVINO_DIR}/../../docs/licensing/*"
    "${OpenVINO_DIR}/../../*.dist-info/licenses/LICENSE"
    "${OpenVINO_DIR}/../../*.dist-info/licenses/licensing/*"
)
if(_ov_license_files)
    add_custom_command(
        TARGET MaaOpenVino
        POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E make_directory "${_maa_ov_out_dir}/licenses"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different ${_ov_license_files} "${_maa_ov_out_dir}/licenses"
        COMMAND_EXPAND_LISTS
    )
endif()

# Intentionally no CMake install rule here: the main MAA install tree must never
# contain an OpenVINO runtime or extension. The packaging job builds the
# explicit MaaOpenVino target and copies build/bin/<config>/extensions/openvino
# into the standalone extension archive.

message(STATUS "MaaOpenVino: extension plugin enabled (${OpenVINO_VERSION}) -> extensions/openvino")
