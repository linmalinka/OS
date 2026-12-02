#define _POSIX_C_SOURCE 200809L
#include "console.h"
#include <dlfcn.h>

typedef struct {
    void *handle;
    Integral integral;
    Euler euler;
    int index;
} Library;

static int load_library(Library *current, int index)
{
    const char *path = index == 1 ? "./libimpl1.so" : "./libimpl2.so";
    void *handle = dlopen(path, RTLD_NOW | RTLD_LOCAL);
    if (!handle) {
        text(2, dlerror());
        text(2, "\n");
        return 0;
    }
    dlerror();
    void *first = dlsym(handle, "sin_integral");
    const char *error = dlerror();
    if (error) {
        text(2, error);
        text(2, "\n");
        dlclose(handle);
        return 0;
    }
    void *second = dlsym(handle, "e");
    error = dlerror();
    if (error) {
        text(2, error);
        text(2, "\n");
        dlclose(handle);
        return 0;
    }
    /* POSIX guarantees dlsym function pointers. memcpy avoids aliasing casts. */
    _Static_assert(sizeof(Integral) == sizeof(void *), "POSIX function pointer size");
    _Static_assert(sizeof(Euler) == sizeof(void *), "POSIX function pointer size");
    Integral integral;
    Euler euler;
    memcpy(&integral, &first, sizeof(integral));
    memcpy(&euler, &second, sizeof(euler));
    if (current->handle && dlclose(current->handle) != 0) {
        text(2, dlerror());
        text(2, "\n");
    }
    *current = (Library){handle, integral, euler, index};
    text(1, index == 1 ? "Library 1 active\n" : "Library 2 active\n");
    return 1;
}

int main(void)
{
    Library library = {0};
    if (!load_library(&library, 1))
        return 1;
    text(1, "Commands: 0 (switch) | 1 A B STEP | 2 X | quit\n");
    char line[256];
    int result;
    int status = 0;
    while ((result = line_read(line, sizeof(line))) != 0) {
        if (result == -1) {
            text(2, "Input error\n");
            status = 1;
            break;
        }
        if (result == -2) {
            text(2, "Line too long\n");
            continue;
        }
        char *args[5];
        int n = split(line, args, 5);
        if (!n)
            continue;
        if (n == 1 && !strcmp(args[0], "quit"))
            break;
        if (n == 1 && !strcmp(args[0], "0")) {
            load_library(&library, library.index == 1 ? 2 : 1);
            continue;
        }
        execute(n, args, library.integral, library.euler);
    }
    if (dlclose(library.handle) != 0) {
        text(2, dlerror());
        text(2, "\n");
        status = 1;
    }
    return status;
}
