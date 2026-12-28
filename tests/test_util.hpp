#pragma once
#include <cstdio>
#include <string>

static int g_pass = 0, g_fail = 0;

#define CHECK(cond)                                                        \
    do {                                                                   \
        if (cond) { g_pass++; }                                            \
        else {                                                             \
            g_fail++;                                                      \
            std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond);    \
        }                                                                  \
    } while (0)

#define CHECK_EQ(a, b)                                                     \
    do {                                                                   \
        auto&& _va = (a); auto&& _vb = (b);                                \
        if (_va == _vb) { g_pass++; }                                      \
        else {                                                             \
            g_fail++;                                                      \
            std::printf("FAIL %s:%d  %s == %s\n",                          \
                        __FILE__, __LINE__, #a, #b);                       \
        }                                                                  \
    } while (0)

#define RUN(fn)                                                            \
    do {                                                                   \
        int before = g_fail;                                               \
        std::printf("-- %s\n", #fn); fn();                                 \
        std::printf("   %s\n", g_fail == before ? "ok" : "FAILED");        \
    } while (0)

static int report(const char* name) {
    std::printf("\n[%s] pass=%d fail=%d\n", name, g_pass, g_fail);
    return g_fail ? 1 : 0;
}
