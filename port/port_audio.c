#include "port_audio.h"

#include "main.h"
#include "port_m4a_backend.h"
#include "port_a11y_audio.h"
#include "port_debug_verbose.h"

#include <math.h>
#include <string.h>

#ifdef _MSC_VER
#include <intrin.h>
#define __ATOMIC_RELAXED 0
#define __ATOMIC_ACQUIRE 2
#define __ATOMIC_RELEASE 3
static inline bool port_msvc_load_bool(const bool* p) {
    return _InterlockedOr8((volatile char*)p, 0) != 0;
}
static inline void port_msvc_store_bool(bool* p, bool v) {
    _InterlockedExchange8((volatile char*)p, v ? 1 : 0);
}
static inline void port_msvc_store_int(int* p, int v) {
    _InterlockedExchange((volatile long*)p, (long)v);
}
static inline int port_msvc_exchange_int(int* p, int v) {
    return (int)_InterlockedExchange((volatile long*)p, (long)v);
}
static inline void port_msvc_store_float(float* p, float v) {
    long bits;
    memcpy(&bits, &v, sizeof(bits));
    _InterlockedExchange((volatile long*)p, bits);
}
static inline void port_msvc_load_float(const float* p, float* out) {
    long bits = _InterlockedOr((volatile long*)p, 0);
    memcpy(out, &bits, sizeof(bits));
}
static inline unsigned char port_msvc_load_u8(const unsigned char* p) {
    unsigned char v = *(const volatile unsigned char*)p;
    _ReadWriteBarrier();
    return v;
}
#define PORT_ATOMIC_LOAD_BOOL(p) port_msvc_load_bool(p)
#define PORT_ATOMIC_STORE_BOOL(p, v) port_msvc_store_bool(p, v)
#define PORT_ATOMIC_EXCHANGE_INT(p, v) port_msvc_exchange_int(p, v)
#define PORT_ATOMIC_STORE_INT(p, v) port_msvc_store_int(p, v)
#define PORT_ATOMIC_LOAD_FLOAT(p, out) port_msvc_load_float(p, out)
#define PORT_ATOMIC_STORE_FLOAT(p, val) port_msvc_store_float(p, *(val))
#define PORT_ATOMIC_LOAD_U8(p) port_msvc_load_u8(p)
#else
#define PORT_ATOMIC_LOAD_BOOL(p) __atomic_load_n(p, __ATOMIC_ACQUIRE)
#define PORT_ATOMIC_STORE_BOOL(p, v) __atomic_store_n(p, v, __ATOMIC_RELEASE)
#define PORT_ATOMIC_EXCHANGE_INT(p, v) __atomic_exchange_n(p, v, __ATOMIC_ACQUIRE)
#define PORT_ATOMIC_STORE_INT(p, v) __atomic_store_n(p, v, __ATOMIC_RELEASE)
#define PORT_ATOMIC_LOAD_FLOAT(p, out) __atomic_load(p, out, __ATOMIC_RELAXED)
#define PORT_ATOMIC_STORE_FLOAT(p, val) __atomic_store(p, val, __ATOMIC_RELAXED)
#define PORT_ATOMIC_LOAD_U8(p) __atomic_load_n(p, __ATOMIC_RELAXED)
#endif

enum {
    PORT_AUDIO_SAMPLE_RATE = 48000,
    PORT_AUDIO_CHANNELS = 2,
    PORT_AUDIO_BYTES_PER_FRAME = sizeof(int16_t) * PORT_AUDIO_CHANNELS,
};

static SDL_AudioStream* sAudioStream;

/* GBA-accurate audio toggle. Written on the main thread (F8 menu), read on the
 * SDL audio thread (Port_Audio_Feed) to decide whether to bypass the output-DSP
 * post-process chain below. The store uses RELEASE and the audio-thread load
 * uses ACQUIRE so that when the main thread clears the filter history on the
 * false→true edge (see Port_Audio_SetGbaAccurate), there is a happens-before
 * edge guaranteeing the audio thread has already observed accurate==true and
 * stopped touching the filter statics. */
