// What low-pass corner does each candidate damping coefficient actually produce?
// process() is y[n] = (1-a)*x[n] + a*y[n-1], a one-pole low-pass with
//   fc ~= fs/(2*pi) * acos(1 - (1-a)^2 / (2a))   (exact for the bilinear-free one-pole)
// and the simpler approximation fc ~= fs/(2*pi) * (1-a)/sqrt(a) for a near 1.
// The point of printing it: "largest float below 1" is not a small correction to the corner,
// it is a corner of about a hertz, i.e. a comb that only ever emits DC.
#include <math.h>
#include <stdio.h>

static double corner_hz(double a, double fs) {
    // Solve cos(w) = 1 - (1-a)^2/(2a) from the pole's real part, then w = 2*pi*fc/fs.
    const double c = 1.0 - ((1.0 - a) * (1.0 - a)) / (2.0 * a);
    if (c >= 1.0)
        return 0.0;
    if (c <= -1.0)
        return fs / 2.0;
    return acos(c) / (2.0 * M_PI) * fs;
}

int main(void) {
    const double fs = 48000.0;
    printf("  one-pole corner frequency at 48 kHz\n\n");
    printf("  %-24s %-14s %s\n", "coefficient", "damp", "corner");
    printf("  %-24s %-14.10g %.1f Hz\n", "1.0 exactly", 1.0, corner_hz(1.0, fs));
    printf("  %-24s %-14.10g %.1f Hz\n", "nextafter(1.0f,0.0f)", (double)nextafterf(1.0f, 0.0f),
        corner_hz((double)nextafterf(1.0f, 0.0f), fs));
    {
        float d = 1.0f;
        int k;
        for (k = 0; k < 100; k++)
            d = nextafterf(d, 0.0f);
        printf("  %-24s %-14.10g %.1f Hz\n", "100 ulp below 1", (double)d, corner_hz((double)d, fs));
    }
    printf("  %-24s %-14.10g %.1f Hz\n", "0.9999", 0.9999, corner_hz(0.9999, fs));
    printf("  %-24s %-14.10g %.1f Hz\n", "0.999", 0.999, corner_hz(0.999, fs));
    printf("  %-24s %-14.10g %.1f Hz\n", "0.99", 0.99, corner_hz(0.99, fs));
    printf("  %-24s %-14.10g %.1f Hz\n", "0.95  (the ceiling)", 0.95, corner_hz(0.95, fs));
    printf("  %-24s %-14.10g %.1f Hz\n", "0.4   (diffusion 1.0)", 0.4, corner_hz(0.4, fs));
    printf("\n  diffusion range clamped by a 0.95 ceiling: [0, 1/12) = [0, %.4f)\n", 1.0 / 12.0);
    printf("  diffusion range clamped by nextafter:       the single point 0\n");
    return 0;
}
