/*
 * gLiTcHeR audio engine. (c) SMPSR Audio, MIT licence.
 *
 * Signal flow (per sample):
 *   input -> capture ring buffer (with feedback of recirculated glitch audio)
 *         -> beat clock (host or internal) -> slice scheduler -> glitch event
 *         -> granular cloud -> pitch shifter -> bit crusher -> sample-rate
 *            reducer -> high-pass / low-pass SVF -> stereo width -> soft limit
 *         -> dry/wet mix -> output gain
 *
 * Slices are bar-aligned: slice k of bar b starts at a known position in the
 * capture ring, so "play slice j now" is just a read at a remembered address.
 * Events that need a *complete* slice (repeat, reverse, roll, shuffle) use the
 * previous slice / the previous bar, so they are delayed by at most one slice,
 * exactly like any live beat-repeat.
 */
#include "GlitcherEngine.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <vector>

namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr int kMaxSlices = 64;
constexpr int kSteps = 16;
constexpr int kGrains = 8;
constexpr int kXF = 64;              // event cross-fade, samples
constexpr double kRingSeconds = 16.0;
constexpr double kFreezeSeconds = 0.5;
constexpr int kHannSize = 1024;
constexpr int kDemoBars = 2;

enum Kind { K_PASS = 0, K_CUT, K_REPEAT, K_STUTTER, K_REVERSE, K_ROLL, K_SHUFFLE, K_TAPE, K_FREEZE };

const char *const kModeNames[GE_MODE_COUNT] = {
    "Beat Cut", "Repeat", "Stutter", "Reverse", "Roll", "Shuffle", "Tape Stop", "Freeze", "Random"};
const char *const kDivNames[7] = {"1/1", "1/2", "1/4", "1/8", "1/16", "1/32", "1/64"};

struct PDef {
    const char *id;
    const char *name;
    float mn, mx, df;
    int kind;
};

const char *const kStepIds[kSteps] = {"step1", "step2", "step3", "step4", "step5", "step6", "step7", "step8",
                                       "step9", "step10", "step11", "step12", "step13", "step14", "step15", "step16"};
const char *const kStepModeIds[kSteps] = {"stepMode1", "stepMode2", "stepMode3", "stepMode4", "stepMode5", "stepMode6",
                                           "stepMode7", "stepMode8", "stepMode9", "stepMode10", "stepMode11",
                                           "stepMode12", "stepMode13", "stepMode14", "stepMode15", "stepMode16"};
const char *const kStepModeNames[kSteps] = {"Step 1 effect", "Step 2 effect", "Step 3 effect", "Step 4 effect",
                                             "Step 5 effect", "Step 6 effect", "Step 7 effect", "Step 8 effect",
                                             "Step 9 effect", "Step 10 effect", "Step 11 effect", "Step 12 effect",
                                             "Step 13 effect", "Step 14 effect", "Step 15 effect", "Step 16 effect"};
const char *const kStepModeValues[GE_MODE_COUNT + 1] = {"Main", "Beat Cut", "Repeat", "Stutter", "Reverse", "Roll",
                                                         "Shuffle", "Tape Stop", "Freeze", "Random"};
const char *const kStepNames[kSteps] = {"Step 1", "Step 2", "Step 3", "Step 4", "Step 5", "Step 6", "Step 7", "Step 8",
                                         "Step 9", "Step 10", "Step 11", "Step 12", "Step 13", "Step 14", "Step 15", "Step 16"};

PDef defOf(int i) {
    switch (i) {
        case GP_MIX: return {"mix", "Dry/Wet", 0, 1, 1, GE_KIND_CONTINUOUS};
        case GP_BPM: return {"bpm", "BPM", 30, 300, 120, GE_KIND_CONTINUOUS};
        case GP_DIVISION: return {"division", "Slice division", 0, 6, 3, GE_KIND_INDEXED};
        case GP_PROBABILITY: return {"probability", "Probability", 0, 1, 0.65f, GE_KIND_CONTINUOUS};
        case GP_DENSITY: return {"density", "Density", 0, 1, 0.8f, GE_KIND_CONTINUOUS};
        case GP_MODE: return {"mode", "Mode", 0, GE_MODE_COUNT - 1, 0, GE_KIND_INDEXED};
        case GP_FEEDBACK: return {"feedback", "Feedback", 0, 0.92f, 0.1f, GE_KIND_CONTINUOUS};
        case GP_CRUSH: return {"crush", "Bit reduction", 0.02f, 1, 1, GE_KIND_CONTINUOUS};
        case GP_RATE_REDUCE: return {"rateReduce", "Sample-rate reduction", 1, 64, 1, GE_KIND_CONTINUOUS};
        case GP_CUTOFF: return {"cutoff", "Low-pass cutoff", 40, 20000, 20000, GE_KIND_CONTINUOUS};
        case GP_OUTPUT: return {"output", "Output", 0, 2, 1, GE_KIND_CONTINUOUS};
        case GP_RESONANCE: return {"resonance", "Resonance", 0, 1, 0, GE_KIND_CONTINUOUS};
        case GP_HP_CUTOFF: return {"hpCutoff", "High-pass cutoff", 20, 8000, 20, GE_KIND_CONTINUOUS};
        case GP_PITCH: return {"pitch", "Pitch", -12, 12, 0, GE_KIND_CONTINUOUS};
        case GP_GRAIN: return {"grain", "Granular", 0, 1, 0, GE_KIND_CONTINUOUS};
        case GP_GRAIN_SIZE: return {"grainSize", "Grain size", 10, 250, 80, GE_KIND_CONTINUOUS};
        case GP_SWING: return {"swing", "Swing", 0, 1, 0, GE_KIND_CONTINUOUS};
        case GP_WIDTH: return {"width", "Stereo width", 0, 2, 1, GE_KIND_CONTINUOUS};
        case GP_FREEZE: return {"freeze", "Freeze", 0, 1, 0, GE_KIND_TOGGLE};
        case GP_SYNC: return {"sync", "Host sync", 0, 1, 1, GE_KIND_TOGGLE};
        default: break;
    }
    int s = i - GP_STEP0;
    if (s >= 0 && s < kSteps) return {kStepIds[s], kStepNames[s], 0, 1, 1, GE_KIND_TOGGLE};
    s = i - GP_STEPMODE0;
    if (s >= 0 && s < kSteps) return {kStepModeIds[s], kStepModeNames[s], 0, (float)GE_MODE_COUNT, 0, GE_KIND_INDEXED};
    return {"", "", 0, 1, 0, GE_KIND_CONTINUOUS};
}

inline float clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }
inline double clampd(double v, double lo, double hi) { return v < lo ? lo : (v > hi ? hi : v); }
inline int64_t floorDiv(int64_t a, int64_t b) {
    int64_t q = a / b;
    if ((a % b != 0) && ((a < 0) != (b < 0))) --q;
    return q;
}

struct Smooth {
    float v = 0.f;
    inline float tick(float target, float a) {
        v += (target - v) * a;
        return v;
    }
};

struct SVF {
    float ic1 = 0.f, ic2 = 0.f;
    inline void reset() { ic1 = ic2 = 0.f; }
};

struct Grain {
    bool on = false;
    int src = 0;       // 0 = capture ring (absolute position), 1 = freeze buffer (index)
    double pos = 0.0;  // start position
    double speed = 1.0;
    int age = 0, len = 1;
    float gl = 1.f, gr = 1.f;
};

struct Sample {
    std::vector<float> l, r;
    double rate = 44100.0;
    int64_t frames = 0;
};