static bool sGbaAccurate = false;

/* Mid/side widen gain for post-process stage 2 (F8 → Audio "Stereo width").
 * Default 1.20 = the long-standing shipped image. Written on the main thread,
 * read once per PostProcess call on the audio thread; relaxed atomics suffice
 * (a rarely-changing float that touches no other state, and the widen is
 * memoryless so a torn transition is at worst one slightly-off buffer). The
 * mid is never scaled, so mono fold-down equals the original mix at any value. */
static float sWidth = 1.20f;

/* ---- Output DSP post-processing chain ------------------------------
 *
 * Runs on agbplay's unclamped float mix (int16 scale) before the one and
 * only quantization to int16 for SDL. The chain is:
 *
 *   1. DC-blocking high-pass at ~30 Hz. Removes any DC offset
 *      introduced by the synthesis path and subsonic energy that no
 *      consumer speaker can reproduce.
 *
 *   (No low-pass: agbplay's BLEP/BLAMP resamplers are already band-limited,
 *   so a fixed 16 kHz biquad only dulled hi-hats and noise-channel snaps.)
 *
 *   2. Mid/side stereo widening. TMC's MP2K mix is mostly mono — pan
 *      values cluster around centre. Boosting the side component opens
 *      the stereo image without altering the mid, so mono playback
 *      collapses cleanly to the original mix. The side gain defaults to
 *      1.20 (the long-standing shipped value) and is runtime-settable
 *      via the F8 → Audio "Stereo width" slider (sWidth).
 *
 *   3. Lookahead peak limiter, stereo-linked, threshold 30 000. Music
 *      alone stays under it (the audio audit's 98 BGMs peak below the
 *      soft-clip knee but for a few brief touches), so it never pumps the
 *      score; it engages when sound effects stack on loud passages, where
 *      the raw mix reaches ~1.6x full scale. 1.3 ms lookahead lets the
 *      gain arrive before the peak; 80 ms release. No makeup gain.
 *
 *   4. Soft saturation via tanh-style curve — peaks above 25 000 round
 *      off smoothly instead of flattening. After the limiter it only
 *      bends the top few dB; it remains the guarantee that the int16
 *      cast cannot overflow. Overs reach the chain intact (the backend
 *      no longer hard-clamps).
 *
 * Any musical reverb lives SYNTH-SIDE (agbplay's PCM-only comb, F8 →
 * Audio "Reverb"), NOT here: an output-stage reverb would act on the
 * already-summed mix and smear the dry PSG leads and SFX. Do not add a
 * reverb to this chain.
 *
 * All stages are sample-rate-fixed at 48 kHz (Port_Audio's output);
 * coefficients are pre-computed constants below. */

/* High-pass: y[n] = a * (y[n-1] + x[n] - x[n-1]); a = 1 - 2*pi*fc/fs.
 * At fc=30, fs=48000 → a ≈ 0.99607. */
static const float kHpAlpha = 0.99607f;
static float sHpPrevInL = 0.0f, sHpPrevInR = 0.0f;
static float sHpPrevOutL = 0.0f, sHpPrevOutR = 0.0f;

/* Set by the game thread (reset / GBA-accurate toggle), consumed on the audio
 * thread at the top of PostProcess. The actual memset MUST happen on the audio
 * thread so it never races the callback reading these statics mid-buffer. */
static int sFilterClearPending = 0;

/* Limiter state (stage 3). kLimLook frames of delay; sLimCut holds each
 * buffered frame's required gain reduction (1 - gain, so zeroed state means
 * none) and the window maximum covers the peak before it is emitted.
 * sLimHot counts buffered frames needing any reduction. */
enum { kLimLook = 64 };
static const float kLimThreshold = 30000.0f;
static float sLimBuf[kLimLook][2];
static float sLimCut[kLimLook];
static int sLimPos = 0, sLimHot = 0;
static float sLimGain = 1.0f;

/* Zero the HPF/LPF biquad history. Single source of truth so the reset path
 * and the GBA-accurate toggle (which clears on entry to keep re-engagement
 * click-free) can't drift if a future IIR stage adds more state. */
static inline void Port_Audio_ClearFilterState(void) {
    sHpPrevInL = sHpPrevInR = sHpPrevOutL = sHpPrevOutR = 0.0f;
    memset(sLimBuf, 0, sizeof sLimBuf);
    memset(sLimCut, 0, sizeof sLimCut);
    sLimPos = sLimHot = 0;
    sLimGain = 1.0f;
}

/* Stage 3: one frame in, the frame kLimLook ago out, scaled. */
static inline void Port_Audio_Limit(float* l, float* r) {
    /* Attack reaches the window's gain within the lookahead; release ~80 ms. */
    static const float kAttack = 0.0752f;   /* 1 - exp(-1 / (64 / 5)) */
    static const float kRelease = 0.00026f; /* 1 - exp(-1 / (0.08 * 48000)) */
    const float peak = fabsf(*l) > fabsf(*r) ? fabsf(*l) : fabsf(*r);
    const float cut = peak > kLimThreshold ? 1.0f - kLimThreshold / peak : 0.0f;
    const float outL = sLimBuf[sLimPos][0], outR = sLimBuf[sLimPos][1];
    float maxCut = cut;
    sLimHot -= sLimCut[sLimPos] > 0.0f;
    sLimBuf[sLimPos][0] = *l;
    sLimBuf[sLimPos][1] = *r;
    sLimCut[sLimPos] = cut;
    sLimHot += cut > 0.0f;
    sLimPos = (sLimPos + 1) & (kLimLook - 1);
    if (sLimHot > 0) {
        for (int i = 0; i < kLimLook; ++i)
            if (sLimCut[i] > maxCut)
                maxCut = sLimCut[i];
    }
    const float target = 1.0f - maxCut;
    sLimGain += (target - sLimGain) * (target < sLimGain ? kAttack : kRelease);
    *l = outL * sLimGain;
    *r = outR * sLimGain;
}

static inline float Port_Audio_SoftClip(float x) {
    /* Smooth saturation: near-linear up to |25000|, rolling off gradually past
     * that and asymptoting at ±32767.
     *
     * The bend uses tanh rather than atan. tanh(0)=0 with derivative 1, so the
     * curve joins the linear region with *matching slope* (C1-continuous) — a
     * smooth knee. The previous atan bend had slope 1 below the threshold but
     * 2/pi≈0.637 just above it; that slope discontinuity is a corner in the
     * transfer curve, which injects odd-order harmonics on every sample that
     * crosses the knee — an audible edgy fizz on exactly the loud lead notes
     * this stage is meant to protect. tanh(∞)=1 keeps the asymptote at exactly
     * 25000+7767 = 32767, so the int16 cast at the call site can never overflow. */
    const float kThreshold = 25000.0f;
    if (x >= -kThreshold && x <= kThreshold) {
        return x;
    }
    const float sign = x < 0 ? -1.0f : 1.0f;
    const float over = (x * sign) - kThreshold; /* > 0 */
    const float room = 32767.0f - kThreshold;   /* 7767 */
    const float bent = room * tanhf(over / room);
    return sign * (kThreshold + bent);
}

static void Port_Audio_PostProcess(const float* in, int16_t* out, int frames) {
    /* Read the width gain once per call (not per sample). __atomic_load (the
       generic form) is used because __atomic_load_n rejects float. Clamp
       defensively to the slider's range in case of an out-of-band write. */
    float w;
    PORT_ATOMIC_LOAD_FLOAT(&sWidth, &w);
    if (w < 1.0f)
        w = 1.0f;
    if (w > 1.5f)
        w = 1.5f;

    /* Apply any pending filter-history reset here, on the audio thread, before
       the read loop touches the statics — so the game-thread reset/toggle
       paths can request a clear without memset-ing concurrently with us. */
    if (PORT_ATOMIC_EXCHANGE_INT(&sFilterClearPending, 0)) {
        Port_Audio_ClearFilterState();
    }

    for (int i = 0; i < frames; ++i) {
        const float l = in[i * 2 + 0];
        const float r = in[i * 2 + 1];

        /* 1. High-pass DC blocker. */
        const float hpL = kHpAlpha * (sHpPrevOutL + l - sHpPrevInL);
        const float hpR = kHpAlpha * (sHpPrevOutR + r - sHpPrevInR);
        sHpPrevInL = l;
        sHpPrevOutL = hpL;
        sHpPrevInR = r;
        sHpPrevOutR = hpR;

        /* 2. Mid/side widen — scale side only, so mono playback collapses
         *    cleanly to the original mix. */
        const float mid = (hpL + hpR) * 0.5f;
        const float side = (hpL - hpR) * 0.5f * w;

        /* 3. Limit, 4. soft-clip, then the single rounding to int16. */
        float ol = mid + side, or_ = mid - side;
        Port_Audio_Limit(&ol, &or_);
        out[i * 2 + 0] = (int16_t)lrintf(Port_Audio_SoftClip(ol));
        out[i * 2 + 1] = (int16_t)lrintf(Port_Audio_SoftClip(or_));
    }
}

extern Main gMain;

