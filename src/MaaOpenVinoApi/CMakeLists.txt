# Neutral C ABI contract shared by MaaCore and the standalone OpenVINO extension.
# Keep this target header-only: neither side may pull the other's source tree.
add_library(MaaOpenVinoApi INTERFACE)
target_include_directories(MaaOpenVinoApi INTERFACE "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_link_libraries(MaaOpenVinoApi INTERFACE MaaBackendApi)
target_sources(MaaOpenVinoApi INTERFACE "${CMAKE_CURRENT_SOURCE_DIR}/include/MaaOpenVinoApi.h")
