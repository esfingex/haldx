# SPDX-License-Identifier: MIT
add_executable(haldx-console main.cpp)
target_link_libraries(haldx-console PRIVATE haldx::haldx)
haldx_set_warnings(haldx-console)

install(TARGETS haldx-console
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
)
