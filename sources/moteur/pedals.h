// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Jérôme Soler — JSG Guitar
#pragma once
/*
    Pédales intégrées de JSG Guitar — copie de Source/Pedals.h, sans JUCE.
    Le traitement du son est identique ; seules les fonctions de JUCE sont remplacées
    par leurs équivalents de dsp.h.
*/

#include "dsp.h"

#include <array>
#include <atomic>
#include <cstdint>
#include <cstdlib>
#include <memory>
#include <string>
#include <vector>
#if defined (__SSE2__) || defined (_M_X64)
 #include <emmintrin.h>
#endif

namespace jsg
{

inline constexpr int numSlots = 16;        // 2 rangées de 8 emplacements
inline constexpr int slotsPerRow = 8;      // rangée 1 : avant l'ampli ; rangée 2 : après le baffle
inline constexpr int maxPedalKnobs = 4;

/** Conversion position (0..1) -> valeur réelle d'un potard. */
struct KnobRange
{
    float min = 0.0f, max = 1.0f;
    bool  logarithmic = false;
    int   steps = 0;

    float toReal (float position) const noexcept
    {
        const float p = jlimit (0.0f, 1.0f, position);
        if (steps > 1)   return std::round (p * (float) (steps - 1));
        return logarithmic ? min * std::pow (max / min, p) : min + (max - min) * p;
    }
};

struct SlotData;

class Pedal
{
public:
    virtual ~Pedal() = default;
    virtual void prepare (double sampleRate, int maxBlockSize) = 0;
    virtual void reset() = 0;
    virtual void process (float* left, float* right, int numSamples, const float* knobs) noexcept = 0;
    virtual bool resetsWhenSwitchedOff() const noexcept { return true; }
    /** Tempo du logiciel hôte (0 : inconnu). Appelé avant process(), dans le fil audio. */
    virtual void setHostTempo (double) noexcept {}
    /** Réglages supplémentaires de l'emplacement (gardés par le moteur). Appelé avant process(). */
    virtual void setData (const SlotData&) noexcept {}
    /** Ce que la pédale est en train de jouer, pour l'interface (-1 : rien). */
    virtual int activity() const noexcept { return -1; }

protected:
    static float timeCoef (double sampleRate, double seconds) noexcept
    {
        return 1.0f - std::exp (-1.0f / (float) (sampleRate * jmax (1.0e-5, seconds)));
    }
};

//==============================================================================
class NoiseGatePedal final : public Pedal
{
public:
    void prepare (double sampleRate, int) override
    {
        fs = sampleRate;
        envRelease = std::exp (-1.0f / (float) (fs * 0.030));
        attack = timeCoef (fs, 0.0015);
        reset();
    }

    void reset() override { env = 0.0f; gain = 1.0f; open = true; }

    void process (float* left, float* right, int n, const float* knobs) noexcept override
    {
        const float threshold = dbToGain (knobs[0]);
        const float release = timeCoef (fs, 0.001 * (double) knobs[1]);

        for (int i = 0; i < n; ++i)
        {
            const float a = jmax (std::abs (left[i]), std::abs (right[i]));
            env = a > env ? a : env * envRelease;

            if (env > threshold)             open = true;
            else if (env < threshold * 0.5f) open = false;

            const float target = open ? 1.0f : 0.0f;
            gain += (target - gain) * (target > gain ? attack : release);
            gain = undenormalise (gain);
            left[i] *= gain;
            right[i] *= gain;
        }
    }

private:
    double fs = 48000.0;
    float envRelease = 0.999f, attack = 0.1f;
    float env = 0.0f, gain = 1.0f;
    bool open = true;
};

//==============================================================================
class CompressorPedal final : public Pedal
{
public:
    void prepare (double sampleRate, int) override
    {
        fs = sampleRate;
        release = timeCoef (fs, 0.150);
        reset();
    }

    void reset() override { env = 0.0f; }

    void process (float* left, float* right, int n, const float* knobs) noexcept override
    {
        const float attack    = timeCoef (fs, 0.001 * (double) knobs[1]);
        const float threshold = -18.0f - 2.4f * knobs[0];
        const float slope     = 0.75f;
        const float knee      = 6.0f;
        const float makeup    = -threshold * slope * 0.65f + (knobs[2] - 5.0f) * 2.4f;

        for (int i = 0; i < n; ++i)
        {
            const float a = jmax (std::abs (left[i]), std::abs (right[i]));
            env += (a - env) * (a > env ? attack : release);

            const float over = 20.0f * std::log10 (env + 1.0e-9f) - threshold;
            float reduction = 0.0f;

            if (over >= knee * 0.5f)        reduction = over * slope;
            else if (over > -knee * 0.5f)   reduction = (over + knee * 0.5f) * (over + knee * 0.5f) / (2.0f * knee) * slope;

            const float g = std::pow (10.0f, (makeup - reduction) * 0.05f);
            left[i] *= g;
            right[i] *= g;
        }
    }

private:
    double fs = 48000.0;
    float release = 0.001f, env = 0.0f;
};

//==============================================================================
class DrivePedal final : public Pedal
{
public:
    enum class Voice { screamer, overdrive, distortion, fuzz };

    explicit DrivePedal (Voice voiceToUse) : voice (voiceToUse) {}

    void prepare (double sampleRate, int maxBlockSize) override
    {
        osRate = sampleRate * 4.0;
        oversampler.prepare (maxBlockSize);
        mono.assign ((size_t) maxBlockSize, 0.0f);
        smooth = (double) timeCoef (osRate, 0.020);
        fuzzCoef = (double) timeCoef (osRate, 0.015);
        highPass.setHighPass (osRate, config().highPassHz, 0.7071);
        shownTone = -1.0f;
        reset();
    }

    void reset() override
    {
        oversampler.reset();
        highPass.reset();
        lowPass.reset();
        gain = -1.0;
        fuzzEnv = 0.0;
    }

    void process (float* left, float* right, int n, const float* knobs) noexcept override
    {
        const auto c = config();
        const double drive = (double) jlimit (0.0f, 10.0f, knobs[0]) * 0.1;
        const double target = std::pow (10.0, jmap (drive, c.minDb, c.maxDb) / 20.0);
        const double level = 0.35 * std::pow (10.0, ((double) knobs[2] - 5.0) * 2.4 / 20.0);
        if (gain < 0.0) gain = target;

        if (std::abs (knobs[1] - shownTone) > 1.0e-3f)
        {
            shownTone = knobs[1];
            lowPass.setLowPass (osRate, c.toneMinHz * std::pow (c.toneMaxHz / c.toneMinHz, (double) shownTone * 0.1), 0.7071);
        }

        for (int i = 0; i < n; ++i)
            mono[(size_t) i] = 0.5f * (left[i] + right[i]);

        float* u = oversampler.up (mono.data(), n);
        const int upN = n * 4;

        for (int j = 0; j < upN; ++j)
        {
            gain += (target - gain) * smooth;

            const double v = (double) u[j];
            const double x = highPass.process (v) * gain;
            double y;

            switch (voice)
            {
                case Voice::screamer:   y = std::tanh (x) + v;                                   break;
                case Voice::distortion: y = x / std::sqrt (std::sqrt (1.0 + x * x * x * x));     break;
                case Voice::fuzz:
                {
                    fuzzEnv += (std::abs (x) - fuzzEnv) * fuzzCoef;
                    const double shifted = x - 0.45 * fuzzEnv;
                    y = shifted >= 0.0 ? 1.0 - std::exp (-shifted) : -0.6 * (1.0 - std::exp (2.5 * shifted));
                    break;
                }
                case Voice::overdrive:
                default:                y = std::tanh (x + 0.3) - std::tanh (0.3);               break;
            }

            u[j] = (float) (lowPass.process (y) * level);
        }

        oversampler.down (mono.data(), n);

        std::copy_n (mono.data(), n, left);
        std::copy_n (mono.data(), n, right);
    }

private:
    struct Config { double highPassHz, minDb, maxDb, toneMinHz, toneMaxHz; };

    Config config() const noexcept
    {
        switch (voice)
        {
            case Voice::screamer:   return { 720.0,  6.0, 40.0, 1500.0, 6500.0 };
            case Voice::distortion: return {  90.0, 10.0, 50.0, 1800.0, 9000.0 };
            case Voice::fuzz:       return {  50.0, 20.0, 56.0, 1200.0, 6000.0 };
            case Voice::overdrive:
            default:                return { 120.0,  0.0, 36.0, 1800.0, 9000.0 };
        }
    }

    Voice voice;
    double osRate = 192000.0;
    Oversampler4 oversampler;
    std::vector<float> mono;
    Biquad highPass, lowPass;
    double gain = -1.0, smooth = 0.001, fuzzEnv = 0.0, fuzzCoef = 0.001;
    float shownTone = -1.0f;
};

//==============================================================================
class DelayLine
{
public:
    void prepare (int maxDelaySamples)
    {
        buffer.assign ((size_t) nextPowerOfTwo (maxDelaySamples + 8), 0.0f);
        mask = (int) buffer.size() - 1;
        writeIndex = 0;
    }

    void reset() noexcept { std::fill (buffer.begin(), buffer.end(), 0.0f); writeIndex = 0; }

    inline void write (float value) noexcept
    {
        buffer[(size_t) writeIndex] = value;
        writeIndex = (writeIndex + 1) & mask;
    }

    inline float read (float delay) const noexcept
    {
        const float position = (float) writeIndex - delay;
        const int   whole    = (int) std::floor (position);
        const float frac     = position - (float) whole;
        const float a = buffer[(size_t) (whole & mask)];
        const float b = buffer[(size_t) ((whole + 1) & mask)];
        return a + (b - a) * frac;
    }

private:
    std::vector<float> buffer;
    int mask = 0, writeIndex = 0;
};

//==============================================================================
class ChorusPedal final : public Pedal
{
public:
    void prepare (double sampleRate, int) override
    {
        fs = sampleRate;
        for (auto& line : lines) line.prepare ((int) (fs * 0.05));
        reset();
    }

    void reset() override
    {
        for (auto& line : lines) line.reset();
        phase = 0.0;
    }

    void process (float* left, float* right, int n, const float* knobs) noexcept override
    {
        const double step = twoPi * (double) knobs[0] / fs;
        const float base  = (float) (fs * 0.012);
        const float depth = (float) (fs * 0.0055) * knobs[1] * 0.1f;
        const float mix   = knobs[2] * 0.1f;
        const float dry   = 1.0f - 0.35f * mix;

        for (int i = 0; i < n; ++i)
        {
            lines[0].write (left[i]);
            lines[1].write (right[i]);

            const float wetL = lines[0].read (1.0f + base + depth * (float) std::sin (phase));
            const float wetR = lines[1].read (1.0f + base + depth * (float) std::cos (phase));

            left[i]  = left[i]  * dry + wetL * mix * 0.7f;
            right[i] = right[i] * dry + wetR * mix * 0.7f;

            phase += step;
            if (phase > twoPi) phase -= twoPi;
        }
    }

private:
    double fs = 48000.0, phase = 0.0;
    std::array<DelayLine, 2> lines;
};

//==============================================================================
class DelayPedal final : public Pedal
{
public:
    void prepare (double sampleRate, int) override
    {
        fs = sampleRate;
        for (auto& line : lines) line.prepare ((int) (fs * 1.3));
        toneCoef = timeCoef (fs, 1.0 / (twoPi * 3800.0));
        glide = timeCoef (fs, 0.24);
        reset();
    }

    void reset() override
    {
        for (auto& line : lines) line.reset();
        tone = { 0.0f, 0.0f };
        delaySamples = -1.0f;
    }

    void process (float* left, float* right, int n, const float* knobs) noexcept override
    {
        const float target   = (float) (fs * 0.001) * knobs[0];
        const float feedback = jlimit (0.0f, 0.9f, knobs[1] * 0.09f);
        const float level    = knobs[2] * 0.1f;
        if (delaySamples < 0.0f) delaySamples = target;

        float* io[2] = { left, right };

        for (int i = 0; i < n; ++i)
        {
            delaySamples += (target - delaySamples) * glide;

            for (size_t ch = 0; ch < 2; ++ch)
            {
                const float echo = lines[ch].read (delaySamples);
                tone[ch] = undenormalise (tone[ch] + (echo - tone[ch]) * toneCoef);
                lines[ch].write (io[ch][i] + tone[ch] * feedback);
                io[ch][i] += tone[ch] * level;
            }
        }
    }

private:
    double fs = 48000.0;
    std::array<DelayLine, 2> lines;
    std::array<float, 2> tone { 0.0f, 0.0f };
    float toneCoef = 0.4f, glide = 0.0001f, delaySamples = -1.0f;
};

//==============================================================================
class ReverbPedal final : public Pedal
{
public:
    void prepare (double sampleRate, int) override   { reverb.setSampleRate (sampleRate); reverb.reset(); }
    void reset() override                            { reverb.reset(); }

    void process (float* left, float* right, int n, const float* knobs) noexcept override
    {
        const float mix = knobs[0] * 0.1f;

        Reverb::Parameters p;
        p.roomSize   = 0.30f + 0.065f * knobs[1];
        p.damping    = 0.85f - 0.07f * knobs[2];
        p.width      = 1.0f;
        p.wetLevel   = 0.25f * mix;
        p.dryLevel   = 0.5f * (1.0f - 0.25f * mix);
        p.freezeMode = 0.0f;
        reverb.setParameters (p);
        reverb.processStereo (left, right, n);
    }

private:
    Reverb reverb;
};

//==============================================================================
class TremoloPedal final : public Pedal
{
public:
    void prepare (double sampleRate, int) override { fs = sampleRate; reset(); }
    void reset() override { phase = 0.0; }

    void process (float* left, float* right, int n, const float* knobs) noexcept override
    {
        const double step  = twoPi * (double) knobs[0] / fs;
        const float  depth = knobs[1] * 0.1f;

        for (int i = 0; i < n; ++i)
        {
            const float gain = 1.0f - depth * (0.5f - 0.5f * (float) std::cos (phase));
            left[i]  *= gain;
            right[i] *= gain;

            phase += step;
            if (phase > twoPi) phase -= twoPi;
        }
    }

private:
    double fs = 48000.0, phase = 0.0;
};

//==============================================================================
/** Arpégiateur : la note tenue est transposée pas à pas sur les notes d'un accord.
    Chaque attaque de médiator repart de la première note du motif.
    La fondamentale passe sans retard ; les autres notes viennent d'un transposeur dont les
    raccords tombent sur le même point de l'onde (corrélation), pour rester propres dans l'ampli. */
class ArpeggioPedal : public Pedal
{
public:
    static constexpr int numChords = 10, numPatterns = 5;
    static constexpr int tempoBase = 37;       // 37 à 39 : tempo du logiciel hôte ; 40 à 240 : BPM (croches)

