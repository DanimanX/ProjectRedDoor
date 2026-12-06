#pragma once
#include <cstdint>
#include <cstddef>

// Real-time studio audio remastering processor for the Taito EN (ES5505 + ES5510) 48 kHz stereo output.
// The chain, in order:
//   1. DC offset removal (20 Hz high-pass)
//   2. 3-band parametric/shelving studio EQ (warm bass punch, clean midrange, crisp high-frequency sparkle)
//   3. High-frequency harmonic exciter (restores upper sheen above the original 29.76 kHz Nyquist roll-off)
//   4. Bass-safe Mid/Side stereo widener (expands stereo stage while keeping sub-bass centered)
//   5. Subtle Schroeder stereo plate reverb (adds lush arcade hall depth without muddying SFX)
//   6. Soft-knee RMS mastering compressor + smooth tanh ceiling limiter
// Supports glitch-free live crossfade when switching between Original and Remaster in the menu.
class AudioRemaster {
public:
    explicit AudioRemaster(int sample_rate = 48000);

    void reset();

    // Process interleaved 16-bit stereo samples in-place.
    // `enabled`: true = Remaster, false = Original (bypass with smooth ~20 ms crossfade).
    // `gain`: linear gain from boost_db and volume (applied before soft-limiting).
    void process(int16_t* stereo_lr, size_t frames, bool enabled, float gain);

private:
    struct Biquad {
        float b0 = 1.0f, b1 = 0.0f, b2 = 0.0f;
        float a1 = 0.0f, a2 = 0.0f;
        float z1 = 0.0f, z2 = 0.0f;
        inline float tick(float x) {
            float y = b0 * x + z1;
            z1 = b1 * x - a1 * y + z2;
            z2 = b2 * x - a2 * y;
            return y;
        }
        void clear() { z1 = z2 = 0.0f; }
    };

    struct Comb {
        static constexpr int MAX_LEN = 2048;
        float buf[MAX_LEN] = {};
        int len = 1024;
        int idx = 0;
        float fb = 0.72f;
        float damp = 0.28f;
        float filt = 0.0f;
        inline float tick(float x) {
            float out = buf[idx];
            filt = out * (1.0f - damp) + filt * damp;
            buf[idx] = x + filt * fb;
            if (++idx >= len) idx = 0;
            return out;
        }
        void clear();
    };

    struct Allpass {
        static constexpr int MAX_LEN = 640;
        float buf[MAX_LEN] = {};
        int len = 256;
        int idx = 0;
        float fb = 0.5f;
        inline float tick(float x) {
            float b = buf[idx];
            float y = -x + b;
            buf[idx] = x + b * fb;
            if (++idx >= len) idx = 0;
            return y;
        }
        void clear();
    };

    int sr_;
    float mix_ = 0.0f;       // 0.0 = Original, 1.0 = Remaster (smoothed per sample)
    float mix_step_ = 0.001f;

    // DC blocker state (L/R)
    float dc_x_[2] = {}, dc_y_[2] = {};

    // 3-band EQ (L/R)
    Biquad eq_low_[2];
    Biquad eq_mid_[2];
    Biquad eq_high_[2];

    // Exciter high-pass (L/R) and bass mono crossover low-pass (side)
    Biquad exc_hp_[2];
    Biquad side_hp_;

    // Stereo plate reverb (4 combs + 2 allpasses per channel)
    Comb comb_l_[4], comb_r_[4];
    Allpass ap_l_[2], ap_r_[2];

    // Mastering compressor envelope
    float env_ = 0.0f;
    float comp_att_ = 0.0f;
    float comp_rel_ = 0.0f;

    void design_filters();
    static Biquad make_low_shelf(float sr, float freq, float db_gain, float q);
    static Biquad make_high_shelf(float sr, float freq, float db_gain, float q);
    static Biquad make_peaking(float sr, float freq, float db_gain, float q);
    static Biquad make_highpass(float sr, float freq, float q);
    static int16_t soft_limit(float x);
};
