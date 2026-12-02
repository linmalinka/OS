#define _POSIX_C_SOURCE 200809L
#include "contracts.h"
#include "console.h"

int main(void)
{
    text(1, "Linked library 1. Commands: 1 A B STEP | 2 X | quit\n");
    char line[256];
    int result;
    while ((result = line_read(line, sizeof(line))) != 0) {
        if (result == -1) {
            text(2, "Input error\n");
            return 1;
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
        execute(n, args, sin_integral, e);
    }
    return 0;
}