    void prepare (double sampleRate, int) override
    {
        fs = sampleRate;
        decimation = jmax (1, (int) std::lround (fs / 12000.0));
        fadeLength = (int) (fs * 0.006);
        lagMin = (int) (fs * 0.008);
        lagMax = (int) (fs * 0.036);           // une période du si grave de la basse
        const int size = nextPowerOfTwo ((int) (fs * 0.200));
        for (auto& b : ring) b.assign ((size_t) size, 0.0f);
        mask = size - 1;
        low.assign ((size_t) nextPowerOfTwo (size / decimation), 0.0f);
        lowMask = (int) low.size() - 1;
        window = (int) (fs * 0.012) / decimation;
        fastRelease = std::exp (-1.0f / (float) (fs * 0.060));   // plus long que la période du si grave
        slowCoef = timeCoef (fs, 0.040);
        reset();
    }

    void reset() override
    {
        for (auto& b : ring) std::fill (b.begin(), b.end(), 0.0f);
        std::fill (low.begin(), low.end(), 0.0f);
        written = 0; lowSum = 0.0f;
        fast = slow = 0.0f;
        sincePick = 1 << 28;
        for (auto& v : voices) v = {};
        idle = true;
        step = 0; clock = 0.0; seed = 0x4a53473u; lastNote = -1;
        mix = -1.0f;
        startVoice (0, 1);
        voices[(size_t) current].gain = 1.0f;
        voices[(size_t) current].age = -1.0f;
    }

    void setHostTempo (double bpm) noexcept override { hostTempo = bpm; }

    void process (float* left, float* right, int n, const float* knobs) noexcept override
    {
        const int chord   = jlimit (0, numChords - 1, (int) std::lround (knobs[0]));
        const int pattern = jlimit (0, numPatterns - 1, (int) std::lround (knobs[1]));
        const double stepLength = fs / notesPerSecond ((int) std::lround (knobs[2]) + tempoBase);
        const float mixTarget = jlimit (0.0f, 1.0f, knobs[3] * 0.1f);
        if (mix < 0.0f) mix = mixTarget;
        const float mixCoef  = timeCoef (fs, 0.010);
        const float envCoef  = std::exp (-1.0f / (float) (stepLength * 0.40));

        for (int i = 0; i < n; ++i)
        {
            const float inL = left[i], inR = right[i];
            write (inL, inR);

            if (detectPick (jmax (std::abs (inL), std::abs (inR))))
            {
                step = 0; clock = 0.0;
                playStep (chord, pattern, (int) (fs * 0.0012));
                idle = false;
            }
            else if (! idle)
            {
                if (fast < 0.0006f)                 // -64 dB : la corde est éteinte, on attend la prochaine attaque
                {
                    idle = true;
                    startVoice (0, (int) (fs * 0.005));
                    voices[(size_t) current].age = -1.0f;
                }
                else if ((clock += 1.0) >= stepLength)
                {
                    clock -= stepLength;
                    ++step;
                    playStep (chord, pattern, (int) (fs * 0.003));
                }
            }

            float wetL = 0.0f, wetR = 0.0f;
            for (auto& v : voices)
                if (v.active) render (v, envCoef, wetL, wetR);

            mix += (mixTarget - mix) * mixCoef;
            left[i]  = inL + (wetL - inL) * mix;
            right[i] = inR + (wetR - inR) * mix;
        }
    }

protected:
    struct Voice
    {
        bool   active = false;
        double ratio = 1.0;
        double delay = 0.0, nextDelay = 0.0;   // lecture, et lecture suivante pendant un raccord
        int    fade = 0;                       // échantillons restants du raccord
        float  gain = 0.0f, gainTarget = 0.0f, gainStep = 0.0f;
        float  age = 1.0f;                     // enveloppe du pas : 1 puis décroît ; < 0 : pas d'enveloppe
        float  level = 1.0f;                   // volume du pas
    };

    double notesPerSecond (int tempo) const noexcept
    {
        const double host = hostTempo >= 20.0 && hostTempo <= 400.0 ? hostTempo : 120.0;
        if (tempo == 37) return host / 60.0 * 4.0;      // doubles croches
        if (tempo == 38) return host / 60.0 * 3.0;      // triolets de croches
        if (tempo == 39) return host / 60.0 * 2.0;      // croches
        return jlimit (40, 240, tempo) / 60.0 * 2.0;
    }

    /** Transposition (demi-tons) du pas courant. */
    int noteFor (int chord, int pattern) noexcept
    {
        struct Chord { int count; int notes[5]; };
        static constexpr Chord chords[numChords] = {
            { 2, { 0, 12 } },             // octave
            { 3, { 0, 7, 12 } },          // quinte
            { 4, { 0, 4, 7, 12 } },       // majeur
            { 4, { 0, 3, 7, 12 } },       // mineur
            { 4, { 0, 2, 7, 12 } },       // sus2
            { 4, { 0, 5, 7, 12 } },       // sus4
            { 5, { 0, 4, 7, 10, 12 } },   // 7
            { 5, { 0, 4, 7, 11, 12 } },   // majeur 7
            { 5, { 0, 3, 7, 10, 12 } },   // mineur 7
            { 4, { 0, 3, 6, 12 } },       // diminué
        };
        const auto& c = chords[chord];
        const int count = c.count;
        int index = 0;

        switch (pattern)
        {
            case 1:  index = count - 1 - step % count; break;                       // descend
            case 2:                                                                  // aller-retour
            {
                const int length = 2 * (count - 1), s = step % length;
                index = s < count ? s : length - s;
                break;
            }
            case 3:  index = step % 2 == 0 ? 0 : 1 + (step / 2) % (count - 1); break;   // fondamentale alternée
            case 4:                                                                  // hasard, sans répéter la même note
                if (step > 0)
                {
                    seed = seed * 1664525u + 1013904223u;
                    index = (int) ((seed >> 16) % (uint32_t) count);
                    if (index == lastNote) index = (index + 1) % count;
                }
                break;
            default: index = step % count; break;                                    // monte
        }
        lastNote = index;
        return c.notes[index];
    }

    void playStep (int chord, int pattern, int fadeSamples) noexcept   { startVoice (noteFor (chord, pattern), fadeSamples); }

    void startVoice (int semitones, int fadeSamples) noexcept
    {
        const float slope = 1.0f / (float) jmax (1, fadeSamples);
        for (auto& v : voices)
            if (v.active) { v.gainTarget = 0.0f; v.gainStep = jmax (slope * v.gain, 1.0e-5f); }

        // La voix libre, sinon la plus faible
        int pick = 0;
        for (int k = 0; k < (int) voices.size(); ++k)
        {
            if (! voices[(size_t) k].active) { pick = k; break; }
            if (voices[(size_t) k].gain < voices[(size_t) pick].gain) pick = k;
        }

        auto& v = voices[(size_t) pick];
        v = {};
        v.active = true;
        v.ratio = std::pow (2.0, semitones / 12.0);
        v.delay = semitones == 0 ? 0.0 : startDelay (v.ratio);
        v.gainTarget = 1.0f;
        v.gainStep = slope;
        current = pick;
    }

    double startDelay (double ratio) const noexcept   { return jmax (0.0, ratio - 1.0) * fadeLength + 4.0; }

    void write (float l, float r) noexcept
    {
        const size_t w = (size_t) (written & mask);
        ring[0][w] = l;
        ring[1][w] = r;
        lowSum += l + r;
        if (++written % decimation == 0)
        {
            low[(size_t) ((written / decimation - 1) & lowMask)] = lowSum;
            lowSum = 0.0f;
        }
    }

    /** Une corde vient d'être attaquée : le niveau dépasse nettement sa moyenne récente. */
    bool detectPick (float level) noexcept
    {
        fast = level > fast ? level : fast * fastRelease;
        slow += (fast - slow) * slowCoef;
        if (sincePick < (1 << 28)) ++sincePick;
        if (fast < 0.003f || fast < slow * 1.55f || sincePick < (int) (fs * 0.070)) return false;
        sincePick = 0;
        slow = fast;                          // un seul déclenchement par attaque
        return true;
    }

    float read (int channel, double delay) const noexcept
    {
        // delay = 0 : le dernier échantillon écrit. Interpolation cubique (Hermite).
        const double position = (double) ((written - 1) & mask) - delay + (double) (mask + 1);
        const int whole = (int) position;
        const float f = (float) (position - whole);
        const auto& b = ring[(size_t) channel];
        const float x1 = b[(size_t) (whole & mask)];
        if (f == 0.0f) return x1;
        const float x0 = b[(size_t) ((whole - 1) & mask)], x2 = b[(size_t) ((whole + 1) & mask)], x3 = b[(size_t) ((whole + 2) & mask)];
        const float c1 = 0.5f * (x2 - x0), c2 = x0 - 2.5f * x1 + 2.0f * x2 - 0.5f * x3, c3 = 0.5f * (x3 - x0) + 1.5f * (x1 - x2);
        return ((c3 * f + c2) * f + c1) * f + x1;
    }

    void render (Voice& v, float envCoef, float& outL, float& outR) noexcept
    {
        float l, r;
        if (v.ratio == 1.0)
        {
            l = ring[0][(size_t) ((written - 1) & mask)];
            r = ring[1][(size_t) ((written - 1) & mask)];
        }
        else
        {
            if (v.fade == 0 && v.delay < startDelay (v.ratio))
            {
                v.nextDelay = v.delay + findLag (v.delay, v.ratio, 1);
                v.fade = fadeLength;
            }
            else if (v.fade == 0 && v.ratio < 1.0 && v.delay > lagMax + 6 * decimation)     // vers le grave : le retard grandit
            {
                v.nextDelay = v.delay - findLag (v.delay, v.ratio, -1);
                v.fade = fadeLength;
            }

            const double d = jmax (2.0, v.delay);
            l = read (0, d);
            r = read (1, d);

            if (v.fade > 0)
            {
                const float t = 1.0f - (float) v.fade / (float) fadeLength;
                const float w = t * t * (3.0f - 2.0f * t);
                l += (read (0, jmax (2.0, v.nextDelay)) - l) * w;
                r += (read (1, jmax (2.0, v.nextDelay)) - r) * w;
                v.nextDelay -= v.ratio - 1.0;
                if (--v.fade == 0) v.delay = v.nextDelay + v.ratio - 1.0;
            }
            v.delay -= v.ratio - 1.0;
        }

        // Fondu d'entrée / de sortie, et décroissance douce pour détacher les notes
        if (v.gain < v.gainTarget)      v.gain = jmin (v.gainTarget, v.gain + v.gainStep);
        else if (v.gain > v.gainTarget) v.gain = jmax (v.gainTarget, v.gain - v.gainStep);
        float g = v.gain * v.level;
        if (v.age >= 0.0f) { g *= 0.40f + 0.60f * v.age; v.age *= envCoef; }

        outL += l * g;
        outR += r * g;
        if (v.gain <= 0.0f && v.gainTarget <= 0.0f) v.active = false;
    }

    /** Recul (direction 1) ou avance (direction -1), en échantillons, où l'onde ressemble le plus à celle qu'on est en train de lire. */
    double findLag (double delay, double ratio, int direction) const noexcept
    {
        const int shortest = jmax (lagMin, (int) ((ratio - 1.0) * fadeLength * 1.25) + 8);
        int longest = lagMax;
        if (direction > 0 && sincePick < (1 << 28))            // rester après l'attaque quand c'est possible
            longest = jlimit (shortest + 1, lagMax, sincePick - (int) delay);

        const int end   = (int) ((written - 1 - (int) delay) / decimation) - 1;
        const int first = shortest / decimation, last = jmax (first + 1, longest / decimation);

        float best = -1.0e9f, a = 0.0f, b = 0.0f, c = 0.0f;
        int bestLag = first;
        float previous = 0.0f, before = 0.0f;
        for (int lag = first; lag <= last + 1; ++lag)
        {
            float cross = 0.0f, energy = 1.0e-9f;
            for (int k = 0; k < window; ++k)
            {
                const float x = low[(size_t) ((end - k) & lowMask)], y = low[(size_t) ((end - k - lag * direction) & lowMask)];
                cross += x * y;
                energy += y * y;
            }
            const float score = cross / std::sqrt (energy);
            if (lag > first && previous > best) { best = previous; bestLag = lag - 1; a = lag - 1 > first ? before : previous; b = previous; c = score; }
            before = previous;
            previous = score;
        }

        // Sommet entre deux points (parabole)
        const float curve = a - 2.0f * b + c;
        const float shift = curve < -1.0e-12f ? jlimit (-0.5f, 0.5f, 0.5f * (a - c) / curve) : 0.0f;
        return jmax ((double) shortest, ((double) bestLag + (double) shift) * decimation);
    }

    double fs = 48000.0, hostTempo = 0.0, clock = 0.0;
    std::array<std::vector<float>, 2> ring;
    std::vector<float> low;
    int mask = 0, lowMask = 0, decimation = 4, window = 1, fadeLength = 1, lagMin = 1, lagMax = 1;
    int64_t written = 0;
    float lowSum = 0.0f, fast = 0.0f, slow = 0.0f, fastRelease = 0.999f, slowCoef = 0.001f, mix = -1.0f;
    int sincePick = 1 << 28, step = 0, current = 0, lastNote = -1;
    uint32_t seed = 1;
    bool idle = true;
    std::array<Voice, 4> voices;
};

//==============================================================================
/** Réglages de la fenêtre de WAH AUTO (texte « wah,0,350,2200,… », même ordre que ui/js/wahdata.js). */
struct WahSettings
{
    int  character = 0;                        // classique, vocale, funk, synthé
    int  lowHz = 350, highHz = 2200;
    int  resonance = 45;                       // Q x 10
    int  attackMs = 12, releaseMs = 220;
    int  curve = 50;
    int  thresholdDb = -58;
    int  lows = 20;
    int  volumeDb = 0;
    bool reverse = false, adapt = true;

