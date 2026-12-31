/*
 * Elish piecewise volume mapping for libpulse clients.
 *
 * Interposes the two versioned PULSE_0 conversion functions exported by
 * libpulse. 10% -> 0.5 * 0.1^1.5 ~= -36 dB, 25% -> 0.0625 = -24 dB,
 * 50% -> 0.25 = -12 dB, 100% -> 1 = 0 dB.
 */
#include <math.h>
#include <pulse/volume.h>

unsigned int pa_sw_volume_from_linear(double v)
{
    if (v <= 0.0)
        return PA_VOLUME_MUTED;
    if (v <= 0.0625)
        return (unsigned int) PA_CLAMP_VOLUME(
            (uint64_t) lround(pow(2.0 * v, 2.0 / 3.0) * PA_VOLUME_NORM));
    return (unsigned int) PA_CLAMP_VOLUME(
        (uint64_t) lround(sqrt(v) * PA_VOLUME_NORM));
}

double pa_sw_volume_to_linear(pa_volume_t v)
{
    double f = (double) v / PA_VOLUME_NORM;
    if (f <= 0.25)
        return 0.5 * f * sqrt(f);
    return f * f;
}