static void Port_Audio_Feed(void* userdata, SDL_AudioStream* stream, int additional_amount, int total_amount) {
    int remaining = additional_amount;
    (void)userdata;
    (void)total_amount;
    const bool trace = (Port_DebugVerbose || getenv("TMC_AUDIO_TRACE"));
    /* Trace statics (see below); also used to report render work-time. */
    static Uint64 sLastCbNs = 0, sWindowNs = 0;
    static double sMaxGap = 0.0, sReqMs = 0.0, sMaxWorkMs = 0.0, sSumWorkMs = 0.0;
    static int sCbCount = 0, sUnderruns = 0;
    Uint64 workStart = 0;
    if (trace) {
        /* Zero I/O on the audio callback thread: accumulate in statics and
         * fprintf at most once per second (off the per-callback hot path).
         * Logging every callback here blocks the audio thread on the stderr
         * pipe and MANUFACTURES the underruns it's trying to measure. */
        Uint64 now = SDL_GetTicksNS();
        if (sLastCbNs) {
            double gapMs = (double)(now - sLastCbNs) / 1e6;
            sReqMs = 1000.0 * (additional_amount / PORT_AUDIO_BYTES_PER_FRAME) / (double)PORT_AUDIO_SAMPLE_RATE;
            if (gapMs > sMaxGap)
                sMaxGap = gapMs;
            if (gapMs > sReqMs + 0.5)
                sUnderruns++; /* time outran the buffer = crackle */
            sCbCount++;
        }
        sLastCbNs = now;
        workStart = now;
        if (now - sWindowNs >= 1000000000ULL) {
            if (sCbCount) {
                fprintf(stderr,
                        "[audio] 1s: %d cb, req=%.1fms maxgap=%.1fms underruns=%d | work avg=%.1fms max=%.1fms\n",
                        sCbCount, sReqMs, sMaxGap, sUnderruns, sSumWorkMs / sCbCount, sMaxWorkMs);
            }
            sWindowNs = now;
            sMaxGap = 0.0;
            sMaxWorkMs = 0.0;
            sSumWorkMs = 0.0;
            sCbCount = 0;
            sUnderruns = 0;
        }
    }

    while (remaining > 0) {
        int frames = remaining / PORT_AUDIO_BYTES_PER_FRAME;
        float mix[1024 * PORT_AUDIO_CHANNELS];
        int16_t buffer[1024 * PORT_AUDIO_CHANNELS];

        if (frames <= 0) {
            break;
        }
        if (frames > 1024) {
            frames = 1024;
        }

        /* gMain.muteAudio is written on the main thread; read it with a relaxed
           atomic load here on the SDL audio thread to avoid a data race. It is a
           rarely-changing u8 flag, so relaxed ordering is sufficient. */
        const bool muted = PORT_ATOMIC_LOAD_U8(&gMain.muteAudio) != 0;
        const float masterVol = Port_Audio_GetMasterVolume();
        Port_M4A_Backend_Render(mix, (uint32_t)frames, muted);
        /* GBA-accurate mode hands the synth output straight to SDL — no
           HPF/widen/soft-clip coloring — for A/B comparison against
           hardware/mGBA. The synth-side knobs (NEAREST resampling) are set
           separately via the backend. */
        if (!PORT_ATOMIC_LOAD_BOOL(&sGbaAccurate)) {
            Port_Audio_PostProcess(mix, buffer, frames);
        } else {
            /* Hard clamp, then emulate 9-bit PWM DAC quantization of GBA
               hardware (SOUNDBIAS=9). */
            for (int i = 0; i < frames * PORT_AUDIO_CHANNELS; ++i) {
                const float s = mix[i] > 32767.0f ? 32767.0f : (mix[i] < -32767.0f ? -32767.0f : mix[i]);
                buffer[i] = (int16_t)(((int)s / 128) * 128);
            }
        }
        /* Accessibility tone cues: summed on top of the game mix (after the
         * DSP chain so they aren't filtered), scaled by master volume and
         * silenced when muted or at volume 0. */
        if (!muted && masterVol > 0.0f) {
            int16_t a11y[1024 * PORT_AUDIO_CHANNELS] = { 0 };
            Port_A11yAudio_Mix(a11y, frames);
            for (int i = 0; i < frames * PORT_AUDIO_CHANNELS; ++i) {
                int s = (int)buffer[i] + (int)lrintf((float)a11y[i] * masterVol);
                if (s > 32767)
                    s = 32767;
                else if (s < -32768)
                    s = -32768;
                buffer[i] = (int16_t)s;
            }
        }
        SDL_PutAudioStreamData(stream, buffer, frames * PORT_AUDIO_BYTES_PER_FRAME);
        remaining -= frames * PORT_AUDIO_BYTES_PER_FRAME;
    }
    if (trace && workStart) {
        double workMs = (double)(SDL_GetTicksNS() - workStart) / 1e6;
        sSumWorkMs += workMs;
        if (workMs > sMaxWorkMs)
            sMaxWorkMs = workMs;
    }
}

#ifdef TMC_REPRO_HARNESS
/* Offline render audit (port_repro_audio.c) runs the same chain. */
void Port_Audio_PostProcessForAudit(const float* in, int16_t* out, int frames) {
    Port_Audio_PostProcess(in, out, frames);
}
#endif

