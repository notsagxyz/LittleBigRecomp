#pragma once
#define NAN __builtin_nanf("")
#define INFINITY __builtin_inff()
#define isfinite(x) __builtin_isfinite(x)
double sin(double); double cos(double); double asin(double); double floor(double); double ceil(double);
double trunc(double); double nearbyint(double);
float fabsf(float); float sqrtf(float); float floorf(float); float ceilf(float); float truncf(float);
float nearbyintf(float); float fmodf(float, float);
