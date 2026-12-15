#pragma once
#include <JuceHeader.h>
#include <cmath>
#include <vector>
#include <memory>
#include <atomic>

// TubeLift engine: a two-stage triode preamp in the spirit of a 1950s tape-machine
// record/playback amp (the "A" flavour). Not tape: no hysteresis, no wow, no head bump.
//
//   input -> LOW CUT -> TONE tilt -> input-transformer weight
//         -> [Off/2x/4x/8x oversampled, ADAA tube curves]  drive -> triode 1 (biased, sagging) -> interstage (Miller roll-off)
//                               -> triode 2 -> coupling cap / DC block -> level compensation
//         -> output-transformer softening -> HIGH CUT
namespace tl
{
    struct Biquad
    {
        double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0, z1 = 0, z2 = 0;

        inline float process (float xf) noexcept
        {
            const double x = xf;
            const double y = b0 * x + z1;
            z1 = b1 * x - a1 * y + z2;
            z2 = b2 * x - a2 * y;
            return (float) y;
        }
        void reset() noexcept { z1 = z2 = 0; }
        void bypass() noexcept { b0 = 1; b1 = b2 = a1 = a2 = 0; }

        void set (double B0, double B1, double B2, double A0, double A1, double A2) noexcept
        {
            b0 = B0 / A0; b1 = B1 / A0; b2 = B2 / A0; a1 = A1 / A0; a2 = A2 / A0;
        }
        static double clampF (double fs, double f) { return juce::jlimit (5.0, fs * 0.45, f); }

        void lowpass (double fs, double f, double q)
        {
            const double w = juce::MathConstants<double>::twoPi * clampF (fs, f) / fs, c = std::cos (w), al = std::sin (w) / (2 * q);
            set ((1 - c) / 2, 1 - c, (1 - c) / 2, 1 + al, -2 * c, 1 - al);
        }
        void highpass (double fs, double f, double q)
        {
            const double w = juce::MathConstants<double>::twoPi * clampF (fs, f) / fs, c = std::cos (w), al = std::sin (w) / (2 * q);
            set ((1 + c) / 2, -(1 + c), (1 + c) / 2, 1 + al, -2 * c, 1 - al);
        }
        void peak (double fs, double f, double q, double db)
        {
            const double A = std::pow (10.0, db / 40.0);
            const double w = juce::MathConstants<double>::twoPi * clampF (fs, f) / fs, c = std::cos (w), al = std::sin (w) / (2 * q);
            set (1 + al * A, -2 * c, 1 - al * A, 1 + al / A, -2 * c, 1 - al / A);
        }
        void lowShelf (double fs, double f, double db)
        {
            const double A = std::pow (10.0, db / 40.0), sA = std::sqrt (A);
            const double w = juce::MathConstants<double>::twoPi * clampF (fs, f) / fs, c = std::cos (w), al = std::sin (w) / 2 * std::sqrt (2.0);
            set (A * ((A + 1) - (A - 1) * c + 2 * sA * al), 2 * A * ((A - 1) - (A + 1) * c), A * ((A + 1) - (A - 1) * c - 2 * sA * al),
                 (A + 1) + (A - 1) * c + 2 * sA * al, -2 * ((A - 1) + (A + 1) * c), (A + 1) + (A - 1) * c - 2 * sA * al);
        }
        void highShelf (double fs, double f, double db)
        {
            const double A = std::pow (10.0, db / 40.0), sA = std::sqrt (A);
            const double w = juce::MathConstants<double>::twoPi * clampF (fs, f) / fs, c = std::cos (w), al = std::sin (w) / 2 * std::sqrt (2.0);
            set (A * ((A + 1) + (A - 1) * c + 2 * sA * al), -2 * A * ((A - 1) + (A + 1) * c), A * ((A + 1) + (A - 1) * c - 2 * sA * al),
                 (A + 1) - (A - 1) * c + 2 * sA * al, 2 * ((A - 1) - (A + 1) * c), (A + 1) - (A - 1) * c - 2 * sA * al);
        }
    };

