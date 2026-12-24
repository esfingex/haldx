# SPDX-License-Identifier: MIT
function(haldx_add_console target output_name)
    add_executable(${target} main.cpp)
    target_link_libraries(${target} PRIVATE haldx::haldx)
    set_target_properties(${target} PROPERTIES OUTPUT_NAME "${output_name}")
    haldx_set_warnings(${target})
    install(TARGETS ${target}
        RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
    )
endfunction()

haldx_add_console(haldx_cli haldx)
haldx_add_console(haldx_console haldx-console)