struct Event {
    int kind = K_PASS;
    int64_t startAbs = 0;   // write position at slice start
    double len = 1.0;       // nominal slice length (samples)
    int64_t srcStart = 0;   // source region for repeat / reverse / roll / shuffle
    int64_t srcLen = 0;
    int64_t runStart = 0;   // repeat run start
    int64_t cutLen = 0;
    int64_t micro = 1;
    int rollE = 0;
};

struct Config {
    float mix = 1, bpm = 120, probability = .65f, density = .8f, feedback = .1f, crush = 1, rateReduce = 1;
    float cutoff = 20000, output = 1, resonance = 0, hp = 20, pitch = 0, grain = 0, grainMs = 80, swing = 0, width = 1;
    int mode = 0, slices = 8;
    bool freeze = false, sync = true;
    bool steps[kSteps];
    int stepMode[kSteps];   // 0 = follow `mode`, 1.. = mode + 1
};

}  // namespace

struct GEngine {
    double sr = 48000.0;
    std::atomic<float> prm[GP_COUNT];
    Config cfg;

    // capture ring
    std::vector<float> ring[2];
    int64_t cap = 0;
    int64_t wpos = 0;

    // freeze window
    std::vector<float> fz[2];
    int fzLen = 0;
    bool manualFz = false;

    // grain cloud
    Grain grains[kGrains];
    int grainCountdown = 0;

    // pitch shifter
    std::vector<float> pb[2];
    int pmask = 0, pw = 0;
    double pphase = 0.0;
    int pWin = 2048;
    Smooth pitchS, pmixS;

    // timeline
    double beat = 0.0, beatInc = 0.0, tempo = 120.0;
    bool hostLocked = false;
    bool hostHasTempo = false, hostHasBeat = false, hostPlaying = false;
    double hostTempo = 120.0, hostBeat = 0.0;
    int lastSlices = 0;

    // slicer state
    int64_t curIdx = INT64_MIN;
    int64_t curBar = INT64_MIN;
    int curK = 0;
    int64_t curStartAbs = 0;
    int64_t prevS = 0, prevLen = 0;
    bool prevValid = false;
    int64_t sliceStart[kMaxSlices];
    int64_t sliceLen[kMaxSlices];
    bool sliceComplete[kMaxSlices];
    int perm[kMaxSlices];
    Event ev;
    int xfLeft = 0;
    float xfFromL = 0, xfFromR = 0;
    float lastEvL = 0, lastEvR = 0;
    uint32_t rng = 0x9E3779B9u;

    // wet chain
    Smooth mixS, outS, cutS, hpS, resS, widthS, grainS;
    SVF lpL, lpR, hpL, hpR;
    float lpA1 = 0, lpA2 = 0, lpA3 = 0, lpK = 1, hpA1 = 0, hpA2 = 0, hpA3 = 0, hpK = 1;
    int coefCount = 0;
    float srHoldL = 0, srHoldR = 0;
    double srPhase = 1e9;
    float smA = 0.002f;
    float hann[kHannSize + 1];

    // sampler
    std::atomic_flag sampleBusy = ATOMIC_FLAG_INIT;
    Sample sample;
    std::vector<float> peaks;  // 2048 bins, main thread only
    bool samplerOn = false;
    std::atomic<bool> samplerPlay{false};
    std::atomic<bool> restartReq{false};
    bool samplerWasPlaying = false;
    double samplePosFrames = 0.0;
    std::atomic<float> samplePosNorm{0.f};

    // display
    std::atomic<float> scopeIn[64], scopeOut[64];
    std::atomic<int> sliceKind[kMaxSlices];
    int lastBin = -1;
    std::atomic<int> stIdx{0}, stStep{0}, stKind{0}, stSynced{0}, stSlices{8};
    std::atomic<double> stTempo{120.0}, stBeat{0.0};
    std::atomic<float> inLevel{0.f}, outLevel{0.f};
    float inPk = 0, outPk = 0;

    bool prepared = false;

    // ------------------------------------------------------------------
    GEngine() {
        for (int i = 0; i < GP_COUNT; ++i) prm[i].store(defOf(i).df, std::memory_order_relaxed);
        for (int i = 0; i < 64; ++i) {
            scopeIn[i].store(0.f, std::memory_order_relaxed);
            scopeOut[i].store(0.f, std::memory_order_relaxed);
        }
        for (int i = 0; i < kMaxSlices; ++i) sliceKind[i].store(0, std::memory_order_relaxed);
        for (int i = 0; i <= kHannSize; ++i) hann[i] = 0.5f - 0.5f * std::cos(2.0 * kPi * i / kHannSize);
        sampleBusy.clear();
    }

    // ---- random ----
    inline uint32_t rnd() {
        rng ^= rng << 13;
        rng ^= rng >> 17;
        rng ^= rng << 5;
        return rng;
    }
    inline float rnd01() { return (float)(rnd() & 0x00FFFFFFu) * (1.0f / 16777216.0f); }

    // ---- setup ----
    void prepare(double rate) {
        sr = clampd(rate, 8000.0, 384000.0);
        cap = (int64_t)std::ceil(kRingSeconds * sr) + 8;
        for (int c = 0; c < 2; ++c) {
            ring[c].assign((size_t)cap, 0.f);
            fz[c].assign((size_t)(kFreezeSeconds * sr) + 8, 0.f);
        }
        int want = (int)std::ceil(0.25 * sr);
        int sz = 1;
        while (sz < want) sz <<= 1;
        for (int c = 0; c < 2; ++c) pb[c].assign((size_t)sz, 0.f);
        pmask = sz - 1;
        pWin = (int)(0.06 * sr);
        if (pWin > sz / 2) pWin = sz / 2;
        smA = (float)(1.0 - std::exp(-1.0 / (0.01 * sr)));
        prepared = true;
        reset();
    }

    void reset() {
        if (!prepared) return;
        for (int c = 0; c < 2; ++c) {
            std::fill(ring[c].begin(), ring[c].end(), 0.f);
            std::fill(pb[c].begin(), pb[c].end(), 0.f);
            std::fill(fz[c].begin(), fz[c].end(), 0.f);
        }
        wpos = 0;
        pw = 0;
        pphase = 0.0;
        fzLen = 0;
        manualFz = false;
        for (auto &g : grains) g.on = false;
        grainCountdown = 0;
        curIdx = INT64_MIN;
        curBar = INT64_MIN;
        prevValid = false;
        for (int i = 0; i < kMaxSlices; ++i) {
            sliceStart[i] = 0;
            sliceLen[i] = 0;
            sliceComplete[i] = false;
            perm[i] = i;
            sliceKind[i].store(0, std::memory_order_relaxed);
        }
        ev = Event();
        xfLeft = 0;
        xfFromL = xfFromR = lastEvL = lastEvR = 0.f;
        lpL.reset(); lpR.reset(); hpL.reset(); hpR.reset();
        srHoldL = srHoldR = 0.f;
        srPhase = 1e9;
        coefCount = 0;
        lastBin = -1;
        lastSlices = 0;
        beat = 0.0;
        inPk = outPk = 0.f;
        // smoothers start at their targets on the next block
        mixS.v = -1.f;
    }