    // One tube sound. Classic is TubeLift 1.0, untouched: both tubes lean the same way and the top
    // softens with drive. Full works like the real circuit, where each tube turns the signal upside
    // down: the second tube then rounds the side the first one left alone, so peaks come down on both
    // sides and the sound gets louder and fuller at the same peak level. Its top end stays open.
    // Its numbers were matched to harmonic measurements of the hardware-modelled "A" sound.
    struct Voice
    {
        float bias1, bias2, stage2, k, flip;
        double kd;
        float driveDb0, driveDbPerStep;
        bool darkTop;
    };
    inline constexpr Voice kClassic { 0.35f,   0.60f,   1.2f,    0.72f,  1.0f, 0.72,  -12.0f,  2.8f,    true  };
    inline constexpr Voice kFull    { 1.1855f, 0.3508f, 2.3421f, 0.127f, -1.0f, 0.127, -0.914f, 3.0849f, false };

    // Triode transfer curve: positive swing (grid conduction) bends over firmly,
    // negative swing (towards cutoff) bends later and softer -> asymmetry -> 2nd/even harmonics.
    inline float triode (float u, float k) noexcept
    {
        return u >= 0.0f ? std::tanh (u) : std::tanh (k * u) * (1.0f / k);
    }
    inline float stage (float x, float bias, float k) noexcept { return triode (x + bias, k) - triode (bias, k); }

    // Antiderivative of triode(): log(cosh u) above zero, log(cosh(0.72u))/0.72^2 below.
    // Overflow-safe form: log(cosh v) = |v| + log1p(exp(-2|v|)) - ln2.
    inline double logCosh (double v) noexcept
    {
        const double a = std::abs (v);
        return a + std::log1p (std::exp (-2.0 * a)) - 0.69314718055994530942;
    }
    inline double triodeAD (double u, double k) noexcept
    {
        return u >= 0.0 ? logCosh (u) : logCosh (k * u) / (k * k);
    }

    // First-order antiderivative anti-aliasing (ADAA) of one triode stage. Instead of sampling the
    // curve at each point it averages the curve between neighbouring samples, which removes most of
    // the aliasing the bend creates before the oversampling filter even gets involved.
    struct AdaaStage
    {
        double xPrev = 0.0, adPrev = 0.0;
        // start resting at the tube's operating point: starting from zero made a short thump
        void reset (float bias, double k) noexcept { xPrev = bias; adPrev = triodeAD (bias, k); }

        inline float process (float xin, float bias, float k, double kd) noexcept
        {
            const double u = (double) xin + bias;
            const double ad = triodeAD (u, kd);
            const double dx = u - xPrev;
            double y;
            if (std::abs (dx) > 1.0e-5)
                y = (ad - adPrev) / dx;
            else
                y = triode ((float) (0.5 * (u + xPrev)), k);   // nearly flat: midpoint value
            xPrev = u; adPrev = ad;
            return (float) (y - triode (bias, k));
        }
    };

    class Engine
    {
    public:
        static constexpr int kMaxTopSections = 8;

        void prepare (double sampleRate, int maxBlock, int numChannels)
        {
            fs = sampleRate;
            nch = juce::jmax (1, numChannels);
            for (int i = 0; i < 3; ++i)
            {
                oss[i] = std::make_unique<juce::dsp::Oversampling<float>> ((size_t) nch, (size_t) (i + 1),
                            juce::dsp::Oversampling<float>::filterHalfBandFIREquiripple, true, true);
                oss[i]->initProcessing ((size_t) maxBlock);
                osLat[i + 1] = juce::roundToInt (oss[i]->getLatencyInSamples());

                // Full voice: steep low-pass before coming back down, so harmonics just above the
                // audible range can't fold back (the oversampling filter alone lets a few through).
                const double f = fs * (double) (2 << i);
                const double pass = std::min (20500.0, fs * 0.43), edge = std::min (pass * 1.24, fs * 0.53);   // centre +- half the transition
                numTop[i] = 0;
                auto co = juce::dsp::FilterDesign<double>::designIIRLowpassHighOrderEllipticMethod (0.5 * (pass + edge), f, (edge - pass) / f, -0.1, -70.0);
                for (auto* c : co)
                {
                    if (numTop[i] >= kMaxTopSections) break;
                    auto& b = topProto[i][numTop[i]++];
                    const auto& q = c->coefficients;
                    if (c->getFilterOrder() >= 2) b.set (q[0], q[1], q[2], 1.0, q[3], q[4]);
                    else                          b.set (q[0], q[1], 0.0,  1.0, q[2], 0.0);
                }
            }
            for (auto& g : { &gLow, &gTone, &gHigh, &gDrive, &gHcMix }) g->fresh = true;
            gBuf.assign ((size_t) maxBlock * 8 + 8, 1.0f);
            cBuf.assign ((size_t) maxBlock * 8 + 8, 1.0f);
            ch.assign ((size_t) nch, Ch {});
            for (auto& c : ch) c.pad.assign ((size_t) juce::jmax (1, osLat[3]), 0.0f);
            applyOversampling();
        }