    static WahSettings fromText (const char* s)
    {
        WahSettings w;
        const auto next = [&s] (int lo, int hi, int fallback)
        {
            char* end = nullptr;
            const long x = std::strtol (s, &end, 10);
            if (end == s) return fallback;
            s = *end == ',' ? end + 1 : end;
            return (int) (x < lo ? lo : (x > hi ? hi : x));
        };
        w.character   = next (0, 3, w.character);
        w.lowHz       = next (150, 1200, w.lowHz);
        w.highHz      = next (600, 5000, w.highHz);
        w.resonance   = next (10, 150, w.resonance);
        w.attackMs    = next (1, 300, w.attackMs);
        w.releaseMs   = next (20, 2000, w.releaseMs);
        w.curve       = next (0, 100, w.curve);
        w.thresholdDb = next (-80, -20, w.thresholdDb);
        w.lows        = next (0, 100, w.lows);
        w.volumeDb    = next (-12, 12, w.volumeDb);
        w.reverse     = next (0, 1, w.reverse) != 0;
        w.adapt       = next (0, 1, w.adapt) != 0;
        return w;
    }
};

//==============================================================================
/** Réglages de la fenêtre de KARAMEL (texte « dist,0,45,35,… », même ordre que ui/js/distdata.js). */
struct DistortionSettings
{
    int  character = 0;                        // karamel, velours, acier, cosmos
    int  grain = 45, asym = 35, bloom = 55, octave = 0, touch = 35;
    int  tightHz = 110, lows = 35, gateDb = -80, mix = 100;      // gateDb = -80 : noise gate éteint
    int  boostMode = 2, boostDb = 7, boostMid = 4;               // boost : 0 volume, 1 saturation, 2 les deux
    bool eqOn = true;
    int  eqPlace = 0, eqWidth = 9;                               // 0 : après la saturation, 1 : avant ; Q x 10
    std::array<int, 5> eqHz { 110, 300, 800, 2500, 6000 }, eqDb { 0, 0, 0, 0, 0 };

    static DistortionSettings fromText (const char* s)
    {
        DistortionSettings d;
        const auto next = [&s] (int lo, int hi, int fallback)
        {
            char* end = nullptr;
            const long x = std::strtol (s, &end, 10);
            if (end == s) return fallback;
            s = *end == ',' ? end + 1 : end;
            return (int) (x < lo ? lo : (x > hi ? hi : x));
        };
        d.character = next (0, 3, d.character);
        d.grain     = next (0, 100, d.grain);
        d.asym      = next (0, 100, d.asym);
        d.bloom     = next (0, 100, d.bloom);
        d.octave    = next (0, 100, d.octave);
        d.touch     = next (0, 100, d.touch);
        d.tightHz   = next (30, 500, d.tightHz);
        d.lows      = next (0, 100, d.lows);
        d.gateDb    = next (-80, -30, d.gateDb);
        d.mix       = next (0, 100, d.mix);
        d.boostMode = next (0, 2, d.boostMode);
        d.boostDb   = next (1, 20, d.boostDb);
        d.boostMid  = next (0, 12, d.boostMid);
        d.eqOn      = next (0, 1, d.eqOn) != 0;
        d.eqPlace   = next (0, 1, d.eqPlace);
        d.eqWidth   = next (3, 40, d.eqWidth);
        for (auto& hz : d.eqHz) hz = next (40, 12000, hz);
        for (auto& db : d.eqDb) db = next (-15, 15, db);
        return d;
    }
};

//==============================================================================
/** Réglages de la fenêtre d'ORBITE (texte « orb,1,40,… », même ordre que ui/js/orbitdata.js). */
struct OrbitSettings
{
    int path = 1, amplitude = 45, speed = 8;             // fixe, cercle, huit, errance, mon jeu ; speed : tours par seconde x 100
    int size = 50, density = 55, spread = 80, reverse = 15;
    int harmony = 2, harmonyAmount = 30;                 // unisson, octaves, quintes, suspendu, majeur, mineur
    int space = 45, length = 65, memory = 30;            // réverbération, sa durée, réinjection
    int duck = 45, hold = 50;                            // s'efface quand on joue ; prolonge quand on s'arrête
    int toneHz = 9000, tempo = 120, volumeDb = 0;        // tempo 39 : celui du logiciel hôte

    static OrbitSettings fromText (const char* s)
    {
        OrbitSettings o;
        const auto next = [&s] (int lo, int hi, int fallback)
        {
            char* end = nullptr;
            const long x = std::strtol (s, &end, 10);
            if (end == s) return fallback;
            s = *end == ',' ? end + 1 : end;
            return (int) (x < lo ? lo : (x > hi ? hi : x));
        };
        o.path          = next (0, 4, o.path);
        o.amplitude     = next (0, 100, o.amplitude);
        o.speed         = next (1, 200, o.speed);
        o.size          = next (0, 100, o.size);
        o.density       = next (0, 100, o.density);
        o.spread        = next (0, 100, o.spread);
        o.reverse       = next (0, 100, o.reverse);
        o.harmony       = next (0, 5, o.harmony);
        o.harmonyAmount = next (0, 100, o.harmonyAmount);
        o.space         = next (0, 100, o.space);
        o.length        = next (0, 100, o.length);
        o.memory        = next (0, 100, o.memory);
        o.duck          = next (0, 100, o.duck);
        o.hold          = next (0, 100, o.hold);
        o.toneHz        = next (800, 16000, o.toneHz);
        o.tempo         = next (39, 240, o.tempo);
        o.volumeDb      = next (-12, 12, o.volumeDb);
        return o;
    }
};

//==============================================================================
/** Réglages de la fenêtre de GRAVITÉ (texte « grav,0,70,… », même ordre que ui/js/gravitydata.js). */
struct GravitySettings
{
    int  down2 = 0, down1 = 75, fifth = 0, up1 = 60, up2 = 0;       // volume de chaque voix, en %
    int  lowOnly = 60, attackMs = 0, touch = 0, width = 50;
    int  character = 0;                                              // pur, orgue, néon, verre
    int  toneHz = 7000, lowCutHz = 30, volumeDb = 0;
    int  launchTo = 12, launchMs = 250, returnMs = 250, launchMode = 0;   // saut : demi-tons ; 0 reste, 1 aller-retour
    bool launchAll = true;                                           // toute la guitare, ou seulement les octaves

    static GravitySettings fromText (const char* s)
    {
        GravitySettings g;
        const auto next = [&s] (int lo, int hi, int fallback)
        {
            char* end = nullptr;
            const long x = std::strtol (s, &end, 10);
            if (end == s) return fallback;
            s = *end == ',' ? end + 1 : end;
            return (int) (x < lo ? lo : (x > hi ? hi : x));
        };
        g.down2      = next (0, 100, g.down2);
        g.down1      = next (0, 100, g.down1);
        g.fifth      = next (0, 100, g.fifth);
        g.up1        = next (0, 100, g.up1);
        g.up2        = next (0, 100, g.up2);
        g.lowOnly    = next (0, 100, g.lowOnly);
        g.attackMs   = next (0, 1500, g.attackMs);
        g.touch      = next (0, 100, g.touch);
        g.width      = next (0, 100, g.width);
        g.character  = next (0, 3, g.character);
        g.toneHz     = next (500, 12000, g.toneHz);
        g.lowCutHz   = next (20, 400, g.lowCutHz);
        g.volumeDb   = next (-12, 12, g.volumeDb);
        g.launchTo   = next (-24, 24, g.launchTo);
        g.launchMs   = next (20, 5000, g.launchMs);
        g.returnMs   = next (20, 5000, g.returnMs);
        g.launchMode = next (0, 1, g.launchMode);
        g.launchAll  = next (0, 1, g.launchAll) != 0;
        return g;
    }
};

//==============================================================================
/** Réglages propres à une pédale, en plus de ses 4 potards : les 12 arpèges d'ARPÈGE 2, ou ceux de WAH AUTO.
    Même disposition que dans l'interface (ui/js/arpdata.js). */
struct SlotData
{
    static constexpr int numNotes = 12, maxSteps = 16, noteSize = 6 + 2 * maxSteps, size = numNotes * noteSize;
    static constexpr int rest = -99;
    enum Field { fOn, fSound, fDivision, fLength, fGate, fOnce, fSteps, fLevels = fSteps + maxSteps };

    std::array<int16_t, size> v {};
    WahSettings wah;
    DistortionSettings dist;
    OrbitSettings orbit;
    GravitySettings gravity;

    int get (int note, int field) const noexcept   { return v[(size_t) (note * noteSize + field)]; }

    /** Texte « 1,-1,2,… » venu de l'interface, d'un preset ou d'un projet. Les valeurs sont bornées. */
    static SlotData fromText (const std::string& text)
    {
        SlotData d;
        const char* s = text.c_str();
        if (text.rfind ("wah,", 0) == 0) { d.wah = WahSettings::fromText (s + 4); return d; }
        if (text.rfind ("dist,", 0) == 0) { d.dist = DistortionSettings::fromText (s + 5); return d; }
        if (text.rfind ("orb,", 0) == 0) { d.orbit = OrbitSettings::fromText (s + 4); return d; }
        if (text.rfind ("grav,", 0) == 0) { d.gravity = GravitySettings::fromText (s + 5); return d; }
        for (int i = 0; i < size && *s != 0; ++i)
        {
            char* end = nullptr;
            const long x = std::strtol (s, &end, 10);
            if (end == s) break;
            s = *end == ',' ? end + 1 : end;
            const int f = i % noteSize;
            const auto limit = [x] (long lo, long hi) { return (int16_t) (x < lo ? lo : (x > hi ? hi : x)); };
            d.v[(size_t) i] = f == fOn || f == fOnce ? limit (0, 1)
                            : f == fSound            ? limit (-1, 4)
                            : f == fDivision         ? limit (0, 4)
                            : f == fLength           ? limit (1, maxSteps)
                            : f == fGate             ? limit (5, 100)
                            : f < fLevels            ? (x == rest ? (int16_t) rest : limit (-12, 24))
                                                     : limit (0, 100);
        }
        return d;
    }
};

//==============================================================================
/** Arpégiateur n° 2 : reconnaît la note jouée et lance l'arpège réglé pour cette note (12 arpèges).
    Cinq sons : la guitare transposée, ou quatre instruments de synthèse accordés sur la note. */
class NoteArpeggioPedal final : public ArpeggioPedal
{
public:
    enum Sound { guitar, harp, bell, synth, organ };
    static constexpr int tempoBase = 39;       // 39 : tempo du logiciel hôte ; 40 à 240 : BPM

    void setData (const SlotData& d) noexcept override { data = &d; }
    int  activity() const noexcept override            { return shown.load (std::memory_order_relaxed); }

    void prepare (double sampleRate, int block) override
    {
        ArpeggioPedal::prepare (sampleRate, block);
        lowRate = fs / decimation;
        maxLag = (int) (lowRate / 29.0);
        scratch.assign ((size_t) (maxLag + analysis + 8), 0.0f);
        score.assign ((size_t) (maxLag + 4), 0.0f);
    }

    void reset() override
    {
        ArpeggioPedal::reset();
        for (auto& v : voices) v = {};
        for (auto& v : tones) v = {};
        playing = searching = false;
        note = candidate = -1;
        agree = 0; hop = 0; gateOpen = false; finished = false;
        peak = 0.0f; levelGain = -1.0f;
        shown.store (-1, std::memory_order_relaxed);
    }

    void process (float* left, float* right, int n, const float* knobs) noexcept override
    {
        globalSound = jlimit (0, 4, (int) std::lround (knobs[0]));
        const int tempo = (int) std::lround (knobs[1]) + tempoBase;
        const double bpm = tempo <= 39 ? (hostTempo >= 20.0 && hostTempo <= 400.0 ? hostTempo : 120.0) : (double) tempo;
        const float levelTarget = dbToGain ((knobs[2] - 5.0f) * 2.4f);
        const float mixTarget = jlimit (0.0f, 1.0f, knobs[3] * 0.1f);
        if (mix < 0.0f) mix = mixTarget;
        if (levelGain < 0.0f) levelGain = levelTarget;
        const float coef = timeCoef (fs, 0.010);
        const int hopFast = (int) (fs * 0.004), hopSlow = (int) (fs * 0.012);

        double stepLength = playing ? lengthOfStep (bpm) : fs;
        float envCoef = std::exp (-1.0f / (float) (stepLength * 0.60));

        for (int i = 0; i < n; ++i)
        {
            const float inL = left[i], inR = right[i];
            write (inL, inR);

            if (detectPick (jmax (std::abs (inL), std::abs (inR))))
            {
                searching = true;
                candidate = -1; agree = 0; hop = 0; peak = 0.0f;
                if (globalSound == guitar) passThrough (0.0012);     // l'attaque passe tout de suite
            }
            peak = jmax (peak, fast);

            bool started = false;
            if (++hop >= (searching ? hopFast : hopSlow))
            {
                hop = 0;
                if (fast > quietLevel()) started = listen();
            }

            if (playing && fast < quietLevel()) stop();

            if (started) { stepLength = lengthOfStep (bpm); envCoef = std::exp (-1.0f / (float) (stepLength * 0.60)); }
            else if (playing && ! finished)
            {
                clock += 1.0;
                if (gateOpen && data != nullptr && clock >= stepLength * data->get (note % 12, SlotData::fGate) * 0.01) release();
                if (clock >= stepLength)
                {
                    clock -= stepLength;
                    if (++step >= data->get (note % 12, SlotData::fLength))
                    {
                        step = 0;
                        if (data->get (note % 12, SlotData::fOnce) != 0) { finished = true; release(); shown.store (note % 12 * 32 + 31, std::memory_order_relaxed); }
                    }
                    if (! finished) trigger();
                    stepLength = lengthOfStep (bpm);
                }
            }

            float wetL = 0.0f, wetR = 0.0f;
            for (auto& v : voices) if (v.active) render (v, envCoef, wetL, wetR);
            float tone = 0.0f;
            for (auto& t : tones)  if (t.active) tone += renderTone (t);

            mix += (mixTarget - mix) * coef;
            levelGain += (levelTarget - levelGain) * coef;
            const float dry = jmin (1.0f, 2.0f - 2.0f * mix), wet = jmin (1.0f, 2.0f * mix) * levelGain;
            left[i]  = inL * dry + (wetL + tone) * wet;
            right[i] = inR * dry + (wetR + tone) * wet;
        }
    }

private:
    static constexpr int analysis = 480;       // 40 ms à 12 kHz

