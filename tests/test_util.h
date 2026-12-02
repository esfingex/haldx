// SPDX-License-Identifier: MIT
#ifndef HALDX_TEST_UTIL_H
#define HALDX_TEST_UTIL_H

#include <stdio.h>

#define HALDX_CHECK(condition)                                                                     \
    do {                                                                                           \
        if (!(condition)) {                                                                        \
            fprintf(stderr, "CHECK failed at %s:%d: %s\n", __FILE__, __LINE__, #condition);        \
            return 1;                                                                              \
        }                                                                                          \
    } while (0)

#endif /* HALDX_TEST_UTIL_H */