        // 0 = Off, 1 = 2x, 2 = 4x, 3 = 8x. Cheap (no allocation): safe to call from the audio thread.
        void setOversampling (int index)
        {
            index = juce::jlimit (0, 3, index);
            if (index == osIndex) return;
            osIndex = index;
            if (! ch.empty()) applyOversampling();
        }
        int getOversampling() const { return osIndex; }

        void setVoice (bool full)
        {
            const Voice& v = full ? kFull : kClassic;
            if (&v == voice) return;
            voice = &v;
            if (! ch.empty()) applyOversampling();
        }

    private:
        void applyOversampling()
        {
            os = osIndex > 0 ? oss[osIndex - 1].get() : nullptr;
            osFs = fs * (double) (1 << osIndex);
            envAtk = 1.0f - (float) std::exp (-1.0 / (0.002 * osFs));
            envRel = 1.0f - (float) std::exp (-1.0 / (0.090 * osFs));
            driveSm.reset (osFs, 0.05);
            compSm.reset (osFs, 0.05);
            lastDrive = -1.0f;
            if (osIndex > 0)
                for (auto& c : ch) for (int i = 0; i < numTop[osIndex - 1]; ++i) c.top[i] = topProto[osIndex - 1][i];
            setParams (tDrive, tLowCut, tTone, tHighCut, true);
            reset();
        }

    public:
        void reset()
        {
            for (auto& c : ch)
            {
                for (auto* b : { &c.lowcut, &c.tiltLo, &c.tiltHi, &c.weight, &c.inter, &c.dc, &c.soften, &c.highcut })
                    b->reset();
                c.env = 0.0f;
                c.t1.reset (voice->bias1, voice->kd); c.t2.reset (voice->bias2, voice->kd);
                for (auto& b : c.top) b.reset();
                std::fill (c.pad.begin(), c.pad.end(), 0.0f); c.padPos = 0;
            }
            for (auto& o : oss) if (o) o->reset();
        }

        // Always the delay of the 8x setting, whatever is selected, so live playback and renders
        // line up exactly and changing the quality never shifts the track.
        int latency() const { return osLat[3]; }

        float driveToGain (float drive) const
        {
            return juce::Decibels::decibelsToGain (voice->driveDb0 + drive * voice->driveDbPerStep);
        }

        // Static level match: a -12 dBFS signal leaves at roughly the level it came in, whatever
        // the drive, so DRIVE changes the colour instead of just blasting the volume.
        float compensationFor (float g) const
        {
            constexpr int N = 96;
            constexpr float a = 0.25f;   // -12 dBFS reference
            double si = 0, so = 0, mean = 0;
            float out[N];
            for (int i = 0; i < N; ++i)
            {
                const float s = a * std::sin (juce::MathConstants<float>::twoPi * (float) i / (float) N);
                out[i] = stage (voice->flip * stage (s * g, voice->bias1, voice->k) * voice->stage2, voice->bias2, voice->k);
                mean += out[i];
                si += (double) s * s;
            }
            mean /= N;
            for (int i = 0; i < N; ++i) so += (out[i] - mean) * (out[i] - mean);
            return so > 1.0e-12 ? (float) std::sqrt (si / so) : 1.0f;
        }

