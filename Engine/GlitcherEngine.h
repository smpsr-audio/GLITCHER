/*
 * gLiTcHeR audio engine — plain C interface (Swift imports this header directly).
 * (c) SMPSR Audio, MIT licence. Original code; nothing copied from Livecut (GPL).
 *
 * One engine instance is shared by the AUv3 plug-in (live host audio) and the
 * stand-alone app (sample player). All processing functions are real-time safe:
 * no allocation, no locks that can block, no system calls.
 *
 * Threading: ge_set_param / ge_get_param / ge_get_status / ge_get_scope may be
 * called from any thread. ge_set_host and ge_process* are called from the audio
 * thread only. ge_load_* / ge_sample_* / ge_create / ge_prepare / ge_destroy are
 * called from one non-realtime (main) thread.
 */
#ifndef GLITCHER_ENGINE_H
#define GLITCHER_ENGINE_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct GEngine GEngine;

/* Parameter indices. The AU parameter address equals the index. */
enum {
    GP_MIX = 0,
    GP_BPM,
    GP_DIVISION,      /* index 0..6 -> 1/1 .. 1/64 slices per bar          */
    GP_PROBABILITY,
    GP_DENSITY,
    GP_MODE,          /* see GE_MODE_*                                     */
    GP_FEEDBACK,
    GP_CRUSH,         /* 1 = 16 bit (off), lower = fewer bits               */
    GP_RATE_REDUCE,   /* sample-and-hold length in samples                  */
    GP_CUTOFF,        /* low-pass Hz                                        */
    GP_OUTPUT,
    GP_RESONANCE,
    GP_HP_CUTOFF,     /* high-pass Hz                                       */
    GP_PITCH,         /* semitones                                          */
    GP_GRAIN,         /* granular amount                                    */
    GP_GRAIN_SIZE,    /* ms                                                 */
    GP_SWING,
    GP_WIDTH,
    GP_FREEZE,        /* manual buffer freeze                               */
    GP_SYNC,          /* follow host tempo / transport                      */
    GP_STEP0,         /* 16 pattern steps: GP_STEP0 .. GP_STEP0 + 15        */
    GP_STEPMODE0 = GP_STEP0 + 16, /* per-step effect: 0 = follow Mode, 1.. = GE_MODE_* + 1 */
    GP_COUNT = GP_STEPMODE0 + 16
};

enum {
    GE_MODE_BEAT_CUT = 0,
    GE_MODE_REPEAT,
    GE_MODE_STUTTER,
    GE_MODE_REVERSE,
    GE_MODE_ROLL,
    GE_MODE_SHUFFLE,
    GE_MODE_TAPE_STOP,
    GE_MODE_FREEZE,
    GE_MODE_RANDOM,
    GE_MODE_COUNT
};

enum { GE_KIND_CONTINUOUS = 0, GE_KIND_TOGGLE = 1, GE_KIND_INDEXED = 2 };

typedef struct {
    const char *identifier;          /* stable key, e.g. "mix"             */
    const char *name;                /* display name                       */
    float minValue, maxValue, defaultValue;
    int kind;                        /* GE_KIND_*                          */
    const char *const *valueStrings; /* for indexed parameters, else NULL  */
    int valueStringCount;
} GParamInfo;

typedef struct {
    double tempo;       /* tempo actually used (BPM)                        */
    double beat;        /* position in quarter notes                        */
    int sliceIndex;     /* slice within the bar                             */
    int slices;         /* slices per bar                                   */
    int step;           /* pattern step 0..15                               */
    int eventKind;      /* 0 = clean, 1.. = active glitch (GE_MODE_*+1)     */
    int hostSynced;     /* 1 when following the host transport              */
    int freezeActive;
    float inLevel, outLevel; /* peak, 0..1+                                 */
    double samplePos;   /* sampler playhead 0..1                            */
    int samplerPlaying;
} GStatus;

/* ---- lifecycle ---- */
GEngine *ge_create(double sampleRate);
void ge_destroy(GEngine *e);
void ge_prepare(GEngine *e, double sampleRate);  /* not realtime: allocates, resets */
void ge_reset(GEngine *e);                       /* realtime safe                    */

/* ---- parameters ---- */
int ge_param_count(void);
int ge_param_info(int index, GParamInfo *out);   /* returns 0 on success             */
void ge_set_param(GEngine *e, int index, float value);   /* clamped to range         */
float ge_get_param(GEngine *e, int index);
int ge_mode_count(void);
const char *ge_mode_name(int mode);

/* ---- audio thread ---- */
void ge_set_host(GEngine *e, int hasTempo, double tempo, int hasBeat, double beat, int playing);
/* inR / outR may be NULL (mono). In-place (in == out) is allowed. */
void ge_process(GEngine *e, const float *inL, const float *inR, float *outL, float *outR, int frames);
void ge_process_interleaved(GEngine *e, float *stereo, int frames);

/* ---- stand-alone sample player ---- */
void ge_sampler_enable(GEngine *e, int enabled);
void ge_sampler_play(GEngine *e, int playing);   /* start resets the clock to bar 1 */
int ge_sampler_is_playing(GEngine *e);
void ge_process_sampler(GEngine *e, float *outL, float *outR, int frames);
/* Copies the audio; R may be NULL for mono. Main thread. Returns 0 on success. */
int ge_load_sample(GEngine *e, const float *L, const float *R, int64_t frames, double sampleRate);
int ge_load_demo(GEngine *e);                    /* built-in 2 bar drum loop at 120 BPM */
/* Estimates the tempo of the loaded sample (main thread). Returns 0 on success.
 * If the length is close to a whole number of bars the tempo is snapped to fit and
 * *bars is that count; otherwise *bars is a best guess. */
int ge_detect_tempo(GEngine *e, double *bpm, int *bars);
int64_t ge_sample_frames(GEngine *e);
double ge_sample_rate(GEngine *e);
/* Peak envelope (0..1) of the loaded sample resampled to `bins` values. */
int ge_sample_peaks(GEngine *e, int bins, float *out);

/* ---- display data (any thread) ---- */
void ge_get_status(GEngine *e, GStatus *out);
/* Live scope of the current bar: 64 input peaks, 64 output peaks, and for each
 * slice (up to 64) the last event kind (0 clean). Any pointer may be NULL.     */
void ge_get_scope(GEngine *e, float *in64, float *out64, int *sliceKinds64);

#ifdef __cplusplus
}
#endif
#endif
