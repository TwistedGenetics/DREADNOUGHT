/* SPDX-License-Identifier: GPL-3.0-only
 * DREADNOUGHT host test (0.45): the saws, pulses and squares of REESE, SUB (DREAD) and JUNO are band-limited steps
 * (dn_dsp.h dn_blep_add: a minimum-phase step, phases interpolated), not 0.44's 2-point polyBLEP. Measured at 44.1 kHz
 * on a held note: the loudest of the harmonics above Nyquist, wherever it folds to below 20 kHz (harmonics k =
 * Nyquist / f0 .. 3 x that, Goertzel over a Blackman window), against the fundamental, in dBc; a high C (note 84,
 * 1046.5 Hz) and one two octaves down (note 60, 261.6 Hz). First the oscillators alone, as the engines make them
 * (under -100 dBc; the polyBLEP: -38), then each engine's own output with everything that moves turned off (detune,
 * drift, LFOs, PWM, chorus, drive, the envelopes' sweeps) and the filter open. Also each engine's render time on this
 * host (printed, for the record). Build with -DRS_DRIFT=0 (REESE's drift walk off).
 * Copyright (C) 2026 Jamie (TwistedGenetics). */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "reese.h"
#include "dn_sub.h"
#include "dn_ju.h"
#include "dn_dsp.h"

#define FS 44100.0
#define SKIP 13230u                                 /* 0.3 s to settle */
#define LEN 32768u

static int fails;
static void check(const char *what, int ok, double got, double want)
{
    printf("%s %s: %.1f (want %.1f)\n", ok ? "ok  " : "FAIL", what, got, want);
    fails += !ok;
}

static int32_t lr[2u * (SKIP + LEN)];
static double x[LEN], win[LEN];
static double wsum;

static double level(double f)                       /* Goertzel at f over the Blackman window: the amplitude */
{
    double w = 2.0 * M_PI * f / FS, c = 2.0 * cos(w), s1 = 0, s2 = 0;
    for (uint32_t i = 0; i < LEN; i++) {
        double s0 = x[i] * win[i] + c * s1 - s2;
        s2 = s1, s1 = s0;
    }
    return sqrt(fabs(s1 * s1 + s2 * s2 - c * s1 * s2)) * 2.0 / wsum;
}
/* the loudest folded harmonic against the fundamental (found near f0: the engine's own tuning), dBc */
static double dc_of(void)                           /* |mean| / rms of x */
{
    double mn = 0, ms = 0;
    for (uint32_t i = 0; i < LEN; i++) mn += x[i], ms += x[i] * x[i];
    mn /= LEN;
    return fabs(mn) / sqrt(ms / LEN + 1e-30);
}
static double worst_fold(double f0)
{
    double best = 0, fb = f0, fund, worst = 0;
    int k0, k;
    for (double f = f0 * 0.99; f <= f0 * 1.01; f += f0 / 4000.0) {
        double l = level(f);
        if (l > best) best = l, fb = f;
    }
    fund = best;
    k0 = (int)ceil(0.5 * FS / fb);
    for (k = k0; k <= 3 * k0; k++) {
        double a = fmod(k * fb, FS), h;
        if (a > 0.5 * FS) a = FS - a;
        if (a < 30.0 || a > 20000.0) continue;
        h = a / fb;
        if (fabs(h - floor(h + 0.5)) * fb < 10.0) continue;   /* (on a harmonic: can't tell) */
        double l = level(a);
        if (l > worst) worst = l;
    }
    return 20.0 * log10(worst / fund + 1e-12);
}
static void take(void)
{
    for (uint32_t i = 0; i < LEN; i++) x[i] = lr[2u * (SKIP + i)];
}

static reese_t R;
static dn_sub_t S;
static dn_ju_t J;

static void reese_static(int osc)
{
    reese_init(&R);
    memset(R.p, 0, sizeof R.p);
    R.p[RP_OSC] = (int16_t)osc, R.p[RP_CUT] = 127, R.p[RP_SUS] = 127, R.p[RP_LEVEL] = 100;
    R.fe[0] = R.fe[1] = R.fe[3] = 0, R.fe[2] = 127;
}
static void sub_static(int saw, int pul, int sub)
{
    dn_sub_init(&S);
    memset(S.p, 0, sizeof S.p);
    S.p[SP_SAW] = (int16_t)saw, S.p[SP_PULSE] = (int16_t)pul, S.p[SP_SUB] = (int16_t)sub;
    S.p[SP_CUT] = 127, S.p[SP_TONE] = 127, S.p[SP_SUS] = 127, S.p[SP_LEVEL] = 100;
    S.fe[0] = S.fe[1] = S.fe[3] = 0, S.fe[2] = 127;
}
static void ju_static(int saw, int pul, int sub)
{
    dn_ju_init(&J);
    J.p[JP_SAW] = (int16_t)saw, J.p[JP_PULSE] = (int16_t)pul, J.p[JP_SUB] = (int16_t)sub;
    J.p[JP_PWM] = 0, J.p[JP_PWMSRC] = 1, J.p[JP_NOISE] = 0, J.p[JP_DLFO] = 0, J.p[JP_FLFO] = 0, J.p[JP_FENV] = 0;
    J.p[JP_CUT] = 127, J.p[JP_RES] = 0, J.p[JP_FKEY] = 0, J.p[JP_FVEL] = 0, J.p[JP_SUS] = 127, J.p[JP_ATK] = 0;
    J.p[JP_VVEL] = 0, J.p[JP_CHORUS] = JC_OFF, J.p[JP_TRANS] = 0, J.p[JP_RANGE] = 1, J.p[JP_VOICES] = 1;
}

