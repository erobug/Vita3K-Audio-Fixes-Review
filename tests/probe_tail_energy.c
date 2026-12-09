// Does a nextafter(1.0f) damping ceiling actually revive the comb, or just unfreeze it by an
// inaudible amount? Drive a comb (Freeverb shape) with one impulse and measure the tail energy
// over 2 seconds at 48 kHz.
#include <math.h>
#include <stdio.h>
#include <string.h>

#define LEN 1617 // one Freeverb comb tuning at 48 kHz (approx)
#define N 96000  // 2 seconds

static void run(float damp, const char *label) {
    static float buf[LEN];
    memset(buf, 0, sizeof(buf));
    float fs = 0.0f;
    const float feedback = 0.84f;
    int idx = 0;
    double early = 0.0, mid = 0.0, late = 0.0;
    float peak_tail = 0.0f;

    int i;
    for (i = 0; i < N; i++) {
        float in = (i == 0) ? 1.0f : 0.0f;
        float out = buf[idx];
        fs = out * (1.0f - damp) + fs * damp;
        buf[idx] = in + fs * feedback;
        idx++;
        if (idx >= LEN)
            idx = 0;
        // Only the recirculating part matters; the direct impulse is at i==0.
        if (i > 0 && i < 2000)
            early += (double)out * out;
        if (i >= 2000 && i < 24000)
            mid += (double)out * out;
        if (i >= 24000)
            late += (double)out * out;
        if (i > 0 && fabsf(out) > peak_tail)
            peak_tail = fabsf(out);
    }
    printf("  %-22s damp=%.10g  peak_tail=%.3e  E[0-2k]=%.3e  E[2k-24k]=%.3e  E[24k-96k]=%.3e\n",
        label, (double)damp, (double)peak_tail, early, mid, late);
}

int main(void) {
    printf("  comb: len=%d feedback=0.84, one impulse, 2 s at 48 kHz\n\n", LEN);
    run(nextafterf(1.0f, 0.0f), "nextafter(1,0)");
    {
        float d = 1.0f;
        int k;
        for (k = 0; k < 100; k++)
            d = nextafterf(d, 0.0f);
        run(d, "100 ulp below 1");
    }
    run(0.9999f, "0.9999");
    run(0.999f, "0.999");
    run(0.99f, "0.99");
    run(0.95f, "0.95");
    run(0.9f, "0.9");
    return 0;
}