    float quietLevel() const noexcept { return jmax (0.0015f, 0.02f * peak); }

    double lengthOfStep (double bpm) const noexcept
    {
        static constexpr double perBeat[] = { 1.0, 2.0, 3.0, 4.0, 6.0 };   // noires, croches, triolets, doubles, sextolets
        const int d = data != nullptr && note >= 0 ? data->get (note % 12, SlotData::fDivision) : 1;
        return fs * 60.0 / bpm / perBeat[jlimit (0, 4, d)];
    }

    //--- Quelle note ? ---------------------------------------------------------
    /** Une mesure de hauteur. Vrai si un arpège vient de démarrer. */
    bool listen() noexcept
    {
        const float midi = measurePitch();
        if (midi < 0.0f) { agree = 0; return false; }

        // Note tenue : un petit écart (vibrato, justesse) ne change rien
        if (! searching && note >= 0 && std::abs (midi - (float) note) < 0.70f) { agree = 0; return false; }
        // Un saut d'octave exacte sans attaque : c'est un harmonique qui domine, pas une nouvelle note
        if (! searching && note >= 0 && std::abs (std::abs (midi - (float) note) - 12.0f) < 0.5f) { agree = 0; return false; }

        const int m = (int) std::lround (midi);
        if (m == candidate) ++agree; else { candidate = m; agree = 1; }
        // Après l'attaque : deux mesures d'accord, trois dans les 20 premières ms (bruit du médiator). Liaison, glissé : trois.
        if (agree < (searching && sincePick > (int) (fs * 0.020) ? 2 : 3)) return false;

        const bool fromPick = searching;
        searching = false;
        agree = 0;
        note = candidate;
        begin (fromPick);
        return true;
    }

    /** Autocorrélation normalisée du signal réduit à 12 kHz ; -1 si aucune note nette. */
    float measurePitch() noexcept
    {
        const int since = (int) jmin ((int64_t) (1 << 20), (int64_t) sincePick / decimation);
        const int available = jmin (since, maxLag + analysis);
        const int last = jmin (maxLag, available / 2);
        const int first = jmax (4, (int) (lowRate / 1500.0));
        if (last < first + 4) return -1.0f;

        const int end = (int) ((written / decimation) & lowMask);
        for (int k = 0; k < available; ++k) scratch[(size_t) k] = low[(size_t) ((end - available + k) & lowMask)];

        // Retire la composante continue
        float mean = 0.0f;
        for (int k = 0; k < available; ++k) mean += scratch[(size_t) k];
        mean /= (float) available;
        for (int k = 0; k < available; ++k) scratch[(size_t) k] -= mean;

        float best = 0.0f;
        for (int lag = first; lag <= last; ++lag)
        {
            const int w = jmin (analysis, available - lag);
            const float* a = scratch.data() + (available - lag - w);
            const float* b = a + lag;
            float c[4] {}, e[4] {};
            int k = 0;
            for (; k + 4 <= w; k += 4)
                for (int j = 0; j < 4; ++j) { c[j] += a[k + j] * b[k + j]; e[j] += a[k + j] * a[k + j] + b[k + j] * b[k + j]; }
            const float energy = e[0] + e[1] + e[2] + e[3];
            score[(size_t) lag] = energy > 1.0e-9f ? 2.0f * (c[0] + c[1] + c[2] + c[3]) / energy : 0.0f;
        }
        for (int lag = first + 1; lag < last; ++lag)
            if (isPeak (lag)) best = jmax (best, peakHeight (lag));
        if (best < 0.86f) return -1.0f;

        for (int lag = first + 1; lag < last; ++lag)
            if (isPeak (lag) && peakHeight (lag) >= 0.87f * best)
            {
                const float y0 = score[(size_t) lag - 1], y1 = score[(size_t) lag], y2 = score[(size_t) lag + 1];
                const float curve = y0 - 2.0f * y1 + y2;
                const float period = (float) lag + (curve < -1.0e-9f ? 0.5f * (y0 - y2) / curve : 0.0f);
                return 69.0f + 12.0f * std::log2 ((float) lowRate / period / 440.0f);
            }
        return -1.0f;
    }

    /** Hauteur du sommet entre les points (parabole) : les notes aiguës tombent rarement juste sur un échantillon. */
    float peakHeight (int lag) const noexcept
    {
        const float y0 = score[(size_t) lag - 1], y1 = score[(size_t) lag], y2 = score[(size_t) lag + 1];
        const float curve = y0 - 2.0f * y1 + y2;
        return curve < -1.0e-9f ? y1 - 0.125f * (y0 - y2) * (y0 - y2) / curve : y1;
    }

    bool isPeak (int lag) const noexcept
    {
        const float y = score[(size_t) lag];
        return y > 0.5f && y >= score[(size_t) lag - 1] && y > score[(size_t) lag + 1];
    }

    //--- Séquence --------------------------------------------------------------
    void begin (bool fromPick) noexcept
    {
        if (data == nullptr) return;
        step = 0;
        finished = false;
        playing = true;
        if (data->get (note % 12, SlotData::fOn) == 0)       // note sans arpège : la guitare passe telle quelle
        {
            release();
            finished = true;
            passThrough (0.004);
            shown.store (note % 12 * 32 + 31, std::memory_order_relaxed);
            return;
        }
        clock = fromPick ? (double) jmin (sincePick, (int) (fs * 0.080)) : 0.0;   // le rythme part de l'attaque
        trigger();
    }

    void trigger() noexcept
    {
        const int pitchClass = note % 12;
        shown.store (pitchClass * 32 + step, std::memory_order_relaxed);
        const int semitones = data->get (pitchClass, SlotData::fSteps + step);
        const float level = (float) data->get (pitchClass, SlotData::fLevels + step) * 0.01f;
        release();
        if (semitones == SlotData::rest || level <= 0.0f) return;

        const int own = data->get (pitchClass, SlotData::fSound);
        const int sound = own < 0 ? globalSound : own;
        if (sound == guitar)
        {
            startVoice (semitones, (int) (fs * 0.003));
            voices[(size_t) current].level = level;
        }
        else startTone (sound, note + semitones, level * 0.55f * std::pow (jlimit (0.02f, 1.0f, peak) * 2.0f, 0.7f));
        gateOpen = true;
    }

    void release() noexcept
    {
        const float slope = 1.0f / (float) (fs * 0.004);
        for (auto& v : voices) if (v.active) { v.gainTarget = 0.0f; v.gainStep = jmax (slope * v.gain, 1.0e-5f); }
        for (auto& t : tones)  t.held = false;
        gateOpen = false;
    }

    void stop() noexcept
    {
        release();
        playing = false;
        note = -1;
        shown.store (-1, std::memory_order_relaxed);
    }

    void passThrough (double fadeSeconds) noexcept
    {
        startVoice (0, (int) (fs * fadeSeconds));
        voices[(size_t) current].age = -1.0f;
    }

    //--- Instruments -----------------------------------------------------------
    struct Partial { float s = 0.0f, c = 1.0f, ds = 0.0f, dc = 1.0f, amp = 0.0f, decay = 1.0f; };
    struct Tone
    {
        bool  active = false, held = false;
        int   sound = harp, count = 0;
        float env = 0.0f, attack = 0.01f, release = 0.999f, gain = 1.0f, level = 0.0f;
        std::array<Partial, 7> partials;
        double phase[2] { 0.0, 0.0 }, increment[2] { 0.0, 0.0 };       // synthé : deux dents de scie
        float cutoff = 0.0f, cutoffFloor = 0.0f, cutoffDecay = 1.0f, low = 0.0f, band = 0.0f;
    };

    float decayFor (double seconds) const noexcept   { return std::exp (-1.0f / (float) (fs * seconds)); }

    void startTone (int sound, int midi, float level) noexcept
    {
        Tone* t = &tones[0];
        for (auto& x : tones)
        {
            if (! x.active) { t = &x; break; }
            if (x.level * x.env * x.gain < t->level * t->env * t->gain) t = &x;
        }

        const double hz = 440.0 * std::pow (2.0, (midi - 69) / 12.0);
        *t = {};
        t->active = t->held = true;
        t->sound = sound;
        t->level = level;

        const auto add = [&] (double ratio, float amp, float decay)
        {
            const double f = hz * ratio;
            if (f > fs * 0.42 || f > 16000.0) return;
            auto& p = t->partials[(size_t) t->count++];
            p.ds = (float) std::sin (twoPi * f / fs);
            p.dc = (float) std::cos (twoPi * f / fs);
            p.amp = amp;
            p.decay = decay;
        };

        switch (sound)
        {
            case bell:
            {
                static constexpr double ratio[] = { 1.0, 2.0, 2.76, 4.07, 5.40, 6.80 };
                static constexpr float  amp[]   = { 0.40f, 0.20f, 0.16f, 0.10f, 0.08f, 0.05f };
                static constexpr double time[]  = { 1.10, 0.75, 0.50, 0.30, 0.20, 0.12 };
                for (int k = 0; k < 6; ++k) add (ratio[k], amp[k], decayFor (time[k]));
                t->attack = timeCoef (fs, 0.0008);
                t->release = decayFor (0.25);
                break;
            }
            case synth:
                t->increment[0] = hz / fs;
                t->increment[1] = hz * 1.006 / fs;
                t->phase[1] = 0.37;
                t->cutoffFloor = (float) jmin (hz * 2.0, 6000.0);
                t->cutoff = (float) jmin (hz * 12.0, 9000.0);
                t->cutoffDecay = decayFor (0.090);
                t->attack = timeCoef (fs, 0.0015);
                t->release = decayFor (0.030);
                break;
            case organ:
            {
                static constexpr double ratio[] = { 0.5, 1.0, 1.5, 2.0, 3.0, 4.0, 8.0 };
                static constexpr float  amp[]   = { 0.22f, 0.34f, 0.12f, 0.22f, 0.12f, 0.10f, 0.05f };
                for (int k = 0; k < 7; ++k) add (ratio[k], amp[k], 1.0f);
                t->attack = timeCoef (fs, 0.003);
                t->release = decayFor (0.012);
                break;
            }
            case harp:
            default:
                for (int k = 1; k <= 7; ++k)      // corde pincée au tiers : le 3e et le 6e harmonique s'effacent
                    add (k, (float) (0.58 * std::abs (std::sin (k * 3.14159265 * 0.31)) / std::pow (k, 1.25)),
                         decayFor (0.90 / (1.0 + 0.55 * (k - 1)) * jlimit (0.35, 1.6, std::sqrt (220.0 / hz))));
                t->attack = timeCoef (fs, 0.0006);
                t->release = decayFor (0.16);
                break;
        }
    }

    float renderTone (Tone& t) noexcept
    {
        t.env += (1.0f - t.env) * t.attack;
        if (! t.held) t.gain *= t.release;

        float x = 0.0f, alive = 1.0f;
        if (t.sound == synth)
        {
            for (int k = 0; k < 2; ++k)
            {
                const double p = t.phase[k], d = t.increment[k];
                float y = (float) (2.0 * p - 1.0);
                if (p < d)            { const float q = (float) (p / d);               y -= q + q - q * q - 1.0f; }        // polyBLEP
                else if (p > 1.0 - d) { const float q = (float) ((p - 1.0) / d);       y -= q * q + q + q + 1.0f; }
                x += y * 0.50f;
                t.phase[k] = p + d >= 1.0 ? p + d - 1.0 : p + d;
            }
            t.cutoff = t.cutoffFloor + (t.cutoff - t.cutoffFloor) * t.cutoffDecay;
            const float f = jmin (0.95f, 2.0f * (float) std::sin (3.14159265 * jmin (0.16, (double) t.cutoff / fs)));
            t.low += f * t.band;
            t.band += f * (x - t.low - 0.75f * t.band);
            x = t.low;
        }
        else
        {
            alive = 0.0f;
            for (int k = 0; k < t.count; ++k)
            {
                auto& p = t.partials[(size_t) k];
                const float s = p.s * p.dc + p.c * p.ds;
                p.c = p.c * p.dc - p.s * p.ds;
                p.s = s;
                p.amp *= p.decay;
                x += s * p.amp;
                alive += p.amp;
            }
        }
        if (t.gain * alive < 1.0e-4f) t.active = false;
        return x * t.env * t.gain * t.level;
    }

    const SlotData* data = nullptr;
    std::vector<float> scratch, score;
    double lowRate = 12000.0;
    int maxLag = 1, globalSound = 0, hop = 0, note = -1, candidate = -1, agree = 0;
    bool playing = false, searching = false, gateOpen = false, finished = false;
    float peak = 0.0f, levelGain = -1.0f;
    std::array<Tone, 10> tones;
    std::atomic<int> shown { -1 };             // note * 32 + pas, pour l'interface ; -1 : rien
};

//==============================================================================
/** Wah automatique : la force du jeu ouvre et ferme le filtre, comme un pied sur la pédale.
    « Intelligente » : elle apprend le niveau habituel du guitariste (micro faible, jeu doux ou
    appuyé) pour que toute la course serve, et ignore le souffle. Le 4e potard est le verrou. */
class AutoWahPedal final : public Pedal
{
public:
    void setData (const SlotData& d) noexcept override { settings = &d.wah; }
    int  activity() const noexcept override            { return shown.load (std::memory_order_relaxed); }

    void prepare (double sampleRate, int) override
    {
        fs = sampleRate;
        peakRelease = std::exp (-1.0f / (float) (fs * 0.030));
        reset();
    }

    void reset() override
    {
        for (auto& channel : filters) for (auto& f : channel) f = {};
        env = 0.0f;
        reference = startReference;
        position = -1.0f;
        mix = -1.0f;
        tick = 0;
        shown.store (-1, std::memory_order_relaxed);
    }