/* the oscillators alone, as the engines make them: the Q15 saw and square (REESE, SUB) with dn_blep_add, the float
 * saw (JUNO) with dn_blep_addf; and, for scale, the 2-point polyBLEP saw they had before (0.44's dn_saw) */
static int32_t pblep(uint32_t ph, uint32_t inc)
{
    uint32_t d = inc >> 15;
    int32_t v;
    if (!d) return 0;
    if (ph < inc) { v = (int32_t)(ph / d); return v + v - ((v * v) >> 15) - 32768; }
    if (ph > 0xFFFFFFFFu - inc) { v = -(int32_t)((0xFFFFFFFFu - ph) / d); return ((v * v) >> 15) + v + v + 32768; }
    return 0;
}
static void osc_alone(int kind, double f0)
{
    static int32_t acc[LEN + DN_BLEP_TAPS];
    static float accf[LEN + DN_BLEP_TAPS];
    uint32_t inc = (uint32_t)(f0 / FS * 4294967296.0 + 0.5), q = 0x12345678u, i;
    memset(acc, 0, sizeof acc), memset(accf, 0, sizeof accf);
    for (i = 0; i < LEN; i++) {
        q += inc;
        if (kind == 0) {                            /* Q15 saw, band-limited steps */
            if (q < inc) dn_blep_add(acc + i, -65535, dn_blep_x(q, inc));
            x[i] = dn_saw_n(q) - dn_saw_dc(inc) + acc[i];
        } else if (kind == 1) {                     /* Q15 square */
            if (q < inc) dn_blep_add(acc + i, -32768, dn_blep_x(q, inc));
            if (q + 0x80000000u < inc) dn_blep_add(acc + i, 32768, dn_blep_x(q + 0x80000000u, inc));
            x[i] = ((dn_saw_n(q) - dn_saw_n(q + 0x80000000u)) >> 1) + acc[i];
        } else if (kind == 2) {                     /* float saw */
            if (q < inc) dn_blep_addf(accf + i, -2.0f, (float)q / (float)inc);
            x[i] = (float)(q >> 8) * (2.0f / 16777216.0f) - 1.0f - 2.0f * DN_BLEP_DLY * (float)inc / 4294967296.0f + accf[i];
        } else                                      /* the old polyBLEP saw */
            x[i] = dn_saw_n(q) - pblep(q, inc);
    }
}

enum { E_REESE, E_SUB, E_JUNO };
static void play(int e, uint8_t note, uint32_t n)
{
    memset(lr, 0, sizeof(int32_t) * 2u * n);
    if (e == E_REESE) reese_note_on(&R, note, 127, 0), reese_render(&R, lr, n);
    if (e == E_SUB) dn_sub_note_on(&S, note, 127, 0, 0), dn_sub_render(&S, lr, n);
    if (e == E_JUNO) dn_ju_note_on(&J, note, 127), dn_ju_render(&J, lr, n);
}

