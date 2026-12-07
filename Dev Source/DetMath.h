// Deterministic math for game rules (Phase 4.1). See DetMath.cpp and docs/FINDINGS.md "Phase 4.1".
// The VC7.1 build and the MSVC 2022 build call the same code here, compiled with /arch:SSE2, so game
// rules that use floating point give identical results with either compiler.
#ifndef DETMATH_H
#define DETMATH_H

double dm_pow(double x, double y);
float dm_pow(float x, float y);
double dm_sqrt(double x);
float dm_sqrt(float x);
double dm_atan2(double y, double x);
float dm_atan2(float y, float x);

#endif