    void process (float* left, float* right, int n, const float* knobs) noexcept override
    {
        static constexpr WahSettings defaults;
        const WahSettings& s = settings != nullptr ? *settings : defaults;

        const bool  locked = knobs[3] > 0.5f;
        const float chosen = jlimit (0.0f, 1.0f, knobs[1] * 0.1f);
        const float shift  = (knobs[0] - 5.0f) * 0.11f;
        const float curve  = std::pow (2.0f, (50.0f - (float) s.curve) / 25.0f);
        const float attack = timeCoef (fs, locked ? 0.020 : s.attackMs * 0.001);
        const float back   = timeCoef (fs, locked ? 0.020 : s.releaseMs * 0.001);
        const float learnUp = timeCoef (fs, 0.025), forget = (float) (1.2 / fs);      // 1,2 dB par seconde de jeu
        const float mixTarget = jlimit (0.0f, 1.0f, knobs[2] * 0.1f), mixCoef = timeCoef (fs, 0.010);
        const float volumeTarget = dbToGain ((float) s.volumeDb), lowsTarget = (float) s.lows * 0.01f;
        if (mix < 0.0f) { mix = mixTarget; volume = volumeTarget; lows = lowsTarget; }
        if (position < 0.0f) position = locked ? chosen : (s.reverse ? 1.0f : 0.0f);

        for (int i = 0; i < n; ++i)
        {
            const float inL = left[i], inR = right[i];

            // Niveau du jeu, en dB
            const float a = jmax (std::abs (inL), std::abs (inR));
            env = a > env ? env + (a - env) * 0.25f : env * peakRelease;

            if (tick == 0)      // toutes les 8 valeurs : le mouvement est bien plus lent
            {
                level = 20.0f * std::log10 (env + 1.0e-7f);
                const bool heard = level > (float) s.thresholdDb;
                if (s.adapt && heard)
                {
                    if (level > reference) reference += (level - reference) * jmin (1.0f, learnUp * 8.0f);
                    else                   reference -= forget * 8.0f;
                    reference = jlimit (-42.0f, 0.0f, reference);
                }
                const float top = s.adapt ? reference : startReference;

                float open = heard ? jlimit (0.0f, 1.0f, 1.0f + (level - top) / span + shift) : 0.0f;
                open = std::pow (open, curve);
                target = locked ? chosen : (s.reverse ? 1.0f - open : open);
            }

            const bool opening = s.reverse && ! locked ? target < position : target > position;
            position += (target - position) * (opening ? attack : back);

            if (tick == 0) updateFilters (s);
            if (++tick == 8) tick = 0;

            mix += (mixTarget - mix) * mixCoef;
            volume += (volumeTarget - volume) * mixCoef;
            lows += (lowsTarget - lows) * mixCoef;

            left[i]  = inL + (filter (filters[0], inL) * volume - inL) * mix;
            right[i] = inR + (filter (filters[1], inR) * volume - inR) * mix;
        }
        shown.store ((int) std::lround (jlimit (0.0f, 1.0f, position) * 1000.0f), std::memory_order_relaxed);
    }

private:
    static constexpr float span = 22.0f;               // dB entre pédale fermée et ouverte
    static constexpr float startReference = -14.0f;    // niveau d'une note appuyée, avant d'avoir appris

    struct State  { float a = 0.0f, b = 0.0f; };
    struct Coef   { float g = 0.1f, k = 1.0f, d = 1.0f; };

    void set (Coef& c, double hz, double q) const noexcept
    {
        c.g = (float) std::tan (3.14159265358979 * jlimit (20.0, fs * 0.45, hz) / fs);
        c.k = (float) (1.0 / q);
        c.d = 1.0f / (1.0f + c.g * (c.g + c.k));
    }

    void updateFilters (const WahSettings& s) noexcept
    {
        const double p = jlimit (0.0, 1.0, (double) position), q = s.resonance * 0.1;
        const double hz = s.lowHz * std::pow ((double) s.highHz / s.lowHz, p);
        character = s.character;

        if (character == 1)     // vocale : « ou » -> « a » -> « è », deux formants
        {
            static constexpr double f1[] = { 310.0, 720.0, 520.0 }, f2[] = { 780.0, 1180.0, 2050.0 };
            const int i = p < 0.5 ? 0 : 1;
            const double t = p * 2.0 - i, scale = (s.lowHz / 350.0) * (1.0 - p) + (s.highHz / 2200.0) * p;
            set (first,  scale * f1[i] * std::pow (f1[i + 1] / f1[i], t), q * 1.3);
            set (second, scale * f2[i] * std::pow (f2[i + 1] / f2[i], t), q * 1.6);
        }
        else set (first, hz, q);
        set (bass, 180.0, 0.6);
    }

    /** Filtre à variables d'état (forme de Zavalishin) : stable même quand la fréquence bouge vite. */
    static void run (State& s, const Coef& c, float x, float& low, float& band) noexcept
    {
        band = (s.a + c.g * (x - s.b)) * c.d;
        low = s.b + c.g * band;
        s.a = undenormalise (2.0f * band - s.a);
        s.b = undenormalise (2.0f * low - s.b);
    }

    float filter (std::array<State, 3>& state, float x) noexcept
    {
        float low, band, y;
        run (state[0], first, x, low, band);
        switch (character)
        {
            case 1:                                                   // vocale
            {
                float low2, band2;
                run (state[1], second, x, low2, band2);
                y = 2.9f * first.k * band + 2.6f * second.k * band2;
                break;
            }
            case 2:  y = 4.2f * first.k * band; break;                // funk : bande étroite, rien autour
            case 3:  y = low * (0.55f + 0.45f * first.k); break;      // synthé : passe-bas résonant
            default: y = 3.4f * first.k * band + 0.16f * low; break;  // classique : bosse et un peu de grave
        }
        float lowBass, unused;
        run (state[2], bass, x, lowBass, unused);
        return y + lowBass * lows;
    }

    const WahSettings* settings = nullptr;
    double fs = 48000.0;
    std::array<std::array<State, 3>, 2> filters;
    Coef first, second, bass;
    int character = 0, tick = 0;
    float env = 0.0f, peakRelease = 0.999f, level = -120.0f, reference = startReference, target = 0.0f, position = -1.0f;
    float mix = -1.0f, volume = 1.0f, lows = 0.0f;
    std::atomic<int> shown { -1 };             // position 0..1000, pour l'interface
};

//==============================================================================
/** Distorsion KARAMEL. Ce qui la rend différente :
    - la saturation « éclôt » : pendant que la note tient, l'onde se replie peu à peu sur elle-même
      et de nouveaux harmoniques apparaissent, au lieu de seulement s'éteindre ;
    - le grave ne passe pas par la saturation principale : il reste serré, à part ;
    - le toucher commande la saturation : doux, elle s'éclaircit.
    Quatre voix, égaliseur 5 bandes (avant ou après), noise gate, boost (4e potard). */
class KaramelPedal final : public Pedal
{
public:
    void setData (const SlotData& d) noexcept override { settings = &d.dist; }
    int  activity() const noexcept override            { return shown.load (std::memory_order_relaxed); }

    void prepare (double sampleRate, int maxBlockSize) override
    {
        fs = sampleRate;
        osRate = fs * 4.0;
        oversampler.prepare (maxBlockSize);
        mono.assign ((size_t) maxBlockSize, 0.0f);
        lowBand.assign ((size_t) maxBlockSize, 0.0f);
        gainRamp.assign ((size_t) maxBlockSize, 0.0f);
        bendRamp.assign ((size_t) maxBlockSize, 0.0f);
        blockAir.setHighPass (osRate, 25.0, 0.7071);
        crossLow.setLowPass (fs, 160.0, 0.7071);
        reset();
    }

    void reset() override
    {
        oversampler.reset();
        for (auto* f : { &tight, &blockAir, &tone, &crossLow, &middle }) f->reset();
        for (auto& b : bands) b.reset();
        last = {};
        lastTone = -1.0f;
        started = false;
        env = held = lastGain = 0.0f; gate = 1.0f; open = true;
        octaveMean = 0.0;
        shown.store (-1, std::memory_order_relaxed);
    }

    void process (float* left, float* right, int n, const float* knobs) noexcept override
    {
        static constexpr DistortionSettings defaults;
        const DistortionSettings& s = settings != nullptr ? *settings : defaults;
        updateFilters (s, knobs[1]);

        const bool  boosted = knobs[3] > 0.5f;
        const float boostGain = s.boostMode != 0 ? (float) s.boostDb : 0.0f, boostVolume = s.boostMode != 1 ? (float) s.boostDb : 0.0f;
        static constexpr float lowestDb[]  = { 8.0f, 2.0f, 14.0f, 22.0f }, highestDb[] = { 48.0f, 38.0f, 54.0f, 58.0f };
        const int   voice = s.character;
        const float driveTarget = dbToGain (lowestDb[voice] + (highestDb[voice] - lowestDb[voice]) * jlimit (0.0f, 1.0f, knobs[0] * 0.1f)
                                            + (boosted ? boostGain : 0.0f));
        const float levelTarget = dbToGain ((knobs[2] - 5.0f) * 2.4f + (boosted ? boostVolume : 0.0f));
        const float midTarget = boosted ? 1.0f : 0.0f, wetTarget = (float) s.mix * 0.01f, lowTarget = (float) s.lows * 0.01f;
        if (! started) { drive = driveTarget; level = levelTarget; mid = midTarget; wet = wetTarget; lows = lowTarget; started = true; }

        const float smooth = timeCoef (fs, 0.008);
        const float fall = std::exp (-1.0f / (float) (fs * 0.045)), forget = std::exp (-1.0f / (float) (fs * 1.8));
        const float touch = (float) s.touch * 0.01f, bloom = (float) s.bloom * 0.01f, grain = (float) s.grain * 0.01f;
        const bool  gated = s.gateDb > -80;
        const float gateOpen = dbToGain ((float) s.gateDb), gateFast = timeCoef (fs, 0.0015), gateSlow = timeCoef (fs, 0.060);
        const bool  eqBefore = s.eqOn && s.eqPlace == 1, eqAfter = s.eqOn && s.eqPlace == 0;

        for (int i = 0; i < n; ++i)
        {
            double x = 0.5 * ((double) left[i] + (double) right[i]);

            // Niveau du jeu et tenue de la note
            const float a = (float) std::abs (x);
            env = a > env ? env + (a - env) * 0.3f : env * fall;
            held = jmax (env, held * forget);
            const float sustain = held > 1.0e-4f ? jlimit (0.0f, 1.0f, (1.0f - env / held) * 1.35f) : 0.0f;

            if (gated)
            {
                if (env > gateOpen) open = true; else if (env < gateOpen * 0.5f) open = false;
                gate += ((open ? 1.0f : 0.0f) - gate) * (open ? gateFast : gateSlow);
            }
            else gate = 1.0f;

            drive += (driveTarget - drive) * smooth;
            mid += (midTarget - mid) * smooth;

            if (eqBefore) for (auto& b : bands) x = b.process (x);
            x += middle.process (x) * mid;          // bosse de médiums du boost

            const double low = crossLow.process (x);
            lowBand[(size_t) i] = (float) low;
            mono[(size_t) i] = (float) x;
            const float feel = 1.0f - touch * (1.0f - jlimit (0.06f, 1.0f, env * 5.0f));
            gainRamp[(size_t) i] = drive * feel * gate;
            bendRamp[(size_t) i] = jlimit (0.0f, 1.0f, grain * (1.0f - bloom) + (grain * 0.35f + 0.65f) * bloom * sustain);
        }
        shown.store ((int) std::lround (jlimit (0.0f, 1.0f, env * 2.0f) * 1000.0f), std::memory_order_relaxed);

        saturate (n, s, voice);

        for (int i = 0; i < n; ++i)
        {
            level += (levelTarget - level) * smooth;
            wet += (wetTarget - wet) * smooth;
            lows += (lowTarget - lows) * smooth;

            // Grave à part : saturé à peine, pour rester ferme
            const float bass = std::tanh (lowBand[(size_t) i] * 5.0f) * 0.42f * gate * lows;
            double y = (double) mono[(size_t) i] * makeup[(size_t) voice] + bass;
            if (eqAfter) for (auto& b : bands) y = b.process (y);

            const float out = (float) y * level;
            left[i]  += (out - left[i]) * wet;
            right[i] += (out - right[i]) * wet;
        }
    }

private:
    static constexpr std::array<double, 4> makeup { 0.30, 0.36, 0.27, 0.44 };

    void saturate (int n, const DistortionSettings& s, int voice) noexcept
    {
        const double bias = (double) s.asym * 0.009, octave = (double) s.octave * 0.01;
        const double centre = std::tanh (bias), meanCoef = (double) timeCoef (osRate, 0.012);
        float* u = oversampler.up (mono.data(), n);

        for (int i = 0; i < n; ++i)
        {
            const double g0 = i > 0 ? (double) gainRamp[(size_t) i - 1] : (double) lastGain, g1 = (double) gainRamp[(size_t) i];
            const double bend = (double) bendRamp[(size_t) i];
            for (int j = 0; j < 4; ++j)
            {
                float& sample = u[i * 4 + j];
                const double x = tight.process ((double) sample) * (g0 + (g1 - g0) * 0.25 * (j + 1));
                double y;

                switch (voice)
                {
                    case 1:                                             // velours : lampe douce
                    {
                        const double z = x + bias;
                        y = z / std::sqrt (1.0 + z * z) - bias / std::sqrt (1.0 + bias * bias);
                        y += 0.25 * bend * std::sin (3.14159265 * y);
                        break;
                    }
                    case 2:                                             // acier : écrêtage franc
                    {
                        const double z = x + bias * std::abs (x) / (1.0 + std::abs (x)), z2 = z * z, z4 = z2 * z2;
                        y = z / std::sqrt (std::sqrt (1.0 + z4));
                        y = fold (y, bend * 0.6);
                        break;
                    }
                    case 3:                                             // cosmos : fuzz qui se replie deux fois
                    {
                        const double z = std::tanh (x * 0.8 + bias) - centre;
                        y = fold (fold (z, 0.35 + 0.65 * bend), 0.5 * bend);
                        break;
                    }
                    default:                                            // karamel : lampe asymétrique puis repli
                        y = fold (std::tanh (x + bias) - centre, bend);
                        break;
                }

                if (octave > 0.0)                                       // octave du dessus : l'onde redressée
                {
                    const double r = std::abs (y);
                    octaveMean += (r - octaveMean) * meanCoef;
                    y = y * (1.0 - 0.45 * octave) + (r - octaveMean) * 1.5 * octave;
                }

                sample = (float) tone.process (blockAir.process (y));
            }
        }
        lastGain = gainRamp[(size_t) n - 1];
        oversampler.down (mono.data(), n);
    }