        // Targets. Everything glides there inside process(), so no control clicks when it is moved.
        void setParams (float drive, float lowCut, float tone, float highCut, bool force = false)
        {
            tDrive = drive; tLowCut = lowCut; tTone = tone; tHighCut = highCut;
            if (force || std::abs (drive - lastDrive) > 1.0e-4f)
            {
                lastDrive = drive;
                const float g = driveToGain (drive);
                if (force) { driveSm.setCurrentAndTargetValue (g); compSm.setCurrentAndTargetValue (compensationFor (g)); }
                else       { driveSm.setTargetValue (g);           compSm.setTargetValue (compensationFor (g)); }
            }
            if (force || gLow.fresh)
            {
                gLow.snap (lowCut); gTone.snap (tone); gHigh.snap (highCut); gDrive.snap (drive); gHcMix.snap (hcTarget());
                updateFilters();
            }
        }

    private:
        float hcTarget() const { return tHighCut >= 19900.0f ? 0.0f : 1.0f; }

        bool glidesSettled() const
        {
            return gLow.settled (tLowCut) && gTone.settled (tTone) && gHigh.settled (tHighCut) && gDrive.settled (tDrive) && gHcMix.settled (hcTarget());
        }

        void stepGlides (int n)
        {
            const double a = 1.0 - std::exp (-(double) n / (0.015 * fs));
            gLow.next (tLowCut, a); gTone.next (tTone, a); gHigh.next (tHighCut, a); gDrive.next (tDrive, a); gHcMix.next (hcTarget(), a);
            updateFilters();
        }

        void updateFilters()
        {
            const float lowCut = gLow.v, tone = gTone.v, highCut = gHigh.v, d = gDrive.v / 10.0f;
            for (auto& c : ch)
            {
                c.lowcut.highpass (fs, lowCut, 0.707);
                c.tiltLo.lowShelf (fs, 900.0, -tone * 6.0);
                c.tiltHi.highShelf (fs, 900.0, tone * 6.0);
                c.weight.peak (fs, 170.0, 0.75, 1.6);                     // input transformer: a little low-mid body
                c.dc.highpass (osFs, 9.0, 0.707);                          // coupling cap
                if (voice->darkTop)
                {
                    c.inter.lowpass (osFs, 21000.0 * std::pow (0.42, d), 0.6); // Miller roll-off: more drive, softer top
                    c.soften.highShelf (fs, 7500.0, -0.6 - 2.2 * d);           // output transformer
                }
                else { c.inter.bypass(); c.soften.bypass(); }
                c.highcut.lowpass (fs, highCut, 0.707);
            }
        }

    public:
        // In-place on 'block' (block size must be <= maxBlock given to prepare)
        void process (juce::dsp::AudioBlock<float> block)
        {
            const int total = (int) block.getNumSamples();
            for (int pos = 0; pos < total;)
            {
                int n = total - pos;
                if (! glidesSettled()) { n = std::min (n, 8); stepGlides (n); }   // a control is moving: small steps
                processChunk (block.getSubBlock ((size_t) pos, (size_t) n));
                pos += n;
            }
        }

