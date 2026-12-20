cmake_minimum_required(VERSION 3.28)
project(MaaOpenVinoLinux LANGUAGES CXX)

if(NOT MAA_OV_OUTPUT)
    message(FATAL_ERROR "Set MAA_OV_OUTPUT to the extension directory")
endif()

add_subdirectory(../../MaaBackendApi api)
add_subdirectory(.. plugin)