    /** Repli : au-dessus d'un seuil, l'onde revient sur elle-même. a = 0 : inchangée. */
    static double fold (double y, double a) noexcept
    {
        return y * (1.0 - a) + a * std::sin (y * (1.5707963 + 2.6 * a));
    }

    void updateFilters (const DistortionSettings& s, float toneKnob) noexcept
    {
        if (toneKnob != lastTone) { lastTone = toneKnob; tone.setLowPass (osRate, 1300.0 * std::pow (8.5, (double) jlimit (0.0f, 10.0f, toneKnob) * 0.1), 0.62); }
        if (s.tightHz != last.tightHz) tight.setHighPass (osRate, s.tightHz, 0.7071);
        if (s.boostMid != last.boostMid)
        {
            middle.setBandPass (fs, 850.0, 0.7);
            const double k = std::pow (10.0, s.boostMid / 20.0) - 1.0;
            middle.b0 *= k; middle.b2 *= k;
        }
        if (s.eqHz != last.eqHz || s.eqDb != last.eqDb || s.eqWidth != last.eqWidth)
        {
            const double q = s.eqWidth * 0.1;
            bands[0].setLowShelf (fs, s.eqHz[0], s.eqDb[0]);
            for (int b = 1; b < 4; ++b) bands[(size_t) b].setPeak (fs, s.eqHz[(size_t) b], q, s.eqDb[(size_t) b]);
            bands[4].setHighShelf (fs, s.eqHz[4], s.eqDb[4]);
        }
        last = { s.tightHz, s.boostMid, s.eqWidth, s.eqHz, s.eqDb };
    }

    struct Last { int tightHz = -1, boostMid = -1, eqWidth = -1; std::array<int, 5> eqHz {}, eqDb {}; } last;

    const DistortionSettings* settings = nullptr;
    double fs = 48000.0, osRate = 192000.0, octaveMean = 0.0;
    Oversampler4 oversampler;
    std::vector<float> mono, lowBand, gainRamp, bendRamp;
    Biquad tight, blockAir, tone, crossLow, middle;
    std::array<Biquad, 5> bands;
    float lastTone = -1.0f, drive = 1.0f, level = 1.0f, mid = 0.0f, wet = 1.0f, lows = 0.3f;
    float env = 0.0f, held = 0.0f, gate = 1.0f, lastGain = 0.0f;
    bool open = true, started = false;
    std::atomic<int> shown { -1 };             // force du jeu 0..1000, pour l'interface
};

//==============================================================================
/** ORBITE, la pédale du futur. Elle enregistre la guitare en permanence et la reconstruit avec des
    dizaines de petits fragments (« grains »). Un point se déplace entre quatre mondes :
        Nuage (haut gauche)   nappes            Cristal (haut droite)   éclats à l'octave
        Abysse (bas gauche)   profondeurs       Machine (bas droite)    fragments en rythme
    Chaque grain tire son monde au sort selon la place du point : on passe de l'un à l'autre sans coupure.
    Elle écoute le jeu : elle s'efface quand on joue, et prolonge la note quand on s'arrête.
    Le 4e potard est GEL : l'instant est figé, sans fin, et on joue par-dessus. */
class OrbitPedal final : public Pedal
{
public:
    void setData (const SlotData& d) noexcept override { settings = &d.orbit; }
    void setHostTempo (double bpm) noexcept override   { hostTempo = bpm; }
    int  activity() const noexcept override            { return shown.load (std::memory_order_relaxed); }

    void prepare (double sampleRate, int) override
    {
        fs = sampleRate;
        const int size = nextPowerOfTwo ((int) (fs * 4.5));
        for (auto& r : ring) r.assign ((size_t) size, 0.0f);
        mask = size - 1;
        reverb.setSampleRate (fs);
        reset();
    }

    void reset() override
    {
        for (auto& r : ring) std::fill (r.begin(), r.end(), 0.0f);
        reverb.reset();
        for (auto& g : grains) g = {};
        head = 0; strong = 0; seam = 0;
        env = held = 0.0f; holdGain = 1.0f; writing = true; sustained = false;
        cloudIn = stepIn = 0.0; tick = 0; phase = 0.0;
        wander = { 0.0, 0.0 }; wanderTo = { 0.0, 0.0 };
        mix = -1.0f; duckGain = 1.0f;
        toneState = {}; echo = {}; lastWritten = {};
        slice = 0; repeats = 0;
        random = 0x2084u;
        shown.store (-1, std::memory_order_relaxed);
    }

    void process (float* left, float* right, int n, const float* knobs) noexcept override
    {
        static constexpr OrbitSettings defaults;
        const OrbitSettings& s = settings != nullptr ? *settings : defaults;

        const bool  frozen = knobs[3] > 0.5f;
        const float mixTarget = jlimit (0.0f, 1.0f, knobs[2] * 0.1f);
        if (mix < 0.0f) { mix = mixTarget; x = knobs[0] * 0.1; y = knobs[1] * 0.1; }

        Reverb::Parameters room;
        room.roomSize = 0.35f + 0.63f * (float) s.length * 0.01f;
        room.damping = 0.35f;
        room.wetLevel = (float) s.space * 0.01f * 0.40f;
        room.dryLevel = 0.5f * (1.0f - 0.55f * (float) s.space * 0.01f);
        room.width = 0.3f + 0.7f * (float) s.spread * 0.01f;
        reverb.setParameters (room);

        const float smooth = timeCoef (fs, 0.012), fall = std::exp (-1.0f / (float) (fs * 0.060)), forget = std::exp (-1.0f / (float) (fs * 5.0));
        const float toneCoef = 1.0f - std::exp ((float) (-twoPi * jmin ((double) s.toneHz, fs * 0.45) / fs));
        const float memory = (float) s.memory * 0.0092f;
        const float volume = dbToGain ((float) s.volumeDb);
        const float holdFall = std::exp (-1.0f / (float) (fs * (0.25 + 0.12 * s.hold)));

        for (int i = 0; i < n; ++i)
        {
            const float inL = left[i], inR = right[i];

            //--- Écouter le jeu
            const float a = jmax (std::abs (inL), std::abs (inR));
            env = a > env ? env + (a - env) * 0.2f : env * fall;
            held = jmax (env, held * forget);
            const bool playing = env > 0.0025f && env > held * (sustained ? 0.22f : 0.12f);
            if (env > 0.003f && env > held * 0.35f) strong = head;
            if (s.hold > 0) sustained = ! playing && strong > 0; else sustained = false;
            holdGain = sustained && ! frozen ? holdGain * holdFall : holdGain + (1.0f - holdGain) * smooth;

            //--- Enregistrer (arrêté pendant le gel et pendant qu'une note est prolongée)
            const bool write = ! frozen && ! sustained;
            if (write)
            {
                if (! writing) { seam = 128; if (strong > 0) head = strong + 1; }        // reprendre juste après la matière gardée
                float join = 0.0f;
                if (seam > 0) join = (float) seam-- / 128.0f;
                const size_t w = (size_t) (++head & mask);
                for (size_t c = 0; c < 2; ++c)
                {
                    const float fresh = (c == 0 ? inL : inR) + std::tanh (echo[c] * memory);
                    ring[c][w] = lastWritten[c] = undenormalise (fresh * (1.0f - join) + lastWritten[c] * join);
                }
            }
            writing = write;

            if (tick == 0) move (s, knobs);
            if (++tick == 32) tick = 0;

            //--- Lancer des grains
            if (--cloudIn <= 0.0) launchCloud (s, frozen);
            if (--stepIn <= 0.0)  launchStep (s, frozen);

            std::array<float, 2> wet { 0.0f, 0.0f };
            for (auto& g : grains) if (g.left > 0) render (g, wet);

            for (size_t c = 0; c < 2; ++c)
            {
                toneState[c] = undenormalise (toneState[c] + (wet[c] - toneState[c]) * toneCoef);
                echo[c] = toneState[c];
            }

            float outL = toneState[0] * holdGain, outR = toneState[1] * holdGain;
            reverb.processStereo (&outL, &outR, 1);

            // S'effacer pendant qu'on joue (peu quand c'est figé : la nappe doit rester sous le solo)
            const float loud = held > 0.003f ? jlimit (0.0f, 1.0f, env / held * 1.2f) : 0.0f;
            const float duck = 1.0f - (float) s.duck * (frozen ? 0.003f : 0.0092f) * loud;
            duckGain += (duck - duckGain) * (duck < duckGain ? smooth : smooth * 0.05f);

            mix += (mixTarget - mix) * smooth;
            const float dry = jmin (1.0f, 2.0f - 2.0f * mix), amount = jmin (1.0f, 2.0f * mix) * duckGain * volume;
            left[i]  = inL * dry + outL * amount;
            right[i] = inR * dry + outR * amount;
        }

        shown.store ((int) std::lround (x * 1000.0) * 1001 + (int) std::lround (y * 1000.0), std::memory_order_relaxed);
    }

private:
    struct Grain
    {
        double pos = 0.0, rate = 1.0;
        int    left = 0, length = 1, edge = 1;
        float  gainL = 0.0f, gainR = 0.0f, coef = 1.0f, thin = 0.0f;       // passe-bas ; thin : grave retiré
        std::array<float, 2> low {}, bass {};
    };

    float dice() noexcept   // 0..1
    {
        random ^= random << 13; random ^= random >> 17; random ^= random << 5;
        return (float) (random & 0xffffffu) / 16777216.0f;
    }

    /** Déplace le point autour de la position choisie, puis calcule la part de chaque monde. */
    void move (const OrbitSettings& s, const float* knobs) noexcept
    {
        const double dt = 32.0 / fs, radius = s.amplitude * 0.005;
        phase += dt * s.speed * 0.01;
        double dx = 0.0, dy = 0.0;
        switch (s.path)
        {
            case 1: dx = std::cos (twoPi * phase); dy = std::sin (twoPi * phase); break;            // cercle
            case 2: dx = std::sin (twoPi * phase); dy = std::sin (2.0 * twoPi * phase) * 0.7; break; // huit
            case 3:                                                                                  // errance
                if (phase >= 0.25) { phase = 0.0; wanderTo = { dice() * 2.0 - 1.0, dice() * 2.0 - 1.0 }; }
                for (size_t k = 0; k < 2; ++k) wander[k] += (wanderTo[k] - wander[k]) * jmin (1.0, dt * s.speed * 0.05);
                dx = wander[0]; dy = wander[1];
                break;
            case 4:                                                                                  // mon jeu : fort = vers le haut et la droite
            {
                const double force = held > 0.003f ? jlimit (0.0, 1.0, (double) (env / held)) : 0.0;
                dx = force * 1.6 - 0.6; dy = force * 1.6 - 0.6;
                break;
            }
            default: break;
        }
        if (phase >= 1.0 && s.path != 3) phase -= 1.0;

        const double follow = jmin (1.0, dt / 0.045);
        x += (jlimit (0.0, 1.0, knobs[0] * 0.1 + dx * radius) - x) * follow;
        y += (jlimit (0.0, 1.0, knobs[1] * 0.1 + dy * radius) - y) * follow;
        share = { (1.0 - x) * y, x * y, (1.0 - x) * (1.0 - y), x * (1.0 - y) };        // nuage, cristal, abysse, machine
    }

    /** Nuage, cristal et abysse : des grains qui se chevauchent sans cesse. */
    void launchCloud (const OrbitSettings& s, bool frozen) noexcept
    {
        const double soft = share[0] + share[1] + share[2];
        const double size = 0.35 * std::pow (8.0, s.size * 0.01);                                   // 0,35 à 2,8 fois
        const double overlap = 2.0 + 7.0 * s.density * 0.01;
        if (soft < 0.02) { cloudIn = fs * 0.02; return; }

        const double pick = dice() * soft;
        const int world = pick < share[0] ? 0 : (pick < share[0] + share[1] ? 1 : 2);
        static constexpr double seconds[] = { 0.240, 0.130, 0.380 }, shift[] = { 1.0, 2.0, 0.5 }, reach[] = { 0.45, 0.60, 0.40 };
        static constexpr float  level[]   = { 1.0f, 0.75f, 1.25f }, cut[] = { 6500.0f, 14000.0f, 1500.0f }, thin[] = { 0.0f, 0.85f, 0.0f };

        const int length = (int) jmin (fs * 1.2, fs * seconds[world] * size * (0.75 + 0.5 * dice()));
        double rate = shift[world] * interval (s) * std::pow (2.0, (dice() - 0.5) * 0.010);         // +/- 6 cents
        while (rate > 4.0) rate *= 0.5;
        if (dice() * 100.0f < (float) s.reverse) rate = -rate;

        start (s, frozen, length, length / 2, rate, dice() * reach[world] * (0.5 + size * 0.5), level[world] * (float) (1.25 / std::sqrt (overlap)) * (float) std::sqrt (soft),
               cut[world], thin[world]);
        const double mean = (share[0] * seconds[0] + share[1] * seconds[1] + share[2] * seconds[2]) / soft;
        cloudIn += fs * mean * size / overlap * (0.6 + 0.8 * dice());
        if (cloudIn < 1.0) cloudIn = 1.0;
    }

    /** Machine : des fragments calés sur les doubles croches, répétés, retournés, transposés. */
    void launchStep (const OrbitSettings& s, bool frozen) noexcept
    {
        const double bpm = s.tempo < 40 ? (hostTempo >= 20.0 && hostTempo <= 400.0 ? hostTempo : 120.0) : (double) s.tempo;
        const double step = fs * 60.0 / bpm / 4.0;
        const bool   twice = dice() < 0.22f;
        const double duration = twice ? step * 0.5 : step;
        stepIn += duration;
        if (stepIn < 1.0) stepIn = 1.0;
        if (share[3] < 0.02 || dice() < 0.12f) return;

        if (--repeats <= 0) { repeats = 1 + (int) (dice() * 4.0f); slice = dice() * 0.5; }
        const float r = dice();
        double rate = (r < 0.60f ? 1.0 : r < 0.82f ? 2.0 : 0.5) * interval (s);
        if (dice() * 100.0f < 15.0f + (float) s.reverse * 0.85f) rate = -rate;
        const int length = (int) (duration * (0.35 + 0.6 * s.size * 0.01));
        start (s, frozen, length, jmin (length / 2, (int) (fs * 0.004)), rate, slice, 0.95f * (float) std::sqrt (share[3]), 9000.0f, 0.25f);
    }

