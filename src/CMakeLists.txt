# This file was automatically generated for projects
# without default 'CMakeLists.txt' file.

FILE(GLOB_RECURSE app_sources ${CMAKE_SOURCE_DIR}/src/*.*)

idf_component_register(
        SRCS "main.cpp"
        "drivers/bus/i2c_bus.cpp"
        "drivers/sht30/sht30.cpp"
        "drivers/display/display.cpp"
        "drivers/network/wifi_manager/wifi_manager.cpp"
        "drivers/network/telemetry_client/telemetry_client.cpp"
        "drivers/input/button.cpp"
        "drivers/battery/battery.cpp"
        INCLUDE_DIRS "."
)