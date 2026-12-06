#include "audio_remaster.h"
#include <algorithm>
#include <cmath>
#include <cstring>

static constexpr float kPi = 3.14159265358979323846f;

void AudioRemaster::Comb::clear() {
    std::memset(buf, 0, sizeof(buf));
    idx = 0;
    filt = 0.0f;
}

void AudioRemaster::Allpass::clear() {
    std::memset(buf, 0, sizeof(buf));
    idx = 0;
}

AudioRemaster::AudioRemaster(int sample_rate) : sr_(sample_rate > 8000 ? sample_rate : 48000) {
    mix_step_ = 1.0f / (0.020f * (float)sr_); // 20 ms glitch-free crossfade
    comp_att_ = 1.0f - std::exp(-1.0f / (0.008f * (float)sr_));
    comp_rel_ = 1.0f - std::exp(-1.0f / (0.120f * (float)sr_));
    design_filters();
    reset();
}

void AudioRemaster::reset() {
    dc_x_[0] = dc_x_[1] = dc_y_[0] = dc_y_[1] = 0.0f;
    for (int c = 0; c < 2; ++c) {
        eq_low_[c].clear();
        eq_mid_[c].clear();
        eq_high_[c].clear();
        exc_hp_[c].clear();
    }
    side_hp_.clear();
    for (int i = 0; i < 4; ++i) {
        comb_l_[i].clear();
        comb_r_[i].clear();
    }
    for (int i = 0; i < 2; ++i) {
        ap_l_[i].clear();
        ap_r_[i].clear();
    }
    env_ = 0.0f;
}

AudioRemaster::Biquad AudioRemaster::make_low_shelf(float sr, float freq, float db_gain, float q) {
    Biquad b;
    const float A = std::pow(10.0f, db_gain / 40.0f);
    const float w0 = 2.0f * kPi * freq / sr;
    const float cw = std::cos(w0);
    const float sw = std::sin(w0);
    const float alpha = sw / (2.0f * q);
    const float sA2 = 2.0f * std::sqrt(A) * alpha;
    const float a0 = (A + 1.0f) + (A - 1.0f) * cw + sA2;
    b.b0 = (A * ((A + 1.0f) - (A - 1.0f) * cw + sA2)) / a0;
    b.b1 = (2.0f * A * ((A - 1.0f) - (A + 1.0f) * cw)) / a0;
    b.b2 = (A * ((A + 1.0f) - (A - 1.0f) * cw - sA2)) / a0;
    b.a1 = (-2.0f * ((A - 1.0f) + (A + 1.0f) * cw)) / a0;
    b.a2 = ((A + 1.0f) + (A - 1.0f) * cw - sA2) / a0;
    return b;
}

AudioRemaster::Biquad AudioRemaster::make_high_shelf(float sr, float freq, float db_gain, float q) {
    Biquad b;
    const float A = std::pow(10.0f, db_gain / 40.0f);
    const float w0 = 2.0f * kPi * freq / sr;
    const float cw = std::cos(w0);
    const float sw = std::sin(w0);
    const float alpha = sw / (2.0f * q);
    const float sA2 = 2.0f * std::sqrt(A) * alpha;
    const float a0 = (A + 1.0f) - (A - 1.0f) * cw + sA2;
    b.b0 = (A * ((A + 1.0f) + (A - 1.0f) * cw + sA2)) / a0;
    b.b1 = (-2.0f * A * ((A - 1.0f) + (A + 1.0f) * cw)) / a0;
    b.b2 = (A * ((A + 1.0f) + (A - 1.0f) * cw - sA2)) / a0;
    b.a1 = (2.0f * ((A - 1.0f) - (A + 1.0f) * cw)) / a0;
    b.a2 = ((A + 1.0f) - (A - 1.0f) * cw - sA2) / a0;
    return b;
}

