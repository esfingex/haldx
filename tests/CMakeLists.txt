# SPDX-License-Identifier: MIT
add_executable(test_abi test_abi.c)
target_include_directories(test_abi PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(test_abi PRIVATE haldx::haldx)
haldx_set_warnings(test_abi)
add_test(NAME haldx.abi COMMAND test_abi)

add_executable(test_cartridge test_cartridge.cpp)
target_include_directories(test_cartridge PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(test_cartridge PRIVATE haldx::haldx)
haldx_set_warnings(test_cartridge)

add_executable(test_antimicrox test_antimicrox.cpp)
target_include_directories(test_antimicrox PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(test_antimicrox PRIVATE haldx::haldx)
haldx_set_warnings(test_antimicrox)
add_test(NAME haldx.antimicrox COMMAND test_antimicrox)

if(TARGET demo_cartridge)
    add_dependencies(test_cartridge demo_cartridge)
    add_test(NAME haldx.cartridge COMMAND test_cartridge "$<TARGET_FILE:demo_cartridge>")
endif()