    // ---- ring access ----
    inline float rd(int c, int64_t p) const {
        if (p < 0) return 0.f;
        return ring[c][(size_t)(p % cap)];
    }
    inline float rdi(int c, double p) const {
        if (p < 0.0) return 0.f;
        int64_t i = (int64_t)p;
        float f = (float)(p - (double)i);
        float a = ring[c][(size_t)(i % cap)];
        float b = ring[c][(size_t)((i + 1) % cap)];
        return a + (b - a) * f;
    }
    // loop of `len` samples starting at `start`; `idx` counts samples since the loop began.
    // After the first pass the first XF samples cross-fade with the audio that follows the loop end.
    inline void loopRead(int64_t start, int64_t len, int64_t idx, float xl, float xr, float &ol, float &orr) const {
        int64_t m = idx % len;
        float a0 = rd(0, start + m), a1 = rd(1, start + m);
        int64_t xf = std::min<int64_t>(kXF, len / 4);
        if (idx >= len && m < xf) {
            int64_t p2 = start + len + m;
            float b0, b1;
            if (p2 >= wpos) { b0 = xl; b1 = xr; }
            else { b0 = rd(0, p2); b1 = rd(1, p2); }
            float g = (float)m / (float)xf;
            a0 = a0 * g + b0 * (1.f - g);
            a1 = a1 * g + b1 * (1.f - g);
        }
        ol = a0;
        orr = a1;
    }
    inline bool ringOk(int64_t start, int64_t extra) const { return start >= 0 && (wpos - start) + extra < cap - 16; }

    // ---- config ----
    void snapshot() {
        auto P = [&](int i) { return prm[i].load(std::memory_order_relaxed); };
        cfg.mix = P(GP_MIX);
        cfg.bpm = clampf(P(GP_BPM), 30.f, 300.f);
        cfg.probability = P(GP_PROBABILITY);
        cfg.density = P(GP_DENSITY);
        cfg.feedback = clampf(P(GP_FEEDBACK), 0.f, 0.92f);
        cfg.crush = P(GP_CRUSH);
        cfg.rateReduce = P(GP_RATE_REDUCE);
        cfg.cutoff = P(GP_CUTOFF);
        cfg.output = P(GP_OUTPUT);
        cfg.resonance = P(GP_RESONANCE);
        cfg.hp = P(GP_HP_CUTOFF);
        cfg.pitch = P(GP_PITCH);
        cfg.grain = P(GP_GRAIN);
        cfg.grainMs = P(GP_GRAIN_SIZE);
        cfg.swing = P(GP_SWING);
        cfg.width = P(GP_WIDTH);
        cfg.mode = (int)std::lround(clampf(P(GP_MODE), 0.f, (float)(GE_MODE_COUNT - 1)));
        int d = (int)std::lround(clampf(P(GP_DIVISION), 0.f, 6.f));
        cfg.slices = 1 << d;
        cfg.freeze = P(GP_FREEZE) > 0.5f;
        cfg.sync = P(GP_SYNC) > 0.5f;
        for (int i = 0; i < kSteps; ++i) {
            cfg.steps[i] = P(GP_STEP0 + i) > 0.5f;
            cfg.stepMode[i] = (int)std::lround(clampf(P(GP_STEPMODE0 + i), 0.f, (float)GE_MODE_COUNT));
        }
    }

    void beginBlock() {
        snapshot();
        if (mixS.v < 0.f) {  // first block after reset: jump smoothers to targets
            mixS.v = cfg.mix; outS.v = cfg.output; cutS.v = cfg.cutoff; hpS.v = cfg.hp;
            resS.v = cfg.resonance; widthS.v = cfg.width; grainS.v = cfg.grain; pitchS.v = cfg.pitch;
            pmixS.v = std::fabs(cfg.pitch) > 0.01f ? 1.f : 0.f;
        }
        if (cfg.slices != lastSlices) {  // slice grid changed: forget remembered slices
            lastSlices = cfg.slices;
            curIdx = INT64_MIN;
            curBar = INT64_MIN;
            prevValid = false;
            for (int i = 0; i < kMaxSlices; ++i) { sliceComplete[i] = false; perm[i] = i; }
            if (ev.kind != K_FREEZE) ev.kind = K_PASS;
        }
        double t = cfg.bpm;
        if (cfg.sync && hostHasTempo && hostTempo >= 20.0 && hostTempo <= 400.0) t = hostTempo;
        tempo = t;
        beatInc = tempo / (60.0 * sr);
        hostLocked = cfg.sync && hostHasBeat && hostPlaying;
        if (hostLocked) beat = hostBeat;
        if (!(beat == beat) || std::fabs(beat) > 1e9) beat = 0.0;

        if (cfg.freeze && !manualFz) startFreeze(true);
        if (!cfg.freeze && manualFz) { manualFz = false; ev.kind = K_PASS; xfLeft = kXF; xfFromL = lastEvL; xfFromR = lastEvR; }
    }

    // ---- freeze ----
    void captureFreeze(int64_t winLen) {
        int64_t maxLen = (int64_t)fz[0].size() - 8;
        winLen = std::min<int64_t>(std::min<int64_t>(winLen, maxLen), wpos);
        if (winLen < 512) { fzLen = 0; return; }
        for (int c = 0; c < 2; ++c)
            for (int64_t i = 0; i < winLen; ++i) fz[c][(size_t)i] = rd(c, wpos - winLen + i);
        fzLen = (int)winLen;
        for (auto &g : grains) g.on = false;
        grainCountdown = 0;
    }
    void startFreeze(bool manual) {
        double L = (double)ev.len;
        int64_t win = (int64_t)clampd(L, 0.05 * sr, kFreezeSeconds * sr);
        captureFreeze(win);
        if (fzLen == 0) return;
        if (manual) {
            manualFz = true;
            ev.kind = K_FREEZE;
            xfLeft = kXF; xfFromL = lastEvL; xfFromR = lastEvR;
        }
    }

    // ---- slice scheduler ----
    inline void locate(double b, int N, double sw, int64_t &idx, double &durFactor) const {
        double u = b * (double)N / 4.0;
        if (N >= 2 && sw > 0.0) {
            double a = 0.5 + sw * 0.25;
            double p = std::floor(u * 0.5);
            double v = u * 0.5 - p;
            if (v < a) { idx = 2 * (int64_t)p; durFactor = 2.0 * a; }
            else { idx = 2 * (int64_t)p + 1; durFactor = 2.0 * (1.0 - a); }
        } else {
            idx = (int64_t)std::floor(u);
            durFactor = 1.0;
        }
    }

    void regenPerm(int N) {
        for (int i = 0; i < N; ++i) perm[i] = i;
        float amount = clampf(cfg.density, 0.15f, 1.f);
        for (int i = 0; i < N; ++i)
            if (rnd01() < amount) std::swap(perm[i], perm[(int)(rnd() % (uint32_t)N)]);
    }

    int pickRandomKind() {
        static const int kinds[7] = {K_CUT, K_REPEAT, K_STUTTER, K_REVERSE, K_ROLL, K_SHUFFLE, K_TAPE};
        return kinds[rnd() % 7u];
    }