AudioRemaster::Biquad AudioRemaster::make_peaking(float sr, float freq, float db_gain, float q) {
    Biquad b;
    const float A = std::pow(10.0f, db_gain / 40.0f);
    const float w0 = 2.0f * kPi * freq / sr;
    const float cw = std::cos(w0);
    const float sw = std::sin(w0);
    const float alpha = sw / (2.0f * q);
    const float a0 = 1.0f + alpha / A;
    b.b0 = (1.0f + alpha * A) / a0;
    b.b1 = (-2.0f * cw) / a0;
    b.b2 = (1.0f - alpha * A) / a0;
    b.a1 = (-2.0f * cw) / a0;
    b.a2 = (1.0f - alpha / A) / a0;
    return b;
}

AudioRemaster::Biquad AudioRemaster::make_highpass(float sr, float freq, float q) {
    Biquad b;
    const float w0 = 2.0f * kPi * freq / sr;
    const float cw = std::cos(w0);
    const float sw = std::sin(w0);
    const float alpha = sw / (2.0f * q);
    const float a0 = 1.0f + alpha;
    b.b0 = ((1.0f + cw) * 0.5f) / a0;
    b.b1 = (-(1.0f + cw)) / a0;
    b.b2 = ((1.0f + cw) * 0.5f) / a0;
    b.a1 = (-2.0f * cw) / a0;
    b.a2 = (1.0f - alpha) / a0;
    return b;
}

void AudioRemaster::design_filters() {
    const float sr = (float)sr_;
    // Voiced for the Taito EN board (ES5505 samples, 29.76 kHz):
    // Warm sub/kick punch (+3.5 dB @ 85 Hz), slight boxy-mid cleanup (-1.2 dB @ 480 Hz),
    // and crisp upper-harmonic presence (+4.2 dB @ 6.2 kHz).
    const Biquad lo = make_low_shelf(sr, 85.0f, 3.5f, 0.72f);
    const Biquad mi = make_peaking(sr, 480.0f, -1.2f, 0.85f);
    const Biquad hi = make_high_shelf(sr, 6200.0f, 4.2f, 0.70f);
    const Biquad ex = make_highpass(sr, 3600.0f, 0.707f);
    for (int c = 0; c < 2; ++c) {
        eq_low_[c] = lo;
        eq_mid_[c] = mi;
        eq_high_[c] = hi;
        exc_hp_[c] = ex;
    }
    side_hp_ = make_highpass(sr, 150.0f, 0.707f);

    // Prime-ratio delay lengths scaled to sample rate (stereo spread offset on R)
    const float scale = sr / 48000.0f;
    static const int kCombBase[4] = { 1217, 1361, 1493, 1619 };
    static const int kApBase[2] = { 241, 521 };
    for (int i = 0; i < 4; ++i) {
        comb_l_[i].len = std::clamp((int)(kCombBase[i] * scale), 64, Comb::MAX_LEN - 1);
        comb_r_[i].len = std::clamp((int)((kCombBase[i] + 29) * scale), 64, Comb::MAX_LEN - 1);
        comb_l_[i].fb = comb_r_[i].fb = 0.74f;
        comb_l_[i].damp = comb_r_[i].damp = 0.32f;
    }
    for (int i = 0; i < 2; ++i) {
        ap_l_[i].len = std::clamp((int)(kApBase[i] * scale), 32, Allpass::MAX_LEN - 1);
        ap_r_[i].len = std::clamp((int)((kApBase[i] + 19) * scale), 32, Allpass::MAX_LEN - 1);
        ap_l_[i].fb = ap_r_[i].fb = 0.5f;
    }
}

int16_t AudioRemaster::soft_limit(float x) {
    const float t = 0.85f * 32767.0f;
    const float r = 32767.0f - t;
    const float a = std::fabs(x);
    if (a <= t) return (int16_t)std::lrint(x);
    const float y = t + r * std::tanh((a - t) / r);
    return (int16_t)std::lrint(x < 0.0f ? -y : y);
}

void AudioRemaster::process(int16_t* stereo_lr, size_t frames, bool enabled, float gain) {
    const float target_mix = enabled ? 1.0f : 0.0f;
    // Fast path: fully bypassed (Original mode) — bit-exact to original host limiter
    if (!enabled && mix_ <= 0.0f) {
        for (size_t i = 0; i < frames * 2; ++i) {
            stereo_lr[i] = soft_limit((float)stereo_lr[i] * gain);
        }
        return;
    }

    const float inv_s16 = 1.0f / 32768.0f;
    for (size_t i = 0; i < frames; ++i) {
        // Smooth crossfade parameter
        if (mix_ < target_mix) mix_ = std::min(target_mix, mix_ + mix_step_);
        else if (mix_ > target_mix) mix_ = std::max(target_mix, mix_ - mix_step_);

        // Original gain-staged stereo signal (normalized -1..+1)
        const float orig_l = (float)stereo_lr[i * 2 + 0] * gain * inv_s16;
        const float orig_r = (float)stereo_lr[i * 2 + 1] * gain * inv_s16;

        // 1. DC Blocker
        const float dc_l = orig_l - dc_x_[0] + 0.996f * dc_y_[0];
        dc_x_[0] = orig_l; dc_y_[0] = dc_l;
        const float dc_r = orig_r - dc_x_[1] + 0.996f * dc_y_[1];
        dc_x_[1] = orig_r; dc_y_[1] = dc_r;

        // 2. 3-Band Studio EQ
        float rl = eq_high_[0].tick(eq_mid_[0].tick(eq_low_[0].tick(dc_l)));
        float rr = eq_high_[1].tick(eq_mid_[1].tick(eq_low_[1].tick(dc_r)));

        // 3. Harmonic Exciter (synthesizes crisp upper harmonics on >3.6 kHz band)
        const float hi_l = exc_hp_[0].tick(rl);
        const float hi_r = exc_hp_[1].tick(rr);
        rl += 0.14f * std::tanh(hi_l * 2.2f);
        rr += 0.14f * std::tanh(hi_r * 2.2f);

        // 4. Bass-safe Mid/Side Stereo Widener
        const float mid = 0.5f * (rl + rr);
        const float side = 0.5f * (rl - rr);
        const float side_hi = side_hp_.tick(side);
        const float side_wide = (side - side_hi) * 0.85f + side_hi * 1.38f;
        rl = mid + side_wide;
        rr = mid - side_wide;

        // 5. Subtle Studio Plate Reverb (adds hall dimension without muddying transient SFX)
        const float rev_in = (rl + rr) * 0.25f;
        float wl = 0.0f, wr = 0.0f;
        for (int k = 0; k < 4; ++k) {
            wl += comb_l_[k].tick(rev_in);
            wr += comb_r_[k].tick(rev_in);
        }
        wl = ap_l_[1].tick(ap_l_[0].tick(wl * 0.25f));
        wr = ap_r_[1].tick(ap_r_[0].tick(wr * 0.25f));
        rl += wl * 0.14f;
        rr += wr * 0.14f;

        // 6. Soft-Knee Mastering Compressor (gentle 2.2:1 glue + makeup)
        const float peak = std::max(std::fabs(rl), std::fabs(rr));
        const float coeff = peak > env_ ? comp_att_ : comp_rel_;
        env_ += coeff * (peak - env_);
        float comp_gain = 1.08f; // slight makeup
        if (env_ > 0.35f) {
            const float over = env_ / 0.35f;
            comp_gain *= std::pow(over, -0.52f);
        }
        rl *= comp_gain;
        rr *= comp_gain;

        // Crossfade between Original and Remaster, then scale back to int16 + soft limiter
        const float out_l = (orig_l * (1.0f - mix_) + rl * mix_) * 32768.0f;
        const float out_r = (orig_r * (1.0f - mix_) + rr * mix_) * 32768.0f;
        stereo_lr[i * 2 + 0] = soft_limit(out_l);
        stereo_lr[i * 2 + 1] = soft_limit(out_r);
    }
}