    double interval (const OrbitSettings& s) noexcept
    {
        struct Set { int count; int notes[4]; };
        static constexpr Set sets[] = { { 1, { 0 } }, { 2, { 12, -12 } }, { 3, { 7, 12, -5 } }, { 3, { 5, 7, 12 } }, { 3, { 4, 7, 12 } }, { 3, { 3, 7, 12 } } };
        const auto& set = sets[jlimit (0, 5, s.harmony)];
        if (dice() * 100.0f >= (float) s.harmonyAmount) return 1.0;
        return std::pow (2.0, set.notes[jmin (set.count - 1, (int) (dice() * (float) set.count))] / 12.0);
    }

    void start (const OrbitSettings& s, bool frozen, int length, int edge, double rate, double agoSeconds, float gain, float cutHz, float thin) noexcept
    {
        if (length < 32) return;
        Grain* g = nullptr;
        for (auto& c : grains) if (c.left <= 0) { g = &c; break; }
        if (g == nullptr) return;

        // La matière : la fin de ce qui a été enregistré, ou les derniers instants forts quand c'est figé ou prolongé
        const bool   kept = frozen || sustained;
        const double newest = (double) (kept && strong > 0 ? strong : head) - 4.0;
        const double travel = std::abs (rate) * length;
        // Tête en marche : elle avance aussi pendant le grain, un grain à l'endroit ne la rattrape que s'il est plus rapide
        const double ahead = rate > 0.0 ? (kept ? travel : jmax (0.0, travel - length)) : 0.0;
        double from = newest - agoSeconds * fs - ahead;
        const double oldest = (double) head - (double) mask + 4096.0 + (rate < 0.0 ? travel : 0.0) + (kept ? 0.0 : (double) length);
        if (from < oldest) from = oldest;
        if (from < 4.0 + (rate < 0.0 ? travel : 0.0)) return;       // pas encore assez de son enregistré

        *g = {};
        g->pos = from;
        g->rate = rate;
        g->left = g->length = length;
        g->edge = jmax (1, edge);
        const float pan = (dice() * 2.0f - 1.0f) * (float) s.spread * 0.01f;
        g->gainL = gain * std::sqrt (0.5f * (1.0f - pan)) * 1.414f;
        g->gainR = gain * std::sqrt (0.5f * (1.0f + pan)) * 1.414f;
        g->coef = 1.0f - std::exp ((float) (-twoPi * jmin ((double) cutHz, fs * 0.4) / fs));
        g->thin = thin;
    }

    void render (Grain& g, std::array<float, 2>& out) noexcept
    {
        const int done = g.length - g.left, closest = jmin (done, g.left);
        float w = 1.0f;
        if (closest < g.edge) { const float t = (float) closest / (float) g.edge; w = t * t * (3.0f - 2.0f * t); }

        const int64_t whole = (int64_t) g.pos;
        const float f = (float) (g.pos - (double) whole);
        const float bassCoef = (float) (twoPi * 420.0 / fs);
        for (size_t c = 0; c < 2; ++c)
        {
            const auto& r = ring[c];
            const float x0 = r[(size_t) ((whole - 1) & mask)], x1 = r[(size_t) (whole & mask)], x2 = r[(size_t) ((whole + 1) & mask)], x3 = r[(size_t) ((whole + 2) & mask)];
            const float c1 = 0.5f * (x2 - x0), c2 = x0 - 2.5f * x1 + 2.0f * x2 - 0.5f * x3, c3 = 0.5f * (x3 - x0) + 1.5f * (x1 - x2);
            const float v = ((c3 * f + c2) * f + c1) * f + x1;
            g.low[c]  += (v - g.low[c]) * g.coef;
            g.bass[c] += (g.low[c] - g.bass[c]) * bassCoef;
            out[c] += (g.low[c] - g.bass[c] * g.thin) * w * (c == 0 ? g.gainL : g.gainR);
        }
        g.pos += g.rate;
        --g.left;
    }

    const OrbitSettings* settings = nullptr;
    double fs = 48000.0, hostTempo = 0.0, x = 0.5, y = 0.5, phase = 0.0, cloudIn = 0.0, stepIn = 0.0, slice = 0.0;
    std::array<double, 4> share { 0.25, 0.25, 0.25, 0.25 };
    std::array<double, 2> wander {}, wanderTo {};
    std::array<std::vector<float>, 2> ring;
    std::array<Grain, 40> grains;
    std::array<float, 2> toneState {}, echo {}, lastWritten {};
    Reverb reverb;
    int64_t head = 0, strong = 0;
    int mask = 0, seam = 0, tick = 0, repeats = 0;
    float env = 0.0f, held = 0.0f, holdGain = 1.0f, mix = -1.0f, duckGain = 1.0f;
    bool writing = true, sustained = false;
    uint32_t random = 0x2084u;
    std::atomic<int> shown { -1 };             // position du point : x * 1001 + y (0..1000), pour l'interface
};

//==============================================================================
/** Octaves polyphoniques : le son est découpé en 80 bandes étroites (filtres complexes). Dans chaque
    bande il ne reste presque qu'une sinusoïde : doubler sa phase donne l'octave du dessus, la diviser
    par deux celle du dessous, et la multiplier par 3/2 la quinte. Les accords restent des accords. */
class PolyOctaver
{
public:
    enum Voice { down2, down1, fifth, up1, up2, numVoices };
    using Frame = std::array<std::array<float, 2>, numVoices>;      // [voix][gauche, droite]

    void prepare (double sampleRate)
    {
        rate = sampleRate;
        double hz = 58.0;
        settle = (float) (1.0 - std::exp (-1.0 / (rate * 0.030)));
        for (int b = 0; b < numBands; ++b)
        {
            const double width = 24.0 + 0.03 * hz;
            const double radius = std::exp (-twoPi * width / rate);
            poleRe[b] = (float) (radius * std::cos (twoPi * hz / rate));
            poleIm[b] = (float) (radius * std::sin (twoPi * hz / rate));
            gain[b] = (float) (1.0 - radius);
            centre[b] = (float) hz;
            const float pan = (float) std::sin (std::log2 (hz / 58.0) * 5.2);      // bandes voisines : même côté
            side[b] = pan;
            canUp1[b] = hz * 2.0 < rate * 0.46 ? 1.0f : 0.0f;
            canUp2[b] = hz * 4.0 < rate * 0.46 ? 1.0f : 0.0f;
            canFifth[b] = hz * 1.5 < rate * 0.46 ? 1.0f : 0.0f;
            hz += spacing * width;
        }
        reset();
    }

    void reset() noexcept
    {
        for (int b = 0; b < numBands; ++b) { aRe[b] = aIm[b] = bRe[b] = bIm[b] = shiftRe[b] = shiftIm[b] = 0.0f; lastIm[b] = lastHalfIm[b] = 0.0f; sign1[b] = sign2[b] = 1.0f; smooth1[b] = smooth2[b] = 1.0f; lowShare[b] = 1.0f; power[b] = 0.0f; }
        turn = 0;
    }

    /** lowOnly 0..1 : les octaves graves ne suivent que la note la plus basse. width 0..1 : stéréo. */
    void process (float x, float lowOnly, float width, Frame& out) noexcept
    {
        alignas (32) float halfRe[numBands], halfIm[numBands], quarterRe[numBands], quarterIm[numBands], cosine[numBands], sine[numBands], voice[numVoices][numBands];

        for (int b = 0; b < numBands; ++b)
        {
            // Deux résonateurs complexes en série
            const float r1 = aRe[b] * poleRe[b] - aIm[b] * poleIm[b] + x * gain[b];
            const float i1 = aRe[b] * poleIm[b] + aIm[b] * poleRe[b];
            aRe[b] = r1; aIm[b] = i1;
            const float r2 = bRe[b] * poleRe[b] - bIm[b] * poleIm[b] + r1 * gain[b];
            const float i2 = bRe[b] * poleIm[b] + bIm[b] * poleRe[b] + i1 * gain[b];
            bRe[b] = r2; bIm[b] = i2;

            const float m2 = r2 * r2 + i2 * i2 + 1.0e-20f, m = root (m2);
            // Chaque filtre décale la phase, différemment d'une bande à l'autre : sans correction, les bandes
            // voisines s'annulent. Le décalage d'un étage se lit entre les deux étages (premier x conjugué du
            // deuxième) ; on le lisse, pour que les autres cordes de l'accord ne le fassent pas trembler,
            // puis on l'applique deux fois.
            shiftRe[b] += (r1 * r2 + i1 * i2 - shiftRe[b]) * settle;
            shiftIm[b] += (i1 * r2 - r1 * i2 - shiftIm[b]) * settle;
            const float qr = shiftRe[b], qi = shiftIm[b], q2r = qr * qr - qi * qi, q2i = 2.0f * qr * qi;
            const float norm = 1.0f / (m * (qr * qr + qi * qi) + 1.0e-30f);
            const float c = limited ((r2 * q2r - i2 * q2i) * norm), s = limited ((r2 * q2i + i2 * q2r) * norm);      // direction de l'onde
            power[b] += (m2 - power[b]) * 0.004f;

            // Demi-phase : racine carrée complexe, dont le signe change quand la phase fait un tour
            sign1[b] *= turned (c, s, lastIm[b]);
            lastIm[b] = s;
            const float hc = root (0.5f + 0.5f * c), hs = withSign (root (0.5f - 0.5f * c), s);
            const float h1c = hc * sign1[b], h1s = hs * sign1[b];

            sign2[b] *= turned (h1c, h1s, lastHalfIm[b]);
            lastHalfIm[b] = h1s;
            const float qc = root (0.5f + 0.5f * h1c) * sign2[b], qs = withSign (root (0.5f - 0.5f * h1c), h1s) * sign2[b];
            cosine[b] = c; sine[b] = s;
            halfRe[b] = h1c; halfIm[b] = h1s; quarterRe[b] = qc; quarterIm[b] = qs;

            smooth1[b] += (1.0f - smooth1[b]) * 0.03f;
            smooth2[b] += (1.0f - smooth2[b]) * 0.03f;

            const float low = m * (1.0f - lowOnly + lowOnly * lowShare[b]);
            const float c2 = 2.0f * c * c - 1.0f;                       // cos 2p
            const float c4 = 2.0f * c2 * c2 - 1.0f;                     // cos 4p
            const float c32 = h1c * (4.0f * h1c * h1c - 3.0f);          // cos 3(p/2)
            voice[down2][b] = low * qc * smooth2[b];
            voice[down1][b] = low * h1c * smooth1[b];
            voice[fifth][b] = m * c32 * smooth1[b] * canFifth[b];
            voice[up1][b] = m * c2 * canUp1[b];
            voice[up2][b] = m * c4 * canUp2[b];
        }

        for (int k = 0; k < numVoices; ++k)
        {
            float sum[4] {}, pan[4] {};
            const float* v = voice[k];
            for (int b = 0; b < numBands; b += 4)
                for (int j = 0; j < 4; ++j) { sum[j] += v[b + j]; pan[j] += v[b + j] * side[b + j]; }
            const float mid = (sum[0] + sum[1] + sum[2] + sum[3]) * level[k], tilt = k <= down1 ? 0.0f : (pan[0] + pan[1] + pan[2] + pan[3]) * width * level[k];
            out[(size_t) k] = { mid - tilt, mid + tilt };                // le grave reste au centre
        }

        // Deux bandes voisines qui portent la même note doivent diviser leur phase dans le même sens
        if ((++turn & 7) == 0)
            for (int b = 1; b < numBands; ++b)
            {
                // Même note : même phase. On compare loin du passage à 180 degrés, où le signe change.
                if (power[b] < 1.0e-12f || cosine[b] < 0.2f || cosine[b - 1] < 0.2f || cosine[b] * cosine[b - 1] + sine[b] * sine[b - 1] < 0.92f) continue;
                const int weak = power[b] < power[b - 1] ? b : b - 1;            // c'est la plus faible qui s'aligne
                if (halfRe[b] * halfRe[b - 1] + halfIm[b] * halfIm[b - 1] < 0.0f)
                {
                    sign1[weak] = -sign1[weak]; smooth1[weak] = -smooth1[weak];  // sans saut : le fondu ramène smooth à 1
                    lastHalfIm[weak] = -lastHalfIm[weak];
                }
                else if (halfRe[b] > 0.2f && halfRe[b - 1] > 0.2f && quarterRe[b] * quarterRe[b - 1] + quarterIm[b] * quarterIm[b - 1] < 0.0f)
                {
                    sign2[weak] = -sign2[weak]; smooth2[weak] = -smooth2[weak];
                }
            }
        if ((turn & 63) == 0) findLowest();
    }

private:
    static constexpr int numBands = 80;
    static constexpr double spacing = 0.74;
    static constexpr float level[numVoices] { 1.0f, 1.0f, 1.0f, 1.0f, 1.0f };

    // Écrits sans branchement, pour que le compilateur traite plusieurs bandes à la fois
    static inline float root (float v) noexcept
    {
       #if defined (__SSE2__) || defined (_M_X64)
        return _mm_cvtss_f32 (_mm_sqrt_ss (_mm_set_ss (v > 0.0f ? v : 0.0f)));
       #else
        return std::sqrt (v > 0.0f ? v : 0.0f);
       #endif
    }
    static inline float withSign (float v, float s) noexcept             { return s < 0.0f ? -v : v; }
    static inline float limited (float v) noexcept                       { return v > 1.0f ? 1.0f : (v < -1.0f ? -1.0f : v); }
    /** -1 si la phase vient de passer par 180 degrés, sinon 1. */
    static inline float turned (float c, float s, float before) noexcept { return ((c < 0.0f) & ((s < 0.0f) != (before < 0.0f))) ? -1.0f : 1.0f; }