    void onSliceStart(int64_t idx, double durFactor) {
        const int N = cfg.slices;
        const int64_t bar = floorDiv(idx, N);
        const int k = (int)(idx - bar * (int64_t)N);

        // close the slice that just ended
        bool contiguous = (curIdx != INT64_MIN) && (idx == curIdx + 1);
        if (curIdx != INT64_MIN) {
            sliceLen[curK] = wpos - curStartAbs;
            sliceComplete[curK] = contiguous;
        }
        prevS = curStartAbs;
        prevLen = wpos - curStartAbs;
        prevValid = contiguous && prevLen >= 128;

        curIdx = idx;
        curK = k;
        curStartAbs = wpos;
        sliceStart[k] = wpos;
        sliceComplete[k] = false;
        if (bar != curBar) { curBar = bar; regenPerm(N); }

        const double L = (4.0 / (double)N) * durFactor / beatInc;  // nominal samples
        const int prevKind = ev.kind;
        const bool prevRun = (prevKind == K_REPEAT || prevKind == K_FREEZE) && contiguous;

        const int step = (k * kSteps) / N;
        int kind = K_PASS;
        bool fire = cfg.steps[step] && rnd01() < cfg.probability;
        if (fire) {
            const int stepSel = cfg.stepMode[step];
            const int useMode = stepSel == 0 ? cfg.mode : stepSel - 1;
            switch (useMode) {
                case GE_MODE_BEAT_CUT: kind = K_CUT; break;
                case GE_MODE_REPEAT: kind = K_REPEAT; break;
                case GE_MODE_STUTTER: kind = K_STUTTER; break;
                case GE_MODE_REVERSE: kind = K_REVERSE; break;
                case GE_MODE_ROLL: kind = K_ROLL; break;
                case GE_MODE_SHUFFLE: kind = K_SHUFFLE; break;
                case GE_MODE_TAPE_STOP: kind = K_TAPE; break;
                case GE_MODE_FREEZE: kind = K_FREEZE; break;
                default: kind = pickRandomKind(); break;
            }
        }
        if (manualFz) kind = K_FREEZE;

        Event n;
        n.kind = kind;
        n.startAbs = wpos;
        n.len = std::max(L, 32.0);
        bool continuing = false;

        switch (kind) {
            case K_CUT: {
                int e = (int)(rnd01() * (1.f + 3.f * cfg.density));
                if (e > 3) e = 3;
                if ((k & 1) && e < 3 && rnd01() < 0.5f) ++e;
                n.cutLen = std::max<int64_t>(32, (int64_t)(n.len / (double)(1 << e)));
                break;
            }
            case K_REPEAT: {
                if (prevRun && prevKind == K_REPEAT && ev.srcLen >= 128 && ringOk(ev.srcStart, ev.srcLen + kXF)) {
                    n.srcStart = ev.srcStart; n.srcLen = ev.srcLen; n.runStart = ev.runStart;
                    continuing = true;
                } else if (prevValid && ringOk(prevS, prevLen + kXF)) {
                    n.srcStart = prevS; n.srcLen = prevLen; n.runStart = wpos;
                } else kind = K_PASS;
                break;
            }
            case K_STUTTER: {
                int divs = 2 << (int)(cfg.density * 3.999f);
                n.micro = std::max<int64_t>(48, (int64_t)(n.len / (double)divs));
                break;
            }
            case K_REVERSE: {
                if (prevValid && ringOk(prevS, prevLen)) { n.srcStart = prevS; n.srcLen = prevLen; }
                else kind = K_PASS;
                break;
            }
            case K_ROLL: {
                if (prevValid && ringOk(prevS, prevLen)) { n.srcStart = prevS; n.srcLen = prevLen; n.rollE = cfg.density > 0.5f ? 1 : 0; }
                else kind = K_PASS;
                break;
            }
            case K_SHUFFLE: {
                int j = perm[k];
                if (j != k && sliceComplete[j] && sliceLen[j] >= 128 && ringOk(sliceStart[j], sliceLen[j])) {
                    n.srcStart = sliceStart[j]; n.srcLen = sliceLen[j];
                } else kind = K_PASS;
                break;
            }
            case K_FREEZE: {
                if (manualFz || (prevRun && prevKind == K_FREEZE && fzLen > 0)) {
                    continuing = fzLen > 0;
                    if (!continuing) kind = K_PASS;
                } else {
                    int64_t win = (int64_t)clampd(prevValid ? (double)prevLen : L, 0.05 * sr, kFreezeSeconds * sr);
                    captureFreeze(win);
                    if (fzLen == 0) kind = K_PASS;
                }
                break;
            }
            default: break;
        }
        n.kind = kind;
        if (kind != prevKind || !continuing) {
            if (!(kind == K_PASS && prevKind == K_PASS)) {
                xfLeft = kXF;
                xfFromL = lastEvL;
                xfFromR = lastEvR;
            }
        }
        ev = n;
        sliceKind[k].store(kind, std::memory_order_relaxed);
    }

    // ---- grains ----
    void spawnGrain(bool fromFreeze) {
        Grain *g = nullptr;
        for (auto &x : grains) if (!x.on) { g = &x; break; }
        if (!g) return;
        double glen = clampd(cfg.grainMs * 0.001 * sr, 256.0, 0.25 * sr);
        float r = rnd01();
        float sprinkle = fromFreeze ? 0.25f : 0.3f * clampf(cfg.grain, 0.f, 1.f);
        double speed = 1.0;
        if (r < sprinkle * 0.5f) speed = 2.0;
        else if (r < sprinkle) speed = 0.5;
        if (fromFreeze) {
            if (fzLen < 600) return;
            glen = std::min(glen, ((double)fzLen - 4.0) / speed);
            if (glen < 128.0) return;
            g->src = 1;
            g->pos = (double)rnd01() * ((double)fzLen - 4.0 - speed * glen);
            if (g->pos < 0.0) g->pos = 0.0;
        } else {
            double offset = 2.0 * glen + (double)rnd01() * 0.25 * sr;
            if ((double)wpos < offset + 4.0 || offset + 2.0 * glen + 8.0 > (double)cap) return;
            g->src = 0;
            g->pos = (double)wpos - offset;
        }
        g->speed = speed;
        g->age = 0;
        g->len = (int)glen;
        float th = (0.5f + 0.5f * (rnd01() * 2.f - 1.f) * 0.6f) * (float)(kPi * 0.5);
        g->gl = std::cos(th) * 1.4142f;
        g->gr = std::sin(th) * 1.4142f;
        g->on = true;
    }

    inline void grainCloud(bool fromFreeze, float &ol, float &orr) {
        double glen = clampd(cfg.grainMs * 0.001 * sr, 256.0, 0.25 * sr);
        if (--grainCountdown <= 0) {
            spawnGrain(fromFreeze);
            grainCountdown = (int)(glen * 0.25 * (0.75 + 0.5 * rnd01()));
            if (grainCountdown < 16) grainCountdown = 16;
        }
        float sl = 0.f, sr_ = 0.f;
        for (auto &g : grains) {
            if (!g.on) continue;
            float ph = (float)g.age / (float)g.len;
            float fi = ph * kHannSize;
            int i0 = (int)fi;
            float w = hann[i0] + (hann[i0 + 1] - hann[i0]) * (fi - (float)i0);
            double p = g.pos + g.speed * (double)g.age;
            float a, b;
            if (g.src == 1) {
                int64_t i = (int64_t)p;
                if (i < 0) i = 0;
                if (i >= (int64_t)fzLen - 1) i = (int64_t)fzLen - 2;
                float f = (float)(p - (double)i);
                a = fz[0][(size_t)i] + (fz[0][(size_t)i + 1] - fz[0][(size_t)i]) * f;
                b = fz[1][(size_t)i] + (fz[1][(size_t)i + 1] - fz[1][(size_t)i]) * f;
            } else {
                a = rdi(0, p);
                b = rdi(1, p);
            }
            float m = 0.5f * (a + b);
            sl += m * w * g.gl;
            sr_ += m * w * g.gr;
            if (++g.age >= g.len) g.on = false;
        }
        ol = sl * 0.55f;
        orr = sr_ * 0.55f;
    }