bool Port_Audio_Init(void) {
    SDL_AudioSpec spec;

    SDL_zero(spec);
    spec.freq = PORT_AUDIO_SAMPLE_RATE;
    spec.format = SDL_AUDIO_S16LE;
    spec.channels = PORT_AUDIO_CHANNELS;

    if (!Port_M4A_Backend_Init(PORT_AUDIO_SAMPLE_RATE)) {
        return false;
    }

#ifdef __ANDROID__
    /* Audio buffer size on Android is a latency-vs-stability tradeoff. A small
     * buffer (SDL default ~960 frames / 20 ms) keeps SFX latency low, but the
     * agbplay synth is CPU-heavy: MEASURED at ~15-17 ms of render work per 20 ms
     * buffer on a Moto G4 (Cortex-A53) during music (~75-85% of realtime), so
     * with a 20 ms buffer any scheduling jitter underruns -> crackle/lag. A
     * bigger buffer gives absolute slack to ride out that jitter. But it costs
     * latency, and strong SoCs (fast out-of-order big cores) don't need it, so
     * scale it to the hardware: on a WEAK cluster (max CPU freq below ~1.8 GHz,
     * i.e. the low-clocked in-order A53 class like the G4) default to a larger
     * buffer; leave the low-latency default on faster devices (e.g. Tab A7's
     * 2.0 GHz A73s). Together with the (then) LINEAR resampler this cut G4
     * underruns from ~8-35/s to ~3-6/s. Explicit override always
     * wins: env TMC_AUDIO_FRAMES=<n> or an `audio_frames` marker file. */
    /* NOTE: SDL_HINT_THREAD_PRIORITY_POLICY was intended to give the audio
     * thread SCHED_FIFO, but Android denies realtime scheduling to unprivileged
     * apps — verified on-device the SDLAudioP thread stays SCHED_OTHER — so it
     * cannot preempt the render/main threads. The buffer slack above is the
     * portable mitigation. The hint is left set (harmless; helps where allowed). */
    SDL_SetHint(SDL_HINT_THREAD_PRIORITY_POLICY, "1");
    SDL_SetHint(SDL_HINT_ANDROID_LOW_LATENCY_AUDIO, "1");
    int frames = 0;
    const char* fenv = getenv("TMC_AUDIO_FRAMES");
    if (fenv && *fenv) {
        frames = atoi(fenv);
    } else {
        FILE* mf = fopen("audio_frames", "r");
        if (mf) {
            if (fscanf(mf, "%d", &frames) != 1) {
                frames = 0;
            }
            fclose(mf);
        }
    }
    if (frames == 0) {
        /* No override: pick a default from the CPU's top clock. Read the highest
         * cpuinfo_max_freq across cores; a weak in-order-class cluster (< 1.8 GHz)
         * gets the larger, jitter-tolerant buffer. */
        long maxkhz = 0;
        for (int c = 0; c < 16; ++c) {
            char path[96];
            SDL_snprintf(path, sizeof(path), "/sys/devices/system/cpu/cpu%d/cpufreq/cpuinfo_max_freq", c);
            FILE* cf = fopen(path, "r");
            if (!cf) {
                break;
            }
            long v = 0;
            if (fscanf(cf, "%ld", &v) == 1 && v > maxkhz) {
                maxkhz = v;
            }
            fclose(cf);
        }
        if (maxkhz > 0 && maxkhz < 1800000) {
            frames = 1920; /* ~40 ms — weak SoC needs the slack */
            fprintf(stderr, "[audio] weak CPU (%.2f GHz) -> larger audio buffer\n", maxkhz / 1e6);
        }
    }
    if (frames > 0) {
        char buf[16];
        SDL_snprintf(buf, sizeof(buf), "%d", frames);
        SDL_SetHint(SDL_HINT_AUDIO_DEVICE_SAMPLE_FRAMES, buf);
        fprintf(stderr, "[audio] SAMPLE_FRAMES = %d (%.1f ms buffer)\n", frames,
                1000.0 * frames / PORT_AUDIO_SAMPLE_RATE);
    }
#endif

    sAudioStream = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, Port_Audio_Feed, NULL);
    if (sAudioStream == NULL) {
        SDL_Log("Port_Audio_Init: SDL_OpenAudioDeviceStream failed: %s", SDL_GetError());
        return false;
    }

    if (!SDL_ResumeAudioStreamDevice(sAudioStream)) {
        SDL_Log("Port_Audio_Init: SDL_ResumeAudioStreamDevice failed: %s", SDL_GetError());
        SDL_DestroyAudioStream(sAudioStream);
        sAudioStream = NULL;
        return false;
    }

    return true;
}

