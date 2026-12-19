// Engine unit tests. Build & run:
//   c++ -std=c++17 -O2 -IEngine Engine/GlitcherEngine.cpp Tests/engine_tests.cpp -o engine_tests && ./engine_tests
#include "GlitcherEngine.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

static int g_fail = 0, g_pass = 0;
#define CHECK(cond, ...)                                              \
    do {                                                              \
        if (cond) { ++g_pass; }                                       \
        else { ++g_fail; std::printf("  FAIL %s:%d  %s  ", __FILE__, __LINE__, #cond); std::printf(__VA_ARGS__); std::printf("\n"); } \
    } while (0)

static const double SR = 48000.0;

struct Rig {
    GEngine *e;
    Rig() { e = ge_create(SR); }
    ~Rig() { ge_destroy(e); }
    void set(int p, float v) { ge_set_param(e, p, v); }
    void allSteps(bool on) { for (int i = 0; i < 16; ++i) set(GP_STEP0 + i, on ? 1.f : 0.f); }
    // Process `n` frames of in[] (stereo copies) in blocks, free-running internal clock.
    void run(const std::vector<float> &inL, const std::vector<float> &inR, std::vector<float> &oL, std::vector<float> &oR, int block = 256) {
        size_t n = inL.size();
        oL.assign(n, 0.f);
        oR.assign(n, 0.f);
        for (size_t i = 0; i < n; i += (size_t)block) {
            int m = (int)std::min<size_t>((size_t)block, n - i);
            ge_process(e, &inL[i], &inR[i], &oL[i], &oR[i], m);
        }
    }
};

// unique integer ramp, exactly representable (value*2^20 = sample index)
static std::vector<float> ramp(size_t n) {
    std::vector<float> v(n);
    for (size_t i = 0; i < n; ++i) v[i] = (float)i / 1048576.0f;
    return v;
}
static long idxOf(float v) { return std::lround(v * 1048576.0); }

static void baseSetup(Rig &r, int divisionIdx, int mode) {
    r.set(GP_BPM, 120);
    r.set(GP_SYNC, 0);
    r.set(GP_DIVISION, (float)divisionIdx);
    r.set(GP_MODE, (float)mode);
    r.set(GP_PROBABILITY, 1);
    r.set(GP_DENSITY, 0);
    r.set(GP_FEEDBACK, 0);
    r.set(GP_MIX, 1);
    r.allSteps(true);
}

static void test_params() {
    std::printf("params\n");
    CHECK(ge_param_count() == GP_COUNT, "count");
    for (int i = 0; i < GP_COUNT; ++i) {
        GParamInfo p;
        CHECK(ge_param_info(i, &p) == 0, "info %d", i);
        CHECK(p.identifier && p.identifier[0], "id %d", i);
        CHECK(p.minValue < p.maxValue, "range %d", i);
        CHECK(p.defaultValue >= p.minValue && p.defaultValue <= p.maxValue, "default %d", i);
        if (p.kind == GE_KIND_INDEXED) CHECK(p.valueStrings && p.valueStringCount == (int)p.maxValue + 1, "strings %d", i);
        for (int j = 0; j < i; ++j) { GParamInfo q; ge_param_info(j, &q); CHECK(std::strcmp(p.identifier, q.identifier) != 0, "dup id %s", p.identifier); }
    }
    Rig r;
    ge_set_param(r.e, GP_MIX, 5.f);
    CHECK(ge_get_param(r.e, GP_MIX) == 1.f, "clamp hi");
    ge_set_param(r.e, GP_MIX, -5.f);
    CHECK(ge_get_param(r.e, GP_MIX) == 0.f, "clamp lo");
    ge_set_param(r.e, GP_MIX, NAN);
    CHECK(ge_get_param(r.e, GP_MIX) == 1.f, "nan -> default");
    ge_set_param(r.e, 9999, 1.f);  // must not crash
    CHECK(ge_param_info(-1, nullptr) != 0, "bad info");
}

static void test_transparent() {
    std::printf("transparent when idle\n");
    Rig r;
    r.set(GP_SYNC, 0);
    r.set(GP_PROBABILITY, 0);  // no events
    std::vector<float> L(48000 * 2), R(L.size());
    for (size_t i = 0; i < L.size(); ++i) { L[i] = 0.5f * std::sin(0.05f * (float)i); R[i] = 0.3f * std::sin(0.031f * (float)i + 1.f); }
    std::vector<float> oL, oR;
    r.run(L, R, oL, oR, 300);
    double err = 0;
    for (size_t i = 0; i < L.size(); ++i) err = std::max(err, (double)std::max(std::fabs(oL[i] - L[i]), std::fabs(oR[i] - R[i])));
    CHECK(err < 1e-6, "max err %g", err);

    // mix 0 is a bit-exact bypass even with every event firing
    Rig r0;
    baseSetup(r0, 3, GE_MODE_RANDOM);
    r0.set(GP_MIX, 0);
    r0.run(L, R, oL, oR, 128);
    err = 0;
    for (size_t i = 0; i < L.size(); ++i) err = std::max(err, (double)std::fabs(oL[i] - L[i]));
    CHECK(err == 0.0, "mix 0 err %g", err);

    // in-place and mono paths
    Rig a, b;
    a.set(GP_PROBABILITY, 0); b.set(GP_PROBABILITY, 0);
    std::vector<float> x = L, y = L, z(L.size());
    ge_process(a.e, x.data(), nullptr, x.data(), nullptr, (int)x.size());
    ge_process(b.e, y.data(), y.data(), z.data(), nullptr, (int)y.size());
    CHECK(std::memcmp(x.data(), z.data(), x.size() * 4) == 0, "mono == in-place");
    // interleaved
    Rig c;
    c.set(GP_PROBABILITY, 0);
    std::vector<float> il(L.size() * 2);
    for (size_t i = 0; i < L.size(); ++i) { il[2 * i] = L[i]; il[2 * i + 1] = R[i]; }
    ge_process_interleaved(c.e, il.data(), (int)L.size());
    err = 0;
    for (size_t i = 0; i < L.size(); ++i) err = std::max(err, (double)std::fabs(il[2 * i] - L[i]));
    CHECK(err < 1e-6, "interleaved err %g", err);
}

// 1/4 notes at 120 BPM -> 0.5 s slices = 24000 samples
static const size_t SL = 24000;

static void test_reverse() {
    std::printf("reverse\n");
    Rig r;
    baseSetup(r, 2, GE_MODE_REVERSE);
    auto in = ramp(SL * 6);
    std::vector<float> oL, oR;
    r.run(in, in, oL, oR, 480);
    // slice 0: clean
    CHECK(oL[1000] == in[1000], "slice0 clean");
    // slice 2 plays slice 1 backwards
    int bad = 0;
    for (size_t i = 100; i < SL - 100; ++i) {
        float want = in[SL + (SL - 1 - i)];
        if (oL[2 * SL + i] != want) ++bad;
    }
    CHECK(bad == 0, "reverse mismatches %d", bad);
    // slice 1 plays slice 0 backwards
    bad = 0;
    for (size_t i = 100; i < SL - 100; ++i) if (oL[SL + i] != in[SL - 1 - i]) ++bad;
    CHECK(bad == 0, "reverse (slice1) mismatches %d", bad);
}

static void test_repeat() {
    std::printf("repeat (latched)\n");
    Rig r;
    baseSetup(r, 2, GE_MODE_REPEAT);
    auto in = ramp(SL * 6);
    std::vector<float> oL, oR;
    r.run(in, in, oL, oR, 333);
    int bad = 0;
    // run starts at slice 1 and keeps replaying slice 0
    for (size_t s = 1; s < 5; ++s)
        for (size_t i = 200; i < SL - 200; ++i) if (oL[s * SL + i] != in[i]) ++bad;
    CHECK(bad == 0, "repeat mismatches %d", bad);
}

static void test_stutter() {
    std::printf("stutter\n");
    Rig r;
    baseSetup(r, 2, GE_MODE_STUTTER);
    r.set(GP_DENSITY, 0);  // divs = 2 -> micro = L/2 = 12000
    auto in = ramp(SL * 3);
    std::vector<float> oL, oR;
    r.run(in, in, oL, oR, 500);
    size_t S = SL, micro = SL / 2;
    int bad = 0;
    for (size_t i = 200; i < micro - 200; ++i) if (oL[S + i] != in[S + i]) ++bad;                   // first half live
    for (size_t i = 200; i < micro - 200; ++i) if (oL[S + micro + i] != in[S + i]) ++bad;           // second half repeats it
    CHECK(bad == 0, "stutter mismatches %d", bad);

    r.set(GP_DENSITY, 1);  // divs = 16
    r.e = r.e;
    Rig r2;
    baseSetup(r2, 2, GE_MODE_STUTTER);
    r2.set(GP_DENSITY, 1);
    r2.run(in, in, oL, oR, 500);
    size_t m2 = SL / 16;
    bad = 0;
    for (size_t q = 1; q < 15; ++q)
        for (size_t i = 100; i < m2 - 100; ++i) if (oL[S + q * m2 + i] != in[S + i]) ++bad;
    CHECK(bad == 0, "dense stutter mismatches %d", bad);
}

static void test_shuffle() {
    std::printf("shuffle\n");
    Rig r;
    baseSetup(r, 4, GE_MODE_SHUFFLE);  // 1/16 -> 16 slices per bar, 6000 samples each
    r.set(GP_DENSITY, 1);
    const size_t sl = 6000, total = sl * 16 * 4;
    auto in = ramp(total);
    std::vector<float> oL, oR;
    r.run(in, in, oL, oR, 400);
    int moved = 0, clean = 0, invalid = 0;
    for (size_t k = 16; k < 16 * 4; ++k) {
        long idx = idxOf(oL[k * sl + 1000]);
        long srcSlice = std::lround((double)(idx - 1000) / (double)sl);
        long off = idx - 1000 - srcSlice * (long)sl;           // slice starts may be +-1 sample (clock rounding)
        if (std::labs(off) > 2) { ++invalid; continue; }
        bool consistent = true;
        for (size_t i = 300; i < sl - 300; i += 7) if (idxOf(oL[k * sl + i]) != srcSlice * (long)sl + off + (long)i) consistent = false;
        if (!consistent || srcSlice > (long)k) { ++invalid; continue; }
        if (srcSlice == (long)k) ++clean; else ++moved;
    }
    CHECK(invalid == 0, "invalid slices %d", invalid);
    CHECK(moved > 10, "only %d slices rearranged", moved);
}

static void test_cut_roll_tape() {
    std::printf("cut / roll / tape stop\n");
    std::vector<float> in(SL * 6);
    for (size_t i = 0; i < in.size(); ++i) in[i] = 0.5f * std::sin(2.f * 3.14159265f * 220.f * (float)i / (float)SR);
    std::vector<float> oL, oR;
    {   // beat cut with density 1 -> some slices are gated early
        Rig r; baseSetup(r, 2, GE_MODE_BEAT_CUT); r.set(GP_DENSITY, 1);
        r.run(in, in, oL, oR, 256);
        int silent = 0, full = 0;
        for (size_t s = 0; s < 6; ++s) {
            double tail = 0; for (size_t i = SL - 2000; i < SL - 100; ++i) tail += std::fabs(oL[s * SL + i]);
            (tail < 1e-6 ? silent : full)++;
        }
        CHECK(silent > 0, "no cut slices");
    }
    {   // roll: output non-silent, bounded
        Rig r; baseSetup(r, 2, GE_MODE_ROLL);
        r.run(in, in, oL, oR, 256);
        double e = 0, mx = 0; for (size_t i = SL * 2; i < SL * 3; ++i) { e += std::fabs(oL[i]); mx = std::max(mx, (double)std::fabs(oL[i])); }
        CHECK(e > 100 && mx <= 0.51, "roll energy %g peak %g", e, mx);
    }
    {   // tape stop: envelope falls to ~0 by slice end, and pitch drops (fewer zero crossings late)
        Rig r; baseSetup(r, 2, GE_MODE_TAPE_STOP);
        r.run(in, in, oL, oR, 256);
        size_t S = SL;  // slice 1
        double early = 0, late = 0;
        for (size_t i = 0; i < 2000; ++i) early += std::fabs(oL[S + 500 + i]);
        for (size_t i = 0; i < 2000; ++i) late += std::fabs(oL[S + SL - 2500 + i]);
        CHECK(early > 5 * late, "tape stop env early %g late %g", early, late);
        int zc1 = 0, zc2 = 0;
        for (size_t i = 1; i < 6000; ++i) if ((oL[S + i] < 0) != (oL[S + i - 1] < 0)) ++zc1;
        for (size_t i = 12000; i < 18000; ++i) if ((oL[S + i] < 0) != (oL[S + i - 1] < 0)) ++zc2;
        CHECK(zc2 < zc1 * 0.8, "pitch should fall: %d -> %d zero crossings", zc1, zc2);
    }
}

static void test_pattern_gate() {
    std::printf("pattern gate\n");
    Rig r;
    baseSetup(r, 4, GE_MODE_REVERSE);  // 16 slices per bar = 1 slice per step
    r.allSteps(false);
    auto in = ramp(6000 * 16 * 3);
    std::vector<float> oL, oR;
    r.run(in, in, oL, oR, 512);
    CHECK(std::memcmp(in.data(), oL.data(), in.size() * 4) == 0, "all steps off should be clean");
    r.allSteps(false);
    r.set(GP_STEP0 + 5, 1.f);
    Rig r2;
    baseSetup(r2, 4, GE_MODE_REVERSE);
    r2.allSteps(false);
    r2.set(GP_STEP0 + 5, 1.f);
    r2.run(in, in, oL, oR, 512);
    int dirty = 0, wrongStep = 0;
    for (size_t k = 0; k < 48; ++k) {
        bool changed = false;
        for (size_t i = 200; i < 5800; ++i) if (oL[k * 6000 + i] != in[k * 6000 + i]) { changed = true; break; }
        if (changed) { ++dirty; if (k % 16 != 5) ++wrongStep; }
    }
    CHECK(wrongStep == 0 && dirty >= 2, "dirty %d wrongStep %d", dirty, wrongStep);
}

static void test_sound_chain() {
    std::printf("sound chain\n");
    std::vector<float> oL, oR;
    // bit crusher: crush 0.5 -> bits 8.5 -> levels 2^7.5
    {
        Rig r; r.set(GP_SYNC, 0); r.set(GP_PROBABILITY, 0); r.set(GP_CRUSH, 0.5f);
        std::vector<float> in(48000);
        for (size_t i = 0; i < in.size(); ++i) in[i] = 0.9f * std::sin(0.01f * (float)i);
        r.run(in, in, oL, oR);
        double levels = std::exp2(0.5 * 15.0);
        int off = 0;
        std::vector<long> uniq;
        for (size_t i = 5000; i < in.size(); ++i) {
            double q = oL[i] * levels;
            if (std::fabs(q - std::round(q)) > 1e-3) ++off;
            long v = std::lround(q);
            if (uniq.empty() || std::find(uniq.begin(), uniq.end(), v) == uniq.end()) uniq.push_back(v);
        }
        CHECK(off == 0, "values off the quantiser grid: %d", off);
        CHECK(uniq.size() < 400 && uniq.size() > 10, "unique levels %zu", uniq.size());
    }
    // sample-rate reduction: runs of 4
    {
        Rig r; r.set(GP_SYNC, 0); r.set(GP_PROBABILITY, 0); r.set(GP_RATE_REDUCE, 4);
        std::vector<float> in = ramp(40000);
        r.run(in, in, oL, oR, 1000);
        int bad = 0;
        for (size_t i = 8000; i + 4 < in.size(); i += 4) {
            if (!(oL[i] == oL[i + 1] && oL[i + 1] == oL[i + 2] && oL[i + 2] == oL[i + 3])) ++bad;
            if (oL[i + 4] == oL[i]) ++bad;
        }
        // blocks of 4 may be offset by the phase; just require holds of length 4
        int holds = 0;
        size_t run = 1;
        std::vector<size_t> lens;
        for (size_t i = 8001; i < 30000; ++i) { if (oL[i] == oL[i - 1]) ++run; else { lens.push_back(run); run = 1; } }
        for (size_t l : lens) if (l == 4) ++holds;
        CHECK(holds > (int)lens.size() * 0.95, "hold lengths: %d of %zu are 4", holds, lens.size());
        (void)bad;
    }
    // filters
    auto rms = [&](const std::vector<float> &v, size_t a) { double s = 0; for (size_t i = a; i < v.size(); ++i) s += (double)v[i] * v[i]; return std::sqrt(s / (double)(v.size() - a)); };
    auto sine = [&](double f) { std::vector<float> v(48000); for (size_t i = 0; i < v.size(); ++i) v[i] = 0.5f * (float)std::sin(2 * 3.14159265358979 * f * (double)i / SR); return v; };
    {
        Rig r; r.set(GP_SYNC, 0); r.set(GP_PROBABILITY, 0); r.set(GP_CUTOFF, 500);
        auto hi = sine(8000), lo = sine(100);
        r.run(hi, hi, oL, oR);
        double a = rms(oL, 20000);
        Rig r2; r2.set(GP_SYNC, 0); r2.set(GP_PROBABILITY, 0); r2.set(GP_CUTOFF, 500);
        r2.run(lo, lo, oL, oR);
        double b = rms(oL, 20000);
        double ref = 0.5 / std::sqrt(2.0);
        CHECK(20 * std::log10(a / ref) < -30, "LP 8k attenuation %g dB", 20 * std::log10(a / ref));
        CHECK(std::fabs(20 * std::log10(b / ref)) < 1.0, "LP 100 Hz passband %g dB", 20 * std::log10(b / ref));
    }
    {
        Rig r; r.set(GP_SYNC, 0); r.set(GP_PROBABILITY, 0); r.set(GP_HP_CUTOFF, 2000);
        auto lo = sine(100), hi = sine(8000);
        r.run(lo, lo, oL, oR);
        double a = rms(oL, 20000);
        Rig r2; r2.set(GP_SYNC, 0); r2.set(GP_PROBABILITY, 0); r2.set(GP_HP_CUTOFF, 2000);
        r2.run(hi, hi, oL, oR);
        double b = rms(oL, 20000);
        double ref = 0.5 / std::sqrt(2.0);
        CHECK(20 * std::log10(a / ref) < -30, "HP 100 Hz attenuation %g dB", 20 * std::log10(a / ref));
        CHECK(std::fabs(20 * std::log10(b / ref)) < 1.0, "HP 8k passband %g dB", 20 * std::log10(b / ref));
    }
    {   // resonance raises the level at the cutoff
        auto f = sine(1000);
        Rig r; r.set(GP_SYNC, 0); r.set(GP_PROBABILITY, 0); r.set(GP_CUTOFF, 1000);
        r.run(f, f, oL, oR); double flat = rms(oL, 20000);
        Rig r2; r2.set(GP_SYNC, 0); r2.set(GP_PROBABILITY, 0); r2.set(GP_CUTOFF, 1000); r2.set(GP_RESONANCE, 0.8f);
        r2.run(f, f, oL, oR); double res = rms(oL, 20000);
        CHECK(res > flat * 2.0, "resonance gain %g -> %g", flat, res);
    }
    // stereo width 0 -> mono
    {
        Rig r; r.set(GP_SYNC, 0); r.set(GP_PROBABILITY, 0); r.set(GP_WIDTH, 0);
        auto a = sine(300), b = sine(500);
        r.run(a, b, oL, oR);
        double d = 0; for (size_t i = 20000; i < oL.size(); ++i) d = std::max(d, (double)std::fabs(oL[i] - oR[i]));
        CHECK(d < 1e-4, "width 0 L-R %g", d);
    }
}

static void test_pitch() {
    std::printf("pitch shift\n");
    std::vector<float> in(48000 * 2), oL, oR;
    for (size_t i = 0; i < in.size(); ++i) in[i] = 0.5f * (float)std::sin(2 * 3.14159265358979 * 440.0 * (double)i / SR);
    auto freq = [&](const std::vector<float> &v) {
        int zc = 0; size_t a = 24000, b = 72000;
        for (size_t i = a + 1; i < b; ++i) if ((v[i] < 0) != (v[i - 1] < 0)) ++zc;
        return zc / 2.0 / ((double)(b - a) / SR);
    };
    for (float st : {12.f, -12.f, 7.f}) {
        Rig r; r.set(GP_SYNC, 0); r.set(GP_PROBABILITY, 0); r.set(GP_PITCH, st);
        r.run(in, in, oL, oR);
        double want = 440.0 * std::pow(2.0, st / 12.0);
        double got = freq(oL);
        CHECK(std::fabs(got / want - 1.0) < 0.05, "pitch %+g: want %.1f got %.1f", st, want, got);
    }
}

static void test_freeze_grain() {
    std::printf("freeze & granular\n");
    std::vector<float> noise(48000), z(48000 * 2, 0.f), oL, oR;
    uint32_t s = 1;
    for (auto &v : noise) { s = s * 1664525u + 1013904223u; v = 0.4f * ((float)((int32_t)(s >> 8) - 8388608) / 8388608.f); }
    Rig r; r.set(GP_SYNC, 0); r.set(GP_PROBABILITY, 0);
    std::vector<float> o1, o2;
    r.run(noise, noise, o1, o2, 256);
    r.set(GP_FREEZE, 1);
    r.run(z, z, oL, oR, 256);   // silence in, freeze on
    double e1 = 0, e2 = 0, mx = 0;
    for (size_t i = 2000; i < 30000; ++i) e1 += std::fabs(oL[i]);
    for (size_t i = 60000; i < 90000; ++i) { e2 += std::fabs(oL[i]); mx = std::max(mx, (double)std::fabs(oL[i])); }
    CHECK(e1 > 500 && e2 > 500, "frozen texture sustained: %g %g", e1, e2);
    CHECK(mx < 2.0, "frozen peak %g", mx);
    r.set(GP_FREEZE, 0);
    r.run(z, z, oL, oR, 256);
    double tail = 0; for (size_t i = 80000; i < 90000; ++i) tail += std::fabs(oL[i]);
    CHECK(tail < 1e-6, "silent after release %g", tail);

    // granular cloud adds audio from history when input is silent
    Rig g; g.set(GP_SYNC, 0); g.set(GP_PROBABILITY, 0); g.set(GP_GRAIN, 1);
    g.run(noise, noise, o1, o2, 256);
    g.run(z, z, oL, oR, 256);
    double ge = 0; for (size_t i = 0; i < 20000; ++i) ge += std::fabs(oL[i]);
    CHECK(ge > 100, "grain cloud energy %g", ge);
}

static void test_host_sync() {
    std::printf("host sync\n");
    Rig r;
    baseSetup(r, 2, GE_MODE_REVERSE);
    r.set(GP_SYNC, 1);
    GStatus st;
    std::vector<float> in(480, 0.1f), o(480);
    // host at 90 BPM, beat 5.25 -> bar 1, slice 1 (1/4 slices), playing
    ge_set_host(r.e, 1, 90.0, 1, 5.25, 1);
    ge_process(r.e, in.data(), in.data(), o.data(), o.data(), 480);
    ge_get_status(r.e, &st);
    CHECK(std::fabs(st.tempo - 90.0) < 1e-9, "tempo %g", st.tempo);
    CHECK(st.slices == 4 && st.sliceIndex == 1 && st.hostSynced == 1, "slice %d/%d synced %d", st.sliceIndex, st.slices, st.hostSynced);
    CHECK(st.beat > 5.25 && st.beat < 5.27, "beat %g", st.beat);
    // transport stopped -> free-run with the host tempo, not locked
    ge_set_host(r.e, 1, 90.0, 1, 5.25, 0);
    ge_process(r.e, in.data(), in.data(), o.data(), o.data(), 480);
    ge_get_status(r.e, &st);
    CHECK(st.hostSynced == 0 && std::fabs(st.tempo - 90.0) < 1e-9, "stopped: synced %d tempo %g", st.hostSynced, st.tempo);
    // sync off ignores the host
    r.set(GP_SYNC, 0);
    ge_set_host(r.e, 1, 90.0, 1, 5.25, 1);
    ge_process(r.e, in.data(), in.data(), o.data(), o.data(), 480);
    ge_get_status(r.e, &st);
    CHECK(std::fabs(st.tempo - 120.0) < 1e-9 && st.hostSynced == 0, "sync off: tempo %g", st.tempo);

    // slice boundaries follow host beat: feed a ramp, host jumps backwards (loop) without crashing
    Rig q;
    baseSetup(q, 2, GE_MODE_REPEAT);
    q.set(GP_SYNC, 1);
    std::vector<float> big(2400), ob(2400);
    for (int blk = 0; blk < 400; ++blk) {
        double beat = std::fmod(blk * 2400.0 / SR * 2.0, 8.0);   // loops every 8 beats
        ge_set_host(q.e, 1, 120.0, 1, beat, 1);
        ge_process(q.e, big.data(), big.data(), ob.data(), ob.data(), 2400);
    }
    CHECK(true, "looped transport survived");
}

static void test_sampler() {
    std::printf("sampler\n");
    Rig r;
    CHECK(ge_load_demo(r.e) == 0, "demo");
    CHECK(ge_sample_frames(r.e) == (int64_t)std::llround(4.0 * 2 * 0.5 * 44100.0), "frames %lld", (long long)ge_sample_frames(r.e));
    std::vector<float> pk(64);
    CHECK(ge_sample_peaks(r.e, 64, pk.data()) == 0, "peaks");
    float mx = 0; for (float p : pk) mx = std::max(mx, p);
    CHECK(mx > 0.5f && mx <= 0.81f, "peak %g", mx);
    ge_sampler_enable(r.e, 1);
    // stopped -> silence
    std::vector<float> L(4800), R(4800);
    ge_process_sampler(r.e, L.data(), R.data(), 4800);
    float s = 0; for (float v : L) s += std::fabs(v);
    CHECK(s == 0.f, "silent while stopped");
    r.set(GP_PROBABILITY, 0);
    r.set(GP_SYNC, 0);
    ge_sampler_play(r.e, 1);
    std::vector<float> all;
    for (int i = 0; i < 48000 * 9 / 512; ++i) {
        ge_process_sampler(r.e, L.data(), R.data(), 512);
        all.insert(all.end(), L.begin(), L.begin() + 512);
    }
    float e = 0, m = 0; for (float v : all) { e += std::fabs(v); m = std::max(m, std::fabs(v)); }
    CHECK(e > 1000 && m <= 1.0f, "sampler output energy %g peak %g", e, m);
    GStatus st; ge_get_status(r.e, &st);
    CHECK(st.samplerPlaying == 1 && st.samplePos >= 0 && st.samplePos <= 1, "status");
    // the loop seam: first kick of pass 2 matches pass 1 (clean passthrough, internal clock)
    size_t loop = (size_t)(4.0 * SR);
    double d = 0; for (size_t i = 0; i < 4000; ++i) d = std::max(d, (double)std::fabs(all[i + 200] - all[i + 200 + loop]));
    CHECK(d < 0.02, "loop repeats identically (diff %g)", d);

    // loading from user data; invalid input rejected
    std::vector<float> mono(44100, 0.25f);
    CHECK(ge_load_sample(r.e, mono.data(), nullptr, (int64_t)mono.size(), 44100.0) == 0, "load mono");
    CHECK(ge_load_sample(r.e, nullptr, nullptr, 10, 44100.0) != 0, "reject null");
    CHECK(ge_load_sample(r.e, mono.data(), nullptr, 1, 44100.0) != 0, "reject tiny");
}

static void test_fuzz() {
    std::printf("fuzz (finite & bounded)\n");
    uint32_t s = 7;
    auto rnd = [&]() { s = s * 1664525u + 1013904223u; return (float)(s >> 8) / 16777216.f; };
    int bad = 0;
    float worst = 0;
    for (int trial = 0; trial < 60; ++trial) {
        Rig r;
        for (int p = 0; p < GP_COUNT; ++p) {
            GParamInfo pi; ge_param_info(p, &pi);
            if (p == GP_SYNC) continue;
            r.set(p, pi.minValue + rnd() * (pi.maxValue - pi.minValue));
        }
        r.set(GP_SYNC, 0);
        r.set(GP_PROBABILITY, 0.5f + 0.5f * rnd());
        r.set(GP_FEEDBACK, 0.92f);
        std::vector<float> in(48000 * 3), oL, oR;
        for (auto &v : in) v = (rnd() * 2.f - 1.f) * 0.9f;
        int block = 1 + (int)(rnd() * 1500);
        if (trial % 7 == 0) block = 1;
        if (trial % 7 == 0) in.resize(20000);
        r.run(in, in, oL, oR, block);
        for (size_t i = 0; i < oL.size(); ++i) {
            if (!std::isfinite(oL[i]) || !std::isfinite(oR[i])) { ++bad; break; }
            worst = std::max(worst, std::max(std::fabs(oL[i]), std::fabs(oR[i])));
        }
        // parameters change while running
        for (int k = 0; k < 20; ++k) { r.set((int)(rnd() * GP_COUNT), rnd()); r.run(std::vector<float>(1000, 0.3f), std::vector<float>(1000, 0.3f), oL, oR, 100); }
        for (float v : oL) if (!std::isfinite(v)) { ++bad; break; }
    }
    CHECK(bad == 0, "non-finite outputs in %d trials", bad);
    CHECK(worst < 6.0f, "worst peak %g", worst);
    std::printf("    worst peak %.3f\n", worst);

    // extreme tempos / host values
    Rig r;
    std::vector<float> in(4800, 0.2f), o(4800);
    double tempos[] = {-5, 0, 1e9, 29, 401};
    for (double t : tempos) {
        ge_set_host(r.e, 1, t, 1, t * 3.0, 1);
        ge_process(r.e, in.data(), in.data(), o.data(), o.data(), 4800);
    }
    ge_set_host(r.e, 1, 120, 1, NAN, 1);
    ge_process(r.e, in.data(), in.data(), o.data(), o.data(), 4800);
    ge_set_host(r.e, 1, 120, 1, -1e12, 1);
    ge_process(r.e, in.data(), in.data(), o.data(), o.data(), 4800);
    for (float v : o) if (!std::isfinite(v)) { ++bad; break; }
    CHECK(bad == 0, "host extremes");
    // NaN / inf input
    std::vector<float> nan(1000, NAN);
    ge_process(r.e, nan.data(), nan.data(), o.data(), o.data(), 1000);
    bool fin = true; for (int i = 0; i < 1000; ++i) if (!std::isfinite(o[i])) fin = false;
    CHECK(fin, "NaN input");
    // other sample rates
    for (double sr : {22050.0, 44100.0, 88200.0, 96000.0, 192000.0}) {
        GEngine *e = ge_create(sr);
        ge_set_param(e, GP_PROBABILITY, 1); ge_set_param(e, GP_SYNC, 0); ge_set_param(e, GP_MODE, GE_MODE_RANDOM);
        ge_set_param(e, GP_GRAIN, 0.5f); ge_set_param(e, GP_PITCH, 5);
        std::vector<float> x((size_t)(sr * 3), 0.3f), y(x.size());
        for (size_t i = 0; i < x.size(); ++i) x[i] = 0.5f * std::sin(0.03f * (float)i);
        ge_process(e, x.data(), x.data(), y.data(), y.data(), (int)x.size());
        bool ok = true; for (float v : y) if (!std::isfinite(v)) ok = false;
        CHECK(ok, "sample rate %g", sr);
        ge_destroy(e);
    }
}

static void test_swing_feedback() {
    std::printf("swing / feedback\n");
    Rig r;
    baseSetup(r, 3, GE_MODE_REPEAT);
    r.set(GP_SWING, 0.8f);
    r.set(GP_FEEDBACK, 0.9f);
    std::vector<float> in(48000 * 4), oL, oR;
    for (size_t i = 0; i < in.size(); ++i) in[i] = 0.6f * std::sin(0.02f * (float)i);
    r.run(in, in, oL, oR, 777);
    float mx = 0; bool fin = true;
    for (float v : oL) { fin &= std::isfinite(v); mx = std::max(mx, std::fabs(v)); }
    CHECK(fin && mx < 3.f, "swing+feedback peak %g", mx);
}

static void test_performance() {
    std::printf("performance\n");
    Rig r;
    baseSetup(r, 5, GE_MODE_RANDOM);
    r.set(GP_GRAIN, 0.7f); r.set(GP_PITCH, 3); r.set(GP_CRUSH, 0.6f); r.set(GP_RATE_REDUCE, 3);
    r.set(GP_CUTOFF, 4000); r.set(GP_HP_CUTOFF, 200); r.set(GP_RESONANCE, 0.5f); r.set(GP_FEEDBACK, 0.5f); r.set(GP_WIDTH, 1.4f);
    std::vector<float> in(48000 * 10), oL(in.size()), oR(in.size());
    for (size_t i = 0; i < in.size(); ++i) in[i] = 0.5f * std::sin(0.03f * (float)i);
    auto t0 = std::chrono::steady_clock::now();
    for (size_t i = 0; i < in.size(); i += 512) ge_process(r.e, &in[i], &in[i], &oL[i], &oR[i], (int)std::min<size_t>(512, in.size() - i));
    double sec = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    std::printf("    10 s of audio in %.3f s  ->  %.2f%% of one core (this machine, -O2)\n", sec, sec / 10.0 * 100.0);
    CHECK(sec < 3.0, "too slow: %g s", sec);
}


static std::vector<float> clickTrack(double bpm, double seconds, double rate, double offsetBeats = 0.0) {
    std::vector<float> x((size_t)(seconds * rate), 0.f);
    unsigned seed = 7;
    const double beat = 60.0 / bpm * rate;
    for (double pos = offsetBeats * beat; pos < (double)x.size(); pos += beat) {
        for (int i = 0; i < 1500 && (size_t)pos + i < x.size(); ++i) {
            seed = seed * 1664525u + 1013904223u;
            const float noise = ((seed >> 9) & 0xFFFF) / 32768.f - 1.f;
            x[(size_t)pos + i] += 0.8f * noise * std::exp(-i / 300.f);
        }
        // weaker off-beat
        const double off = pos + beat * 0.5;
        for (int i = 0; i < 800 && (size_t)off + i < x.size(); ++i) {
            seed = seed * 1664525u + 1013904223u;
            const float noise = ((seed >> 9) & 0xFFFF) / 32768.f - 1.f;
            x[(size_t)off + i] += 0.08f * noise * std::exp(-i / 200.f);
        }
    }
    return x;
}

static void test_tempo_detect() {
    std::printf("tempo detection\n");
    Rig r;
    double bpm = 0; int bars = 0;
    CHECK(ge_load_demo(r.e) == 0, "demo");
    CHECK(ge_detect_tempo(r.e, &bpm, &bars) == 0, "demo detect");
    CHECK(std::fabs(bpm - 120.0) < 0.5 && bars == 2, "demo: %g bpm %d bars", bpm, bars);

    // exact loops: 8 bars at 100 BPM = 19.2 s ; 4 bars at 140 BPM ; 2 bars at 90 BPM
    struct C { double bpm; int bars; } loops[] = {{100, 8}, {140, 4}, {90, 2}, {128, 4}};
    for (auto &c : loops) {
        const double rate = 44100.0;
        auto x = clickTrack(c.bpm, c.bars * 240.0 / c.bpm, rate);
        CHECK(ge_load_sample(r.e, x.data(), x.data(), (int64_t)x.size(), rate) == 0, "load");
        const int rc = ge_detect_tempo(r.e, &bpm, &bars);
        CHECK(rc == 0 && std::fabs(bpm - c.bpm) < 0.6 && bars == c.bars,
              "loop %g bpm/%d bars -> rc %d, %g bpm %d bars", c.bpm, c.bars, rc, bpm, bars);
    }
    // not a whole-bar length: free estimate within 2 %
    double frees[] = {137.0, 105.0, 80.0};
    for (double f : frees) {
        const double rate = 48000.0;
        auto x = clickTrack(f, 23.3, rate);
        CHECK(ge_load_sample(r.e, x.data(), x.data(), (int64_t)x.size(), rate) == 0, "load");
        const int rc = ge_detect_tempo(r.e, &bpm, &bars);
        CHECK(rc == 0 && std::fabs(bpm - f) / f < 0.02, "free %g -> rc %d, %g", f, rc, bpm);
    }
    // silence and too-short input are refused
    std::vector<float> z(44100 * 5, 0.f);
    ge_load_sample(r.e, z.data(), z.data(), (int64_t)z.size(), 44100.0);
    CHECK(ge_detect_tempo(r.e, &bpm, &bars) != 0, "silence refused");
    std::vector<float> sh(1000, 0.1f);
    ge_load_sample(r.e, sh.data(), sh.data(), (int64_t)sh.size(), 44100.0);
    CHECK(ge_detect_tempo(r.e, &bpm, &bars) != 0, "short refused");
}

static void test_step_modes() {
    std::printf("per-step effects\n");
    // 1/16 slices over a bar: step 1 -> Reverse, others off. Event kind map: Reverse = 4.
    Rig r;
    ge_load_demo(r.e);
    r.set(GP_DIVISION, 4); r.set(GP_PROBABILITY, 1.f); r.set(GP_MODE, GE_MODE_BEAT_CUT);
    r.allSteps(false);
    r.set(GP_STEP0 + 0, 1.f); r.set(GP_STEP0 + 4, 1.f);
    r.set(GP_STEPMODE0 + 0, GE_MODE_REVERSE + 1);   // step 1: reverse
    // step 5 follows Main (beat cut)
    ge_sampler_enable(r.e, 1);
    ge_sampler_play(r.e, 1);
    std::vector<float> L(4096), R(4096);
    int seen[16] = {0};
    for (int blk = 0; blk < 700; ++blk) {
        ge_process_sampler(r.e, L.data(), R.data(), 512);
        int kinds[64]; float a[64], b[64];
        ge_get_scope(r.e, a, b, kinds);
        for (int k = 0; k < 16; ++k) if (kinds[k] > 0) seen[kinds[k]] = 1;
    }
    CHECK(seen[4] == 1, "step with reverse override produced a reverse event");
    CHECK(seen[1] == 1, "step following main produced a beat-cut event");
    CHECK(seen[2] == 0 && seen[3] == 0 && seen[5] == 0 && seen[6] == 0 && seen[7] == 0 && seen[8] == 0, "no other effects");
    // param metadata
    GParamInfo info;
    CHECK(ge_param_info(GP_STEPMODE0, &info) == 0 && info.kind == GE_KIND_INDEXED && info.valueStringCount == 10 &&
          info.maxValue == 9.f && info.defaultValue == 0.f, "stepMode info");
}

int main() {
    test_params();
    test_transparent();
    test_reverse();
    test_repeat();
    test_stutter();
    test_shuffle();
    test_cut_roll_tape();
    test_pattern_gate();
    test_sound_chain();
    test_pitch();
    test_freeze_grain();
    test_host_sync();
    test_sampler();
    test_tempo_detect();
    test_step_modes();
    test_swing_feedback();
    test_fuzz();
    test_performance();
    std::printf("\n%d checks passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