    // ---- filters ----
    void updateCoefs() {
        float fcL = clampf(cutS.v, 40.f, (float)(0.45 * sr));
        float fcH = clampf(hpS.v, 20.f, (float)(0.45 * sr));
        float q = 0.7071f + clampf(resS.v, 0.f, 1.f) * 9.0f;
        float gL = std::tan((float)(kPi * fcL / sr));
        lpK = 1.f / q;
        lpA1 = 1.f / (1.f + gL * (gL + lpK));
        lpA2 = gL * lpA1;
        lpA3 = gL * lpA2;
        float gH = std::tan((float)(kPi * fcH / sr));
        hpK = 1.4142f;
        hpA1 = 1.f / (1.f + gH * (gH + hpK));
        hpA2 = gH * hpA1;
        hpA3 = gH * hpA2;
    }
    static inline float svfLow(SVF &s, float v0, float a1, float a2, float a3) {
        float v3 = v0 - s.ic2;
        float v1 = a1 * s.ic1 + a2 * v3;
        float v2 = s.ic2 + a2 * s.ic1 + a3 * v3;
        s.ic1 = 2.f * v1 - s.ic1;
        s.ic2 = 2.f * v2 - s.ic2;
        if (std::fabs(s.ic1) < 1e-20f) s.ic1 = 0.f;
        if (std::fabs(s.ic2) < 1e-20f) s.ic2 = 0.f;
        return v2;
    }
    static inline float svfHigh(SVF &s, float v0, float k, float a1, float a2, float a3) {
        float v3 = v0 - s.ic2;
        float v1 = a1 * s.ic1 + a2 * v3;
        float v2 = s.ic2 + a2 * s.ic1 + a3 * v3;
        s.ic1 = 2.f * v1 - s.ic1;
        s.ic2 = 2.f * v2 - s.ic2;
        if (std::fabs(s.ic1) < 1e-20f) s.ic1 = 0.f;
        if (std::fabs(s.ic2) < 1e-20f) s.ic2 = 0.f;
        return v0 - k * v1 - v2;
    }

    // ---- pitch shifter (two crossfaded delay taps) ----
    inline void pitchTaps(double ratio, float &ol, float &orr) {
        const double W = (double)pWin;
        pphase += (1.0 - ratio) / W;
        pphase -= std::floor(pphase);
        double p1 = pphase, p2 = pphase + 0.5;
        if (p2 >= 1.0) p2 -= 1.0;
        float g1 = hann[(int)(p1 * kHannSize)], g2 = hann[(int)(p2 * kHannSize)];
        double d1 = 2.0 + p1 * W, d2 = 2.0 + p2 * W;
        float l = 0.f, r = 0.f;
        for (int t = 0; t < 2; ++t) {
            double d = t == 0 ? d1 : d2;
            float g = t == 0 ? g1 : g2;
            double rp = (double)pw - d;
            int64_t i = (int64_t)std::floor(rp);
            float f = (float)(rp - (double)i);
            int i0 = (int)(i & pmask), i1 = (int)((i + 1) & pmask);
            l += g * (pb[0][(size_t)i0] + (pb[0][(size_t)i1] - pb[0][(size_t)i0]) * f);
            r += g * (pb[1][(size_t)i0] + (pb[1][(size_t)i1] - pb[1][(size_t)i0]) * f);
        }
        ol = l;
        orr = r;
    }

    // ---- one sample ----
    inline void frame(float xl, float xr, float &ol, float &orr) {
        const int N = cfg.slices;
        int64_t idx;
        double durF;
        locate(beat, N, cfg.swing, idx, durF);
        if (idx != curIdx) onSliceStart(idx, durF);
        beat += beatInc;

        const int64_t n = wpos - ev.startAbs;
        float el = xl, er = xr;
        bool fromRing = false;

        switch (ev.kind) {
            case K_CUT: {
                if (n >= ev.cutLen) { el = er = 0.f; }
                else {
                    int64_t left = ev.cutLen - n;
                    if (left < 48) { float g = (float)left / 48.f; el *= g; er *= g; }
                }
                break;
            }
            case K_REPEAT: {
                loopRead(ev.srcStart, ev.srcLen, wpos - ev.runStart, xl, xr, el, er);
                fromRing = true;
                break;
            }
            case K_STUTTER: {
                if (n >= ev.micro) { loopRead(ev.startAbs, ev.micro, n, xl, xr, el, er); fromRing = true; }
                break;
            }
            case K_REVERSE: {
                if (n < ev.srcLen) {
                    int64_t p = ev.srcStart + ev.srcLen - 1 - n;
                    el = rd(0, p); er = rd(1, p);
                    int64_t left = ev.srcLen - n;
                    if (left < 32) { float g = (float)left / 32.f; el *= g; er *= g; }
                } else el = er = 0.f;
                fromRing = true;
                break;
            }
            case K_ROLL: {
                double qlen = ev.len * 0.25;
                int q = (int)((double)n / qlen);
                if (q > 3) q = 3;
                int64_t unit = std::max<int64_t>(48, (int64_t)(ev.len / (double)(4 << (q + ev.rollE))));
                int64_t into = n - (int64_t)((double)q * qlen);
                if (into < 0) into = 0;
                unit = std::min<int64_t>(unit, ev.srcLen / 2);
                if (unit < 16) { el = er = 0.f; }
                else loopRead(ev.srcStart, unit, into, xl, xr, el, er);
                fromRing = true;
                break;
            }
            case K_SHUFFLE: {
                if (n < ev.srcLen) { el = rd(0, ev.srcStart + n); er = rd(1, ev.srcStart + n); }
                else el = er = 0.f;
                fromRing = true;
                break;
            }
            case K_TAPE: {
                double t = (double)n / ev.len;
                if (t > 1.0) t = 1.0;
                double rpos = (double)ev.startAbs + ev.len / 3.0 * (1.0 - std::pow(1.0 - t, 3.0));
                double lim = (double)(wpos - 2);
                if (rpos > lim) rpos = lim;
                float gain = (float)(1.0 - t);
                el = rdi(0, rpos) * gain;
                er = rdi(1, rpos) * gain;
                fromRing = true;
                break;
            }
            case K_FREEZE: {
                if (fzLen > 0) { grainCloud(true, el, er); }
                else el = er = 0.f;
                break;
            }
            default: break;
        }

        // cross-fade from the previous event output (de-click)
        if (xfLeft > 0) {
            float g = 1.f - (float)xfLeft / (float)kXF;
            el = el * g + xfFromL * (1.f - g);
            er = er * g + xfFromR * (1.f - g);
            --xfLeft;
        }
        lastEvL = el;
        lastEvR = er;

        // write input (+ recirculated glitch audio) into the capture ring
        {
            float fl = 0.f, fr = 0.f;
            if (fromRing && cfg.feedback > 0.f) {
                fl = cfg.feedback * clampf(el, -1.f, 1.f);
                fr = cfg.feedback * clampf(er, -1.f, 1.f);
            }
            size_t wi = (size_t)(wpos % cap);
            ring[0][wi] = xl + fl;
            ring[1][wi] = xr + fr;
        }

        // ---- wet chain ----
        float wl = el, wr = er;

        float gAmt = grainS.tick(cfg.grain, smA);
        if (gAmt > 0.001f && ev.kind != K_FREEZE) {
            float cl, cr;
            grainCloud(false, cl, cr);
            wl = wl * (1.f - gAmt) + cl * gAmt;
            wr = wr * (1.f - gAmt) + cr * gAmt;
        }

        // pitch
        pb[0][(size_t)(pw & pmask)] = wl;
        pb[1][(size_t)(pw & pmask)] = wr;
        float semi = pitchS.tick(cfg.pitch, smA);
        float pm = pmixS.tick(std::fabs(cfg.pitch) > 0.01f ? 1.f : 0.f, smA);
        if (pm > 0.0005f) {
            double ratio = std::pow(2.0, (double)semi / 12.0);
            float pl, pr;
            pitchTaps(ratio, pl, pr);
            wl = wl * (1.f - pm) + pl * pm;
            wr = wr * (1.f - pm) + pr * pm;
        }
        pw = (pw + 1) & pmask;

        // bit reduction
        if (cfg.crush < 0.995f) {
            float bits = 1.f + 15.f * cfg.crush;
            float levels = std::exp2(bits - 1.f);
            wl = std::floor(wl * levels + 0.5f) / levels;
            wr = std::floor(wr * levels + 0.5f) / levels;
        }
        // sample-rate reduction (sample & hold)
        if (cfg.rateReduce > 1.001f) {
            srPhase += 1.0;
            if (srPhase >= (double)cfg.rateReduce) { srPhase -= (double)cfg.rateReduce; if (srPhase > 1.0) srPhase = 0.0; srHoldL = wl; srHoldR = wr; }
            wl = srHoldL;
            wr = srHoldR;
        }

        // filters
        cutS.tick(cfg.cutoff, smA);
        hpS.tick(cfg.hp, smA);
        resS.tick(cfg.resonance, smA);
        if (--coefCount <= 0) { updateCoefs(); coefCount = 32; }
        if (hpS.v > 22.f) {
            wl = svfHigh(hpL, wl, hpK, hpA1, hpA2, hpA3);
            wr = svfHigh(hpR, wr, hpK, hpA1, hpA2, hpA3);
        } else { hpL.reset(); hpR.reset(); }
        if (cutS.v < 19000.f) {
            wl = svfLow(lpL, wl, lpA1, lpA2, lpA3);
            wr = svfLow(lpR, wr, lpA1, lpA2, lpA3);
        } else { lpL.reset(); lpR.reset(); }

        // stereo width
        float wd = widthS.tick(cfg.width, smA);
        if (std::fabs(wd - 1.f) > 0.002f) {
            float m = 0.5f * (wl + wr), s = 0.5f * (wl - wr) * wd;
            wl = m + s;
            wr = m - s;
        }

        // safety: NaN guard and soft limit of the wet signal
        if (!(wl == wl) || !(wr == wr)) {
            wl = wr = 0.f;
            lpL.reset(); lpR.reset(); hpL.reset(); hpR.reset();
        }
        wl = softLimit(wl);
        wr = softLimit(wr);

        float mx = mixS.tick(cfg.mix, smA);
        float og = outS.tick(cfg.output, smA);
        ol = (xl * (1.f - mx) + wl * mx) * og;
        orr = (xr * (1.f - mx) + wr * mx) * og;

        ++wpos;

        // scope + meters
        float ai = std::max(std::fabs(xl), std::fabs(xr));
        float ao = std::max(std::fabs(ol), std::fabs(orr));
        if (ai > inPk) inPk = ai;
        if (ao > outPk) outPk = ao;
        double bf = (beat - 4.0 * std::floor(beat / 4.0)) * 0.25;
        int bin = (int)(bf * 64.0);
        if (bin < 0) bin = 0;
        if (bin > 63) bin = 63;
        if (bin != lastBin) {
            lastBin = bin;
            scopeIn[bin].store(ai, std::memory_order_relaxed);
            scopeOut[bin].store(ao, std::memory_order_relaxed);
        } else {
            if (ai > scopeIn[bin].load(std::memory_order_relaxed)) scopeIn[bin].store(ai, std::memory_order_relaxed);
            if (ao > scopeOut[bin].load(std::memory_order_relaxed)) scopeOut[bin].store(ao, std::memory_order_relaxed);
        }
    }