void Port_Audio_Shutdown(void) {
    if (sAudioStream != NULL) {
        SDL_DestroyAudioStream(sAudioStream);
        sAudioStream = NULL;
    }

    Port_M4A_Backend_Shutdown();
}

void Port_Audio_PauseDevice(void) {
    if (sAudioStream != NULL) {
        SDL_PauseAudioStreamDevice(sAudioStream);
    }
}

void Port_Audio_ResumeDevice(void) {
    if (sAudioStream != NULL) {
        SDL_ResumeAudioStreamDevice(sAudioStream);
    }
}

void Port_Audio_Reset(void) {
    Port_M4A_Backend_Reset();

    /* Request a filter-history clear; the audio thread applies it at the top of
       its next PostProcess so we never memset these statics concurrently with
       the audio callback reading them (a benign one-buffer transient otherwise). */
    PORT_ATOMIC_STORE_INT(&sFilterClearPending, 1);
}

void Port_Audio_SetGbaAccurate(bool accurate) {
    const bool prev = PORT_ATOMIC_LOAD_BOOL(&sGbaAccurate);
    PORT_ATOMIC_STORE_BOOL(&sGbaAccurate, accurate);

    /* On the false→true edge, request a filter-history clear so a later return
       to the enhanced chain resumes from zero history (otherwise the first
       re-engaged buffer clicks/rings on state lagged by the raw buffers that
       ran while accurate). Deferred to the audio thread via the pending flag so
       it can't race a PostProcess call that's mid-read; it is consumed at the
       next PostProcess (the true→false re-engagement) — exactly when the
       cleared state is needed. */
    if (!prev && accurate) {
        PORT_ATOMIC_STORE_INT(&sFilterClearPending, 1);
    }
    Port_M4A_Backend_SetGbaAccurate(accurate);
}

bool Port_Audio_IsGbaAccurate(void) {
    return PORT_ATOMIC_LOAD_BOOL(&sGbaAccurate);
}

void Port_Audio_SetWidth(float width) {
    if (width < 1.0f)
        width = 1.0f;
    if (width > 1.5f)
        width = 1.5f;
    PORT_ATOMIC_STORE_FLOAT(&sWidth, &width);
}

float Port_Audio_GetWidth(void) {
    float w;
    PORT_ATOMIC_LOAD_FLOAT(&sWidth, &w);
    return w;
}

void Port_Audio_SetReverbLevel(int level) {
    /* Synth-side (agbplay PCM-only comb); the backend takes its own mutex and
       applies live via UpdateReverb, so no song restart. */
    Port_M4A_Backend_SetReverbLevel(level);
}

int Port_Audio_GetReverbLevel(void) {
    return Port_M4A_Backend_GetReverbLevel();
}

void Port_Audio_SetMasterVolume(float volume) {
    Port_M4A_Backend_SetMasterVolume(volume);
}

float Port_Audio_GetMasterVolume(void) {
    return Port_M4A_Backend_GetMasterVolume();
}

void Port_Audio_SetMusicVolume(float volume) {
    Port_M4A_Backend_SetMusicVolume(volume);
}

float Port_Audio_GetMusicVolume(void) {
    return Port_M4A_Backend_GetMusicVolume();
}

void Port_Audio_SetSfxVolume(float volume) {
    Port_M4A_Backend_SetSfxVolume(volume);
}

float Port_Audio_GetSfxVolume(void) {
    return Port_M4A_Backend_GetSfxVolume();
}

void Port_Audio_SetMusicMuted(bool muted) {
    Port_M4A_Backend_SetMusicMuted(muted);
}

bool Port_Audio_GetMusicMuted(void) {
    return Port_M4A_Backend_GetMusicMuted();
}

void Port_Audio_SetSfxMuted(bool muted) {
    Port_M4A_Backend_SetSfxMuted(muted);
}

bool Port_Audio_GetSfxMuted(void) {
    return Port_M4A_Backend_GetSfxMuted();
}