    void findLowest() noexcept
    {
        float top = 0.0f;
        for (int b = 0; b < numBands; ++b) top = jmax (top, power[b]);
        int lowest = 0;
        for (int b = 1; b < numBands - 1; ++b)
            if (power[b] > top * 0.05f && power[b] >= power[b - 1] && power[b] >= power[b + 1]) { lowest = b; break; }
        const float hz = centre[lowest];
        for (int b = 0; b < numBands; ++b)
        {
            const float target = top < 1.0e-11f ? lowShare[b] : (centre[b] < hz * 1.22f ? 1.0f : 0.0f);
            lowShare[b] += (target - lowShare[b]) * 0.18f;
        }
    }

    double rate = 16000.0;
    float settle = 0.002f;
    int turn = 0;
    alignas (32) float poleRe[numBands], poleIm[numBands], gain[numBands], centre[numBands], side[numBands], canUp1[numBands], canUp2[numBands], canFifth[numBands];
    alignas (32) float aRe[numBands], aIm[numBands], bRe[numBands], bIm[numBands], shiftRe[numBands], shiftIm[numBands], lastIm[numBands], lastHalfIm[numBands], sign1[numBands], sign2[numBands];
    alignas (32) float smooth1[numBands], smooth2[numBands], lowShare[numBands], power[numBands];
};

//==============================================================================
/** GRAVITÉ, l'octaveur du futur : cinq voix polyphoniques (deux octaves dessous, une dessous, la quinte,
    une et deux octaves dessus), un grave qui sait suivre la seule note de basse d'un accord, et le SAUT
    (4e potard) : toute la guitare décolle ou plonge en glissant, puis revient. */
class GravityPedal final : public ArpeggioPedal
{
public:
    void setData (const SlotData& d) noexcept override { settings = &d.gravity; }
    int  activity() const noexcept override            { return shown.load (std::memory_order_relaxed); }

    void prepare (double sampleRate, int block) override
    {
        factor = jmax (1, (int) std::lround (sampleRate / 16000.0));
        taps = 24 * factor;
        kernel.assign ((size_t) taps, 0.0f);
        double sum = 0.0;
        for (int i = 0; i < taps; ++i)       // passe-bas à 7 kHz (fenêtre de Blackman)
        {
            const double t = i - (taps - 1) * 0.5, x = twoPi * 7000.0 / sampleRate * t, w = twoPi * (i + 0.5) / taps;
            const double v = (std::abs (x) < 1.0e-9 ? 1.0 : std::sin (x) / x) * (0.42 - 0.5 * std::cos (w) + 0.08 * std::cos (2.0 * w));
            kernel[(size_t) i] = (float) v;
            sum += v;
        }
        for (auto& k : kernel) k = (float) (k / sum);
        history.assign ((size_t) taps * 2, 0.0f);
        for (auto& c : coarse) c.assign (64, 0.0f);
        octaver.prepare (sampleRate / factor);
        ArpeggioPedal::prepare (sampleRate, block);
    }

    void reset() override
    {
        ArpeggioPedal::reset();
        octaver.reset();
        std::fill (history.begin(), history.end(), 0.0f);
        for (auto& c : coarse) std::fill (c.begin(), c.end(), 0.0f);
        for (auto& f : tone) f.reset();
        for (auto& f : lowCut) f.reset();
        lastTone = lastCut = -1;
        historyAt = 0; phase = 0; coarseAt = 0;
        level = held = 0.0f; swell = 1.0f; turning = 0.0;
        travel = 0.0; heading = 0; wasOn = false; started = false; shifting = false;
        shown.store (-1, std::memory_order_relaxed);
    }

    void process (float* left, float* right, int n, const float* knobs) noexcept override
    {
        static constexpr GravitySettings defaults;
        const GravitySettings& s = settings != nullptr ? *settings : defaults;

        if (s.toneHz != lastTone)  { lastTone = s.toneHz;  for (auto& f : tone)   f.setLowPass  (fs, s.toneHz, 0.7071); }
        if (s.lowCutHz != lastCut) { lastCut  = s.lowCutHz; for (auto& f : lowCut) f.setHighPass (fs, s.lowCutHz, 0.7071); }

        const float deep = knobs[0] * 0.2f, high = knobs[1] * 0.2f, mixTarget = jlimit (0.0f, 1.0f, knobs[2] * 0.1f);
        const std::array<float, 5> target { s.down2 * 0.01f * deep, s.down1 * 0.01f * deep, s.fifth * 0.01f * high, s.up1 * 0.01f * high, s.up2 * 0.01f * high };
        const bool on = knobs[3] > 0.5f;
        if (! started) { gains = target; mix = mixTarget; wasOn = on; if (on && s.launchMode == 0) heading = 1; started = true; }

        // Le saut : reste en l'air tant que le bouton est allumé, ou fait l'aller-retour à chaque appui
        if (s.launchMode == 0) heading = on ? 1 : 0;
        else if (on != wasOn)  heading = 1;
        wasOn = on;

        const float smooth = timeCoef (fs, 0.012), slowSmooth = timeCoef (fs / factor, 0.012);
        const float fall = std::exp (-1.0f / (float) (fs * 0.080)), forget = std::exp (-1.0f / (float) (fs * 3.0));
        const float grow = (float) (1.0 / jmax (1.0, fs * s.attackMs * 0.001)), touch = (float) s.touch * 0.01f, volume = dbToGain ((float) s.volumeDb);
        const float lowOnly = (float) s.lowOnly * 0.01f, width = (float) s.width * 0.01f;
        const double up = 1.0 / (fs * s.launchMs * 0.001), back = 1.0 / (fs * s.returnMs * 0.001);

        for (int i = 0; i < n; ++i)
        {
            const float inL = left[i], inR = right[i], a = jmax (std::abs (inL), std::abs (inR));
            level = a > level ? level + (a - level) * 0.2f : level * fall;
            held = jmax (level, held * forget);
            if (detectPick (a) && s.attackMs > 0) swell = 0.0f;
            swell = jmin (1.0f, swell + grow);

            // Vers 16 kHz : une valeur sur « factor »
            history[(size_t) historyAt] = history[(size_t) (historyAt + taps)] = 0.5f * (inL + inR);
            if (++historyAt == taps) historyAt = 0;
            if (++phase >= factor)
            {
                phase = 0;
                float x = 0.0f;
                const float* h = history.data() + historyAt;
                for (int k = 0; k < taps; ++k) x += h[k] * kernel[(size_t) k];

                octaver.process (x, lowOnly, width, frame);
                const float force = 1.0f - touch + touch * (held > 0.003f ? jmin (1.0f, level / held) * jmin (1.0f, held * 6.0f) : 0.0f);
                std::array<float, 2> sum { 0.0f, 0.0f };
                for (size_t v = 0; v < 5; ++v)
                {
                    gains[v] += (target[v] - gains[v]) * slowSmooth;
                    const float g = gains[v] * (v >= 2 ? force : 1.0f);
                    sum[0] += frame[v][0] * g;
                    sum[1] += frame[v][1] * g;
                }
                coarseAt = (coarseAt + 1) & 31;
                for (size_t c = 0; c < 2; ++c) coarse[c][(size_t) coarseAt] = coarse[c][(size_t) coarseAt + 32] = undenormalise (sum[c]);
            }

            // Retour à la fréquence d'origine
            std::array<float, 2> wet { 0.0f, 0.0f };
            for (size_t c = 0; c < 2; ++c)
            {
                const float* z = coarse[c].data() + coarseAt + 32;
                for (int k = phase, j = 0; k < taps; k += factor, ++j) wet[c] += z[-j] * kernel[(size_t) k];
                wet[c] *= (float) factor;
            }

            colour (s.character, wet);
            for (size_t c = 0; c < 2; ++c) wet[c] = (float) lowCut[c].process (tone[c].process (wet[c])) * swell * volume;

            mix += (mixTarget - mix) * smooth;
            const float dry = jmin (1.0f, 2.0f - 2.0f * mix), amount = jmin (1.0f, 2.0f * mix);
            float outL = wet[0] * amount, outR = wet[1] * amount;
            const bool all = s.launchAll;
            if (all) { outL += inL * dry; outR += inR * dry; }
            jump (s, up, back, outL, outR);
            left[i]  = all ? outL : outL + inL * dry;
            right[i] = all ? outR : outR + inR * dry;
        }

        shown.store ((int) std::lround (jlimit (0.0f, 1.0f, level * 2.0f) * 1000.0f) * 1001 + (int) std::lround (travel * 1000.0), std::memory_order_relaxed);
    }

private:
    /** Fait glisser le son vers la hauteur du saut. À l'arrêt, le son passe tel quel. */
    void jump (const GravitySettings& s, double up, double back, float& l, float& r) noexcept
    {
        if (heading == 1) { travel = jmin (1.0, travel + up); if (travel >= 1.0 && s.launchMode == 1) heading = 0; }
        else travel = jmax (0.0, travel - back);

        write (l, r);
        const bool away = travel > 0.0 && s.launchTo != 0;
        if (away != shifting)
        {
            shifting = away;
            startVoice (0, (int) (fs * 0.003));
            auto& v = voices[(size_t) current];
            v.age = -1.0f;
            if (away) v.delay = 6.0;
        }
        if (shifting)
        {
            const double eased = travel * travel * (3.0 - 2.0 * travel);
            voices[(size_t) current].ratio = std::exp2 (s.launchTo * eased / 12.0) + 1.0e-9;
        }
        l = r = 0.0f;
        for (auto& v : voices) if (v.active) render (v, 1.0f, l, r);
    }

    /** La matière des octaves. */
    void colour (int character, std::array<float, 2>& wet) noexcept
    {
        switch (character)
        {
            case 1:                                                     // orgue : haut-parleur tournant
            {
                turning += 5.6 / fs;
                if (turning >= 1.0) turning -= 1.0;
                const float turn = 0.26f * (float) std::sin (twoPi * turning);
                wet[0] = std::tanh (wet[0] * 1.6f) * 0.72f * (1.0f + turn);
                wet[1] = std::tanh (wet[1] * 1.6f) * 0.72f * (1.0f - turn);
                break;
            }
            case 2: for (auto& w : wet) w = std::tanh (w * 7.0f) * 0.34f; break;                                   // néon : synthé saturé
            case 3: for (auto& w : wet) w = 0.8f * w + 0.35f * std::sin (jlimit (-3.0f, 3.0f, w * 4.0f)); break;   // verre : l'onde se replie, cristalline
            default: break;                                                                                         // pur
        }
    }

    const GravitySettings* settings = nullptr;
    PolyOctaver octaver;
    PolyOctaver::Frame frame {};
    std::vector<float> kernel, history;
    std::array<std::vector<float>, 2> coarse;
    std::array<Biquad, 2> tone, lowCut;
    std::array<float, 5> gains {};
    int factor = 3, taps = 72, historyAt = 0, phase = 0, coarseAt = 0, lastTone = -1, lastCut = -1, heading = 0;
    float level = 0.0f, held = 0.0f, swell = 1.0f;
    double turning = 0.0, travel = 0.0;
    bool wasOn = false, started = false, shifting = false;
    std::atomic<int> shown { -1 };             // force du jeu x 1001 + avancée du saut (0..1000), pour l'interface
};

//==============================================================================
/** Le catalogue, dans le même ordre que Source/Pedals.h (et que pedals.js côté interface). */
struct PedalType
{
    std::unique_ptr<Pedal> (*create)();
    std::array<KnobRange, maxPedalKnobs> ranges;
};

namespace detail
{
    template <typename T> std::unique_ptr<Pedal> make() { return std::make_unique<T>(); }
    template <DrivePedal::Voice v> std::unique_ptr<Pedal> makeDrive() { return std::make_unique<DrivePedal> (v); }
    inline constexpr KnobRange k10 { 0.0f, 10.0f, false, 0 };
    inline constexpr KnobRange none { 0.0f, 1.0f, false, 0 };
}

inline const std::array<PedalType, 16>& pedalTypes()
{
    using namespace detail;
    using V = DrivePedal::Voice;

    static const std::array<PedalType, 16> list { {
        { &make<NoiseGatePedal>,  { { { -80.0f, -20.0f, false, 0 }, { 10.0f, 1000.0f, true, 0 }, none, none } } },   // gate
        { &make<CompressorPedal>, { { k10, { 1.0f, 100.0f, true, 0 }, k10, none } } },                               // compressor
        { &makeDrive<V::screamer>,   { { k10, k10, k10, none } } },                                                 // screamer
        { &makeDrive<V::overdrive>,  { { k10, k10, k10, none } } },                                                 // overdrive
        { &makeDrive<V::distortion>, { { k10, k10, k10, none } } },                                                 // distortion
        { &makeDrive<V::fuzz>,       { { k10, k10, k10, none } } },                                                 // fuzz
        { &make<ChorusPedal>,     { { { 0.1f, 5.0f, true, 0 }, k10, k10, none } } },                                // chorus
        { &make<TremoloPedal>,    { { { 1.0f, 12.0f, true, 0 }, k10, none, none } } },                              // tremolo
        { &make<DelayPedal>,      { { { 40.0f, 1200.0f, true, 0 }, k10, k10, none } } },                            // delay
        { &make<ReverbPedal>,     { { k10, k10, k10, none } } },                                                    // reverb
        { &make<ArpeggioPedal>,   { { { 0.0f, 9.0f, false, 10 }, { 0.0f, 4.0f, false, 5 }, { 0.0f, 203.0f, false, 204 }, k10 } } },   // arpeggio
        { &make<NoteArpeggioPedal>, { { { 0.0f, 4.0f, false, 5 }, { 0.0f, 201.0f, false, 202 }, k10, k10 } } },                      // arpeggio2
        { &make<AutoWahPedal>,    { { k10, k10, k10, { 0.0f, 1.0f, false, 2 } } } },                                // autowah
        { &make<KaramelPedal>,    { { k10, k10, k10, { 0.0f, 1.0f, false, 2 } } } },                                // karamel
        { &make<OrbitPedal>,      { { k10, k10, k10, { 0.0f, 1.0f, false, 2 } } } },                                // orbite
        { &make<GravityPedal>,    { { k10, k10, k10, { 0.0f, 1.0f, false, 2 } } } },                                // gravite
    } };
    return list;
}

} // namespace jsg