    static inline float softLimit(float y) {
        float a = std::fabs(y);
        if (a <= 2.f) return y;
        float s = 2.f + 0.5f * std::tanh((a - 2.f) * 2.f);
        return y < 0 ? -s : s;
    }

    void endBlock() {
        inLevel.store(inPk, std::memory_order_relaxed);
        outLevel.store(outPk, std::memory_order_relaxed);
        inPk *= 0.85f;
        outPk *= 0.85f;
        stIdx.store(curK, std::memory_order_relaxed);
        stStep.store(std::min(kSteps - 1, (curK * kSteps) / std::max(1, cfg.slices)), std::memory_order_relaxed);
        stKind.store(ev.kind, std::memory_order_relaxed);
        stSynced.store(hostLocked ? 1 : 0, std::memory_order_relaxed);
        stSlices.store(cfg.slices, std::memory_order_relaxed);
        stTempo.store(tempo, std::memory_order_relaxed);
        stBeat.store(beat, std::memory_order_relaxed);
    }

    // ---- public processing ----
    void process(const float *inL, const float *inR, float *outL, float *outR, int frames) {
        if (!prepared || frames <= 0 || !inL || !outL) return;
        beginBlock();
        for (int i = 0; i < frames; ++i) {
            float xl = inL[i];
            float xr = inR ? inR[i] : xl;
            if (!(xl == xl)) xl = 0.f;
            if (!(xr == xr)) xr = 0.f;
            float ol, orr;
            frame(xl, xr, ol, orr);
            outL[i] = ol;
            if (outR) outR[i] = orr;
        }
        endBlock();
    }

    void processSampler(float *outL, float *outR, int frames) {
        if (!prepared || frames <= 0) return;
        bool playing = samplerOn && samplerPlay.load(std::memory_order_relaxed);
        if (restartReq.exchange(false, std::memory_order_relaxed) && playing) samplerWasPlaying = false;  // new sample: realign
        if (playing && !samplerWasPlaying) {  // start: back to bar 1
            reset();
            samplePosFrames = 0.0;
        }
        samplerWasPlaying = playing;
        if (!playing) {
            for (int i = 0; i < frames; ++i) { outL[i] = 0.f; if (outR) outR[i] = 0.f; }
            return;
        }
        hostHasTempo = hostHasBeat = hostPlaying = false;
        beginBlock();
        bool have = !sampleBusy.test_and_set(std::memory_order_acquire);
        const Sample *s = &sample;
        double step = have && s->frames > 1 ? s->rate / sr : 0.0;
        for (int i = 0; i < frames; ++i) {
            float xl = 0.f, xr = 0.f;
            if (have && s->frames > 1) {
                int64_t i0 = (int64_t)samplePosFrames;
                float f = (float)(samplePosFrames - (double)i0);
                int64_t i1 = i0 + 1;
                if (i1 >= s->frames) i1 = 0;
                xl = s->l[(size_t)i0] + (s->l[(size_t)i1] - s->l[(size_t)i0]) * f;
                if (s->r.empty()) xr = xl;
                else xr = s->r[(size_t)i0] + (s->r[(size_t)i1] - s->r[(size_t)i0]) * f;
                samplePosFrames += step;
                if (samplePosFrames >= (double)s->frames) samplePosFrames -= (double)s->frames;
            }
            float ol, orr;
            frame(xl, xr, ol, orr);
            outL[i] = ol;
            if (outR) outR[i] = orr;
        }
        if (have) {
            samplePosNorm.store((float)(samplePosFrames / (double)s->frames), std::memory_order_relaxed);
            sampleBusy.clear(std::memory_order_release);
        }
        endBlock();
    }

    // ---- sample loading (main thread) ----
    int loadSample(const float *L, const float *R, int64_t frames, double rate) {
        if (!L || frames < 2 || rate < 1000.0) return 1;
        if (frames > (int64_t)(rate * 60.0 * 20.0)) return 2;
        Sample s;
        s.rate = rate;
        s.frames = frames;
        s.l.assign(L, L + frames);
        if (R) s.r.assign(R, R + frames);
        for (auto &v : s.l) if (!(v == v)) v = 0.f;
        for (auto &v : s.r) if (!(v == v)) v = 0.f;
        // peaks outside the lock
        const int bins = 2048;
        std::vector<float> pk((size_t)bins, 0.f);
        for (int b = 0; b < bins; ++b) {
            int64_t a = frames * b / bins, z = frames * (b + 1) / bins;
            if (z <= a) z = a + 1;
            float m = 0.f;
            for (int64_t i = a; i < z && i < frames; ++i) {
                m = std::max(m, std::fabs(s.l[(size_t)i]));
                if (!s.r.empty()) m = std::max(m, std::fabs(s.r[(size_t)i]));
            }
            pk[(size_t)b] = m;
        }
        while (sampleBusy.test_and_set(std::memory_order_acquire)) { /* audio thread holds it for one block */ }
        std::swap(sample, s);
        sampleBusy.clear(std::memory_order_release);
        peaks.swap(pk);
        restartReq.store(true, std::memory_order_relaxed);
        return 0;  // old data freed when `s` goes out of scope, outside the lock
    }

