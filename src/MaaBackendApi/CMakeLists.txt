# Neutral C ABI contract shared by MaaCore and every inference backend extension.
# Keep this target header-only: neither side may pull the other's source tree.
add_library(MaaBackendApi INTERFACE)
target_include_directories(MaaBackendApi INTERFACE "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_sources(MaaBackendApi INTERFACE "${CMAKE_CURRENT_SOURCE_DIR}/include/MaaBackendApi.h")
