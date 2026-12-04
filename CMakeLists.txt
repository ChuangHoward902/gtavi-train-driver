cmake_minimum_required(VERSION 3.24)
project(train_driver LANGUAGES C CXX)

# Path to your SHVI SDK checkout: the same one you built shvi_core.dll from.
set(SHVI_SDK "$ENV{SHVI_SDK}" CACHE PATH "Path to an SHVI SDK checkout")
if(NOT EXISTS "${SHVI_SDK}/sdk/cmake/ShviMod.cmake")
  message(FATAL_ERROR "Set SHVI_SDK to your SHVI SDK checkout, e.g. -DSHVI_SDK=D:/src/shvi-sdk")
endif()
include("${SHVI_SDK}/sdk/cmake/ShviMod.cmake")

enable_testing()
# win64 -> build/shvi/plugins/train_driver.asi ; also adds a train_driver_sim test
shvi_add_mod(train_driver SOURCES src/main.cpp)