    int loadDemo() {
        const double rate = 44100.0;
        const double bpm = 120.0;
        const int64_t frames = (int64_t)std::llround(kDemoBars * 4.0 * 60.0 / bpm * rate);
        std::vector<float> L((size_t)frames, 0.f), R((size_t)frames, 0.f);
        uint32_t seed = 12345u;
        auto noise = [&]() {
            seed = seed * 1664525u + 1013904223u;
            return (float)((int32_t)(seed >> 8) - 8388608) / 8388608.f;
        };
        const double beatLen = 60.0 / bpm * rate;
        auto add = [&](int64_t at, double ln, auto fn) {
            for (int64_t i = 0; i < (int64_t)ln; ++i) {
                int64_t p = (at + i) % frames;
                float v = fn((double)i / rate, (double)i / ln);
                L[(size_t)p] += v;
                R[(size_t)p] += v;
            }
        };
        for (int bar = 0; bar < kDemoBars; ++bar) {
            double b0 = bar * 4.0;
            // kick on 1, 2.5 (the "and" of 2), 3
            for (double kb : {0.0, 1.5, 2.0, 3.5}) {
                int64_t at = (int64_t)((b0 + kb) * beatLen);
                double ph = 0.0;
                add(at, 0.35 * rate, [&](double t, double) {
                    double f = 45.0 + 110.0 * std::exp(-t * 28.0);
                    ph += 2.0 * kPi * f / rate;
                    return (float)(std::sin(ph) * std::exp(-t * 7.0) * 0.9);
                });
            }
            // snare on 2 and 4
            for (double sb : {1.0, 3.0}) {
                int64_t at = (int64_t)((b0 + sb) * beatLen);
                double ph = 0.0;
                add(at, 0.22 * rate, [&](double t, double) {
                    ph += 2.0 * kPi * 190.0 / rate;
                    return (float)((noise() * 0.55 + std::sin(ph) * 0.35) * std::exp(-t * 18.0));
                });
            }
            // hats on every 8th, open on the last
            for (int h = 0; h < 8; ++h) {
                int64_t at = (int64_t)((b0 + h * 0.5) * beatLen);
                float prev = 0.f;
                double dec = (h == 7) ? 22.0 : 70.0;
                float amp = (h % 2 == 0) ? 0.30f : 0.2f;
                add(at, 0.12 * rate, [&](double t, double) {
                    float n = noise();
                    float hp = n - prev;
                    prev = n;
                    return (float)(hp * amp * std::exp(-t * dec));
                });
            }
            // bass notes
            static const double kBass[3][2] = {{0.0, 55.0}, {2.0, 55.0}, {2.5, 65.4}};
            for (const auto &nb : kBass) {
                int64_t at = (int64_t)((b0 + nb[0]) * beatLen);
                double ph = 0.0;
                add(at, 0.45 * rate, [&](double t, double) {
                    ph += nb[1] / rate;
                    double saw = 2.0 * (ph - std::floor(ph)) - 1.0;
                    double env = std::min(1.0, t * 200.0) * std::exp(-t * 4.0);
                    return (float)((saw * 0.5 + std::sin(2.0 * kPi * ph) * 0.5) * env * 0.35);
                });
            }
        }
        float pk = 0.f;
        for (int64_t i = 0; i < frames; ++i) pk = std::max(pk, std::fabs(L[(size_t)i]));
        float g = pk > 0.f ? 0.8f / pk : 1.f;
        for (int64_t i = 0; i < frames; ++i) { L[(size_t)i] *= g; R[(size_t)i] *= g; }
        return loadSample(L.data(), R.data(), frames, rate);
    }
};

// ======================================================================

// ---- tempo detection (onset autocorrelation) ----
// Analyses up to the first 90 s. Returns 0 on success. If the sample length is close to a whole
// number of bars (1,2,4,8,16,32) at a tempo near the detected one, the tempo is snapped so that
// the loop fits exactly and `bars` is that bar count.
static int detectTempoImpl(const float *L, const float *R, int64_t frames, double rate,
                           double *bpmOut, int *barsOut) {
    if (!L || !bpmOut || !barsOut || rate < 8000.0 || frames < (int64_t)(rate * 2.0)) return 1;
    const int64_t n = std::min<int64_t>(frames, (int64_t)(rate * 90.0));
    const int hop = std::max(1, (int)(rate / 200.0));
    const int win = hop * 2;
    const int64_t nh = n / hop - 1;
    if (nh < 200) return 1;
    std::vector<float> comp((size_t)nh);
    for (int64_t h = 0; h < nh; ++h) {
        double e = 0.0;
        for (int i = 0; i < win; ++i) {
            const size_t k = (size_t)(h * hop + i);
            double v = L[k];
            if (R) v = 0.5 * (v + R[k]);
            e += v * v;
        }
        const double env = std::sqrt(e / win);
        comp[(size_t)h] = (float)std::log1p(100.0 * env);
    }
    std::vector<float> on((size_t)nh, 0.f);
    double mean = 0.0;
    for (int64_t h = 1; h < nh; ++h) {
        const float d = comp[(size_t)h] - comp[(size_t)h - 1];
        on[(size_t)h] = d > 0.f ? d : 0.f;
        mean += on[(size_t)h];
    }
    mean /= (double)nh;
    for (auto &v : on) v -= (float)mean;

    const double fps = rate / hop;
    const int lmin = std::max(2, (int)std::floor(60.0 * fps / 200.0));
    const int lmax = std::min((int)(nh / 2) - 2, (int)std::ceil(60.0 * fps / 60.0));
    if (lmax <= lmin + 2) return 1;
    const int top = std::min((int)(nh / 2) - 1, 2 * lmax + 2);
    std::vector<double> acf((size_t)top + 2, 0.0);
    double zero = 0.0;
    for (int64_t i = 0; i < nh; ++i) zero += (double)on[(size_t)i] * on[(size_t)i];
    if (zero < 1e-9) return 2;
    for (int lag = lmin - 1; lag <= top; ++lag) {
        double a = 0.0;
        for (int64_t i = 0; i + lag < nh; ++i) a += (double)on[(size_t)i] * on[(size_t)(i + lag)];
        acf[(size_t)lag] = a / (double)(nh - lag);
    }
    int best = -1;
    double bestScore = -1e30;
    for (int lag = lmin; lag <= lmax; ++lag) {
        const double bpm = 60.0 * fps / lag;
        const double ox = std::log2(bpm / 120.0) / 0.9;
        const double prior = std::exp(-0.5 * ox * ox);
        double s = acf[(size_t)lag];
        s *= prior;
        if (s > bestScore) { bestScore = s; best = lag; }
    }
    if (best < 0 || acf[(size_t)best] <= 0.0) return 2;
    double lagF = best;
    {
        const double a0 = acf[(size_t)best - 1], a1 = acf[(size_t)best], a2 = acf[(size_t)best + 1];
        const double den = a0 - 2.0 * a1 + a2;
        if (den < -1e-12) lagF += 0.5 * (a0 - a2) / den;
    }
    double bpm = 60.0 * fps / lagF;

    const double sec = (double)frames / rate;
    double snapBpm = 0.0;
    double snapDist = 1e9;
    int snapBars = 0;
    static const int kBars[6] = {1, 2, 4, 8, 16, 32};
    static const double kMult[3] = {1.0, 2.0, 0.5};
    for (int b = 0; b < 6; ++b) {
        const double cand = kBars[b] * 240.0 / sec;
        if (cand < 60.0 || cand > 200.0) continue;
        bool match = false;
        for (int m = 0; m < 3; ++m) {
            if (std::fabs(bpm * kMult[m] - cand) / cand < 0.025) match = true;
        }
        if (!match) {
            // also accept a loop-fitting tempo whose beat period is clearly present in the audio
            const double lagC = 60.0 * fps / cand;
            const int l0 = (int)std::floor(lagC);
            const double fr = lagC - l0;
            const double a = acf[(size_t)l0] * (1.0 - fr) + acf[(size_t)l0 + 1] * fr;
            const double ox = std::log2(cand / 120.0) / 0.9;
            const double sc = a * std::exp(-0.5 * ox * ox);
            if (sc >= 0.6 * bestScore) match = true;
        }
        // several bar counts can fit (x2 / x0.5): take the tempo closest to 120 BPM
        const double dist = std::fabs(std::log2(cand / 120.0));
        if (match && dist < snapDist) { snapDist = dist; snapBpm = cand; snapBars = kBars[b]; }
    }
    if (snapBars > 0) {
        *bpmOut = snapBpm;
        *barsOut = snapBars;
    } else {
        bpm = std::floor(bpm * 10.0 + 0.5) / 10.0;
        *bpmOut = bpm;
        *barsOut = std::max(1, (int)std::floor(bpm * sec / 240.0 + 0.5));
    }
    return 0;
}

