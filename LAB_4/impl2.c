#include "contracts.h"
#include <errno.h>
#include <math.h>

#define MAX_STEPS 10000000

float sin_integral(float a, float b, float step)
{
    if (!isfinite(a) || !isfinite(b) || !isfinite(step) || step <= 0) {
        errno = EINVAL;
        return NAN;
    }
    double left = fmin(a, b), right = fmax(a, b);
    double count = ceil((right - left) / step);
    if (count > MAX_STEPS) {
        errno = E2BIG;
        return NAN;
    }
    double sum = 0;
    for (int i = 0; i < (int)count; ++i) {
        double begin = left + (double)i * step;
        double end = fmin(right, left + ((double)i + 1) * step);
        sum += (sin(begin) + sin(end)) * (end - begin) / 2;
    }
    return (float)(a <= b ? sum : -sum);
}

float e(int x)
{
    if (x < 1) {
        errno = EINVAL;
        return NAN;
    }
    double sum = 1, term = 1;
    for (int n = 1; n <= x; ++n) {
        term /= n;
        double next = sum + term;
        if (next == sum)
            break;
        sum = next;
    }
    return (float)sum;
}
