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
        sum += sin((begin + end) / 2) * (end - begin);
    }
    return (float)(a <= b ? sum : -sum);
}

float e(int x)
{
    if (x < 1) {
        errno = EINVAL;
        return NAN;
    }
    /* Numerically stable evaluation of (1 + 1/x)^x. */
    return (float)exp((double)x * log1p(1.0 / x));
}