extern "C" {

GEngine *ge_create(double sampleRate) {
    GEngine *e = new GEngine();
    e->prepare(sampleRate);
    return e;
}
void ge_destroy(GEngine *e) { delete e; }
void ge_prepare(GEngine *e, double sampleRate) { if (e) e->prepare(sampleRate); }
void ge_reset(GEngine *e) { if (e) e->reset(); }

int ge_param_count(void) { return GP_COUNT; }
int ge_param_info(int index, GParamInfo *out) {
    if (index < 0 || index >= GP_COUNT || !out) return 1;
    PDef d = defOf(index);
    out->identifier = d.id;
    out->name = d.name;
    out->minValue = d.mn;
    out->maxValue = d.mx;
    out->defaultValue = d.df;
    out->kind = d.kind;
    out->valueStrings = nullptr;
    out->valueStringCount = 0;
    if (index == GP_MODE) { out->valueStrings = kModeNames; out->valueStringCount = GE_MODE_COUNT; }
    if (index >= GP_STEPMODE0) { out->valueStrings = kStepModeValues; out->valueStringCount = GE_MODE_COUNT + 1; }
    if (index == GP_DIVISION) { out->valueStrings = kDivNames; out->valueStringCount = 7; }
    return 0;
}
void ge_set_param(GEngine *e, int index, float value) {
    if (!e || index < 0 || index >= GP_COUNT) return;
    PDef d = defOf(index);
    if (!(value == value)) value = d.df;
    e->prm[index].store(clampf(value, d.mn, d.mx), std::memory_order_relaxed);
}
float ge_get_param(GEngine *e, int index) {
    if (!e || index < 0 || index >= GP_COUNT) return 0.f;
    return e->prm[index].load(std::memory_order_relaxed);
}
int ge_mode_count(void) { return GE_MODE_COUNT; }
const char *ge_mode_name(int mode) { return (mode >= 0 && mode < GE_MODE_COUNT) ? kModeNames[mode] : ""; }

void ge_set_host(GEngine *e, int hasTempo, double tempo, int hasBeat, double beat, int playing) {
    if (!e) return;
    e->hostHasTempo = hasTempo != 0;
    e->hostTempo = tempo;
    e->hostHasBeat = hasBeat != 0;
    e->hostBeat = beat;
    e->hostPlaying = playing != 0;
}
void ge_process(GEngine *e, const float *inL, const float *inR, float *outL, float *outR, int frames) {
    if (e) e->process(inL, inR, outL, outR, frames);
}
void ge_process_interleaved(GEngine *e, float *stereo, int frames) {
    if (!e || !e->prepared || !stereo) return;
    e->beginBlock();
    for (int i = 0; i < frames; ++i) {
        float xl = stereo[2 * i], xr = stereo[2 * i + 1];
        if (!(xl == xl)) xl = 0.f;
        if (!(xr == xr)) xr = 0.f;
        float ol, orr;
        e->frame(xl, xr, ol, orr);
        stereo[2 * i] = ol;
        stereo[2 * i + 1] = orr;
    }
    e->endBlock();
}

void ge_sampler_enable(GEngine *e, int enabled) { if (e) e->samplerOn = enabled != 0; }
void ge_sampler_play(GEngine *e, int playing) { if (e) e->samplerPlay.store(playing != 0, std::memory_order_relaxed); }
int ge_sampler_is_playing(GEngine *e) { return e && e->samplerOn && e->samplerPlay.load(std::memory_order_relaxed) ? 1 : 0; }
void ge_process_sampler(GEngine *e, float *outL, float *outR, int frames) {
    if (e && outL) e->processSampler(outL, outR, frames);
}
int ge_load_sample(GEngine *e, const float *L, const float *R, int64_t frames, double sampleRate) {
    return e ? e->loadSample(L, R, frames, sampleRate) : 1;
}
int ge_load_demo(GEngine *e) { return e ? e->loadDemo() : 1; }
int ge_detect_tempo(GEngine *e, double *bpm, int *bars) {
    if (!e || e->sample.frames < 2) return 1;
    return detectTempoImpl(e->sample.l.data(), e->sample.r.empty() ? nullptr : e->sample.r.data(),
                           e->sample.frames, e->sample.rate, bpm, bars);
}
int64_t ge_sample_frames(GEngine *e) { return e ? e->sample.frames : 0; }
double ge_sample_rate(GEngine *e) { return e ? e->sample.rate : 0.0; }
int ge_sample_peaks(GEngine *e, int bins, float *out) {
    if (!e || !out || bins <= 0 || e->peaks.empty()) return 1;
    const int src = (int)e->peaks.size();
    for (int b = 0; b < bins; ++b) {
        int a = (int)((int64_t)src * b / bins), z = (int)((int64_t)src * (b + 1) / bins);
        if (z <= a) z = a + 1;
        float m = 0.f;
        for (int i = a; i < z && i < src; ++i) m = std::max(m, e->peaks[(size_t)i]);
        out[b] = m;
    }
    return 0;
}

void ge_get_status(GEngine *e, GStatus *o) {
    if (!e || !o) return;
    o->tempo = e->stTempo.load(std::memory_order_relaxed);
    o->beat = e->stBeat.load(std::memory_order_relaxed);
    o->sliceIndex = e->stIdx.load(std::memory_order_relaxed);
    o->slices = e->stSlices.load(std::memory_order_relaxed);
    o->step = e->stStep.load(std::memory_order_relaxed);
    o->eventKind = e->stKind.load(std::memory_order_relaxed);
    o->hostSynced = e->stSynced.load(std::memory_order_relaxed);
    o->freezeActive = e->manualFz ? 1 : 0;
    o->inLevel = e->inLevel.load(std::memory_order_relaxed);
    o->outLevel = e->outLevel.load(std::memory_order_relaxed);
    o->samplePos = e->samplePosNorm.load(std::memory_order_relaxed);
    o->samplerPlaying = ge_sampler_is_playing(e);
}
void ge_get_scope(GEngine *e, float *in64, float *out64, int *kinds) {
    if (!e) return;
    for (int i = 0; i < 64; ++i) {
        if (in64) in64[i] = e->scopeIn[i].load(std::memory_order_relaxed);
        if (out64) out64[i] = e->scopeOut[i].load(std::memory_order_relaxed);
        if (kinds) kinds[i] = e->sliceKind[i].load(std::memory_order_relaxed);
    }
}

}  // extern "C"
