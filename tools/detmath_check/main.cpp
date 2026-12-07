#include <stdio.h>
#include <string.h>
#include "DetMath.h"
// Same inputs for both compilers: a deterministic pseudo-random sweep plus the game's typical shapes.
static unsigned s = 12345;
static double rnd() { s = s * 1103515245u + 12345u; return (double)(s >> 8) / 16777216.0; }
static unsigned __int64 bits(double d) { unsigned __int64 u; memcpy(&u, &d, 8); return u; }
static unsigned fbits(float f) { unsigned u; memcpy(&u, &f, 4); return u; }
int main()
{
	unsigned __int64 h = 1469598103934665603ULL;
	for (int i = 0; i < 200000; ++i)
	{
		double x = rnd() * 200.0, y = rnd() * 6.0 - 1.0, z = rnd() * 2.0 - 1.0;
		unsigned __int64 v[6] = { bits(dm_pow(x, y)), bits(dm_sqrt(x)), bits(dm_atan2(z, y)),
			fbits(dm_pow((float)(x / 200.0), (float)(i % 9))), fbits(dm_pow((float)x, 2.8f)), fbits(dm_sqrt((float)x)) };
		for (int k = 0; k < 6; ++k) { h ^= v[k]; h *= 1099511628211ULL; }
	}
	printf("hash %08x%08x  pow(2,10)=%.17g pow(30,2.8)=%.17g atan2(1,1)=%.17g sqrt(2)=%.17g\n", (unsigned)(h >> 32), (unsigned)h, dm_pow(2.0, 10.0), dm_pow(30.0, 2.8), dm_atan2(1.0, 1.0), dm_sqrt(2.0));
	return 0;
}
