# SPDX-License-Identifier: MIT
add_library(demo_cartridge SHARED
    demo_cartridge.cpp
    demo_guest.c
)

target_include_directories(demo_cartridge PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(demo_cartridge PRIVATE haldx::haldx)
haldx_set_warnings(demo_cartridge)

set_target_properties(demo_cartridge PROPERTIES
    OUTPUT_NAME demo_cartridge
)
