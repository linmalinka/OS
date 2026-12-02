#ifndef CONTRACTS_H
#define CONTRACTS_H

/* Invalid arguments yield NAN and set errno to EINVAL or E2BIG. */
float sin_integral(float a, float b, float step);
float e(int x);

#endif