    private:
        void processChunk (juce::dsp::AudioBlock<float> block)
        {
            const Voice vc = *voice;
            const int topN = (vc.darkTop || osIndex == 0) ? 0 : numTop[osIndex - 1];
            const float hcMix = gHcMix.v;
            const int pad = osLat[3] - osLat[osIndex];
            const int nc = juce::jmin ((int) block.getNumChannels(), nch);
            const int n = (int) block.getNumSamples();
            if (n == 0 || ch.empty()) return;

            for (int c = 0; c < nc; ++c)
            {
                auto& s = ch[(size_t) c];
                auto* d = block.getChannelPointer ((size_t) c);
                for (int i = 0; i < n; ++i)
                {
                    float x = s.lowcut.process (d[i]);
                    x = s.tiltLo.process (x);
                    x = s.tiltHi.process (x);
                    d[i] = s.weight.process (x);
                }
            }

            auto sub = block.getSubsetChannelBlock (0, (size_t) nc);
            auto up = os != nullptr ? os->processSamplesUp (sub) : sub;
            const int un = (int) up.getNumSamples();
            for (int i = 0; i < un; ++i) { gBuf[(size_t) i] = driveSm.getNextValue(); cBuf[(size_t) i] = compSm.getNextValue(); }

            float pk = 0.0f;
            for (int c = 0; c < nc; ++c)
            {
                auto& s = ch[(size_t) c];
                auto* d = up.getChannelPointer ((size_t) c);
                for (int i = 0; i < un; ++i)
                {
                    const float x = d[i] * gBuf[(size_t) i];
                    const float ax = std::abs (x);
                    pk = std::max (pk, ax);
                    s.env += (ax > s.env ? envAtk : envRel) * (ax - s.env);
                    // supply sag: loud passages push the first triode's bias -> blooming, fatter even harmonics
                    const float bias = vc.bias1 + 0.10f * std::min (s.env, 2.5f);
                    float y = s.t1.process (x, bias, vc.k, vc.kd);
                    y = s.inter.process (y);
                    y = s.t2.process (vc.flip * y * vc.stage2, vc.bias2, vc.k, vc.kd) * vc.flip;
                    y = s.dc.process (y);
                    y *= cBuf[(size_t) i];
                    for (int t = 0; t < topN; ++t) y = s.top[t].process (y);
                    d[i] = y;
                }
            }
            if (os != nullptr) os->processSamplesDown (sub);

            for (int c = 0; c < nc; ++c)
            {
                auto& s = ch[(size_t) c];
                auto* d = block.getChannelPointer ((size_t) c);
                for (int i = 0; i < n; ++i)
                {
                    const float x = s.soften.process (d[i]);
                    const float h = s.highcut.process (x);      // kept running, blended in only when HIGH CUT is on
                    float y = hcMix <= 0.0f ? x : hcMix >= 1.0f ? h : x + hcMix * (h - x);
                    if (pad > 0)
                    {
                        std::swap (y, s.pad[(size_t) s.padPos]);
                        if (++s.padPos >= pad) s.padPos = 0;
                    }
                    d[i] = y;
                }
            }

            // ATTITUDE: how hard the signal hits the first tube
            float prev = attitudePeak.load();
            while (pk > prev && ! attitudePeak.compare_exchange_weak (prev, pk)) {}
        }

    public:
        std::atomic<float> attitudePeak { 0.0f };

    private:
        // soft two-pole glide that lands exactly on its target
        struct Glide
        {
            float v = 0, mid = 0; bool fresh = true;
            void snap (float t) { v = mid = t; fresh = false; }
            bool settled (float t) const { return v == t && mid == t; }
            void next (float t, double a)
            {
                if (settled (t)) return;
                mid += (float) a * (t - mid); v += (float) a * (mid - v);
                const float eps = 1.0e-4f * std::max (1.0f, std::abs (t));
                if (std::abs (t - v) < eps && std::abs (t - mid) < eps) snap (t);
            }
        };
        struct Ch
        {
            Biquad lowcut, tiltLo, tiltHi, weight, inter, dc, soften, highcut;
            float env = 0.0f;
            AdaaStage t1, t2;
            Biquad top[kMaxTopSections];
            std::vector<float> pad;
            int padPos = 0;
        };

        double fs = 44100.0, osFs = 176400.0;
        int nch = 2;
        std::unique_ptr<juce::dsp::Oversampling<float>> oss[3];
        juce::dsp::Oversampling<float>* os = nullptr;
        int osIndex = 2;   // 4x, as TubeLift has always run
        std::vector<Ch> ch;
        std::vector<float> gBuf, cBuf;
        juce::SmoothedValue<float, juce::ValueSmoothingTypes::Multiplicative> driveSm { 1.0f }, compSm { 1.0f };
        float envAtk = 0.01f, envRel = 0.0001f;
        float tDrive = 3.0f, tLowCut = 20.0f, tTone = 0.0f, tHighCut = 20000.0f, lastDrive = -1.0f;
        Glide gLow, gTone, gHigh, gDrive, gHcMix;
        const Voice* voice = &kFull;
        int osLat[4] { 0, 0, 0, 0 };
        Biquad topProto[3][kMaxTopSections];
        int numTop[3] { 0, 0, 0 };
    };
}