int main(void)
{
    static const struct { const char *name; int e, a, b, c; } T[] = {
        {"REESE 2SAW", E_REESE, RO_2SAW, 0, 0},  {"REESE 7SAW", E_REESE, RO_7SAW, 0, 0},
        {"REESE SAWSQ", E_REESE, RO_SAWSQ, 0, 0}, {"SUB saw", E_SUB, 127, 0, 0},
        {"SUB pulse", E_SUB, 0, 127, 0},          {"SUB sub (-1 oct)", E_SUB, 0, 0, 127},
        {"JUNO saw", E_JUNO, 1, 0, 0},            {"JUNO pulse", E_JUNO, 0, 1, 0},
        {"JUNO sub", E_JUNO, 0, 0, 127},
    };
    static const uint8_t NOTE[2] = {84, 60};
    double worst = -300, worst4 = -300, edc = 0;
    uint32_t t, k;
    for (uint32_t i = 0; i < LEN; i++) {
        double a = 2.0 * M_PI * i / (LEN - 1);
        win[i] = 0.42 - 0.5 * cos(a) + 0.08 * cos(2 * a);
        wsum += win[i];
    }
    printf("== the oscillators alone, 44.1 kHz\n");
    {
        static const char *const KN[4] = {"Q15 saw (REESE, SUB)", "Q15 square (SUB, SAWSQ)", "float saw (JUNO)",
                                          "(0.44's polyBLEP saw)"};
        double wo = -300, wdc = 0;
        for (int kd = 0; kd < 4; kd++)
            for (k = 0; k < 2u; k++) {
                double f0 = 440.0 * pow(2.0, (NOTE[k] - 69) / 12.0), d;
                osc_alone(kd, f0);
                d = worst_fold(f0);
                if (kd != 3 && k == 0u && dc_of() > wdc) wdc = dc_of();
                printf("     %-24s note %u (%7.1f Hz): loudest folded harmonic %6.1f dBc\n", KN[kd], NOTE[k], f0, d);
                if (kd < 3 && d > wo) wo = d;
            }
        check("the band-limited saws and squares alone, C6 and C4: folded harmonics under -100 dBc", wo < -100.0, wo, -100.0);
        check("... and no DC at C6 (the step's delay on the ramp: dn_saw_dc), |mean| / rms in %", wdc < 1e-3, 100.0 * wdc, 0.1);
    }
    printf("== the oscillators' folded harmonics, 44.1 kHz, a held note, everything that moves off\n");
    for (t = 0; t < sizeof T / sizeof T[0]; t++)
        for (k = 0; k < 2u; k++) {
            double f0 = 440.0 * pow(2.0, (NOTE[k] - 69) / 12.0), d;
            if (T[t].e == E_REESE) reese_static(T[t].a);
            if (T[t].e == E_SUB) sub_static(T[t].a, T[t].b, T[t].c);
            if (T[t].e == E_JUNO) ju_static(T[t].a, T[t].b, T[t].c);
            if (T[t].e != E_REESE && T[t].c) f0 *= 0.5;   /* (the sub alone: an octave down) */
            play(T[t].e, NOTE[k], SKIP + LEN);
            take();
            d = worst_fold(f0);
            if (k == 0u && (t == 0u || t == 3u || t == 6u) && dc_of() > edc) edc = dc_of();
            printf("     %-17s note %u (%7.1f Hz): loudest folded harmonic %6.1f dBc\n", T[t].name, NOTE[k], f0, d);
            if (d > worst) worst = d;
            if (k == 1u && d > worst4) worst4 = d;
        }
    /* (what's left in the engines is their ladders' input saturators, run at 44.1 kHz on the bright waves: REESE with
     * its ladder made linear measures -99 .. -109 dBc. The oscillators alone are checked above; this holds the gain:
     * 0.44's polyBLEP measured -48 .. -58 dBc at C6, -55 .. -70 at C4) */
    check("each engine's saws, pulses and squares, C6 and C4: folded harmonics under -60 dBc", worst < -60.0, worst, -60.0);
    check("... and at C4 under -72 dBc", worst4 < -72.0, worst4, -72.0);
    /* (uncompensated, the steps' delay left 21-51 % of the rms as DC here; what's left is the saturators') */
    check("REESE, SUB and JUNO's saws at C6: no DC from the steps, |mean| / rms in %", edc < 5e-3, 100.0 * edc, 0.5);

    /* the cost, for the record: 10 s of each at a high note (the most jumps), best of three */
    printf("== render time on this host, 10 s at note 96 (C7)\n");
    for (t = 0; t < sizeof T / sizeof T[0]; t += 3) {
        double best = 1e9;
        for (int rep = 0; rep < 3; rep++) {
            clock_t c0;
            if (T[t + 1].e == E_REESE) reese_static(T[t + 1].a);
            if (T[t].e == E_SUB) sub_static(127, 127, 127);
            if (T[t].e == E_JUNO) ju_static(1, 1, 127), J.p[JP_VOICES] = 6;
            c0 = clock();
            for (int r = 0; r < 10; r++) {
                uint32_t i, n = 44100u;
                memset(lr, 0, sizeof(int32_t) * 2u * n);
                if (T[t].e == E_REESE) { if (!r) reese_note_on(&R, 96, 127, 0); reese_render(&R, lr, n); }
                if (T[t].e == E_SUB) { if (!r) dn_sub_note_on(&S, 96, 127, 0, 0); dn_sub_render(&S, lr, n); }
                if (T[t].e == E_JUNO) {
                    if (!r) for (i = 0; i < 6u; i++) dn_ju_note_on(&J, (uint8_t)(84 + i * 2), 127);
                    dn_ju_render(&J, lr, n);
                }
            }
            double s = (double)(clock() - c0) / CLOCKS_PER_SEC;
            if (s < best) best = s;
        }
        printf("     %-28s %6.1f ms (%.1f ns a sample)\n",
               T[t].e == E_REESE ? "REESE 7SAW" : T[t].e == E_SUB ? "SUB saw + pulse + sub" : "JUNO 6 voices saw+pulse+sub",
               best * 1000.0, best * 1e9 / (10.0 * 44100.0));
    }
    printf(fails ? "OSC ALIAS: %d FAILED\n" : "OSC ALIAS: all ok\n", fails);
    return fails != 0;
}
