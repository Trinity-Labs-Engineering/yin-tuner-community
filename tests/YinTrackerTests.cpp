#include "yin/PitchTracker.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <iostream>
#include <limits>
#include <random>
#include <string>
#include <vector>

namespace
{
constexpr double pi = 3.14159265358979323846;
int failures = 0;
int checks = 0;
double worstCents = 0.0, worstMotion = 0.0, worstAcquisition = 0.0;

void check (bool condition, const std::string& message)
{
    ++checks;
    if (! condition)
    {
        if (failures < 50) std::cerr << "FAIL: " << message << '\n';
        ++failures;
    }
}

double cents (double actual, double expected)
{
    return 1200.0 * std::log2 (actual / expected);
}

std::vector<float> tone (int rate, double hz, double seconds, int voice, double amplitude = 0.15)
{
    std::vector<float> samples ((size_t)std::lround (seconds * rate));
    std::mt19937 random (12345);
    std::uniform_real_distribution<double> noise (-1.0, 1.0);
    for (size_t i = 0; i < samples.size(); ++i)
    {
        const double t = (double)i / rate;
        double value = 0.0;
        const int partials = voice == 0 ? 1 : 12;
        for (int h = 1; h <= partials && hz * h < rate * 0.45; ++h)
        {
            double gain = 1.0 / (h * h);
            if (voice == 1) gain = h == 1 ? 0.28 : (h == 2 ? 0.85 : 0.3 / (h - 2));
            if (voice == 2) gain = h == 1 ? 0.0 : 1.0 / h;
            if (voice == 3) gain = h == 1 ? 0.10 : (h == 2 ? 1.0 : 0.5 / h);
            const double envelope = voice == 0 ? 1.0 : (1.0 - std::exp (-t / 0.002)) * std::exp (-t * (0.6 + 0.12 * h));
            value += gain * envelope * std::sin (2.0 * pi * hz * h * t + h * 0.37);
        }
        // A repeatable, percussive broadband onset plus a quiet input noise floor.
        if (voice != 0) value += 0.7 * std::exp (-t / 0.003) * noise (random);
        samples[i] = (float)(amplitude * value + 0.00015 * noise (random));
    }
    return samples;
}

void pianoRange()
{
    for (int rate : { 44100, 48000, 96000 })
        for (int voice : { 0, 1, 2, 3 })
            for (int midi = 21; midi <= 108; ++midi)
            {
                // Missing fundamentals need at least two surviving harmonics.
                if (voice == 2 && 3 * 440 * std::exp2 ((midi - 69) / 12.0) >= 0.45 * rate)
                    continue;
                const double hz = 440 * std::exp2 ((midi - 69) / 12.0);
                auto audio = tone (rate, hz, 0.65, voice);
                PitchTracker tracker;
                tracker.prepare (rate);
                const int window = tracker.frameLength(), hop = (int)std::lround (rate * PitchTracker::hopSeconds);
                audio.insert (audio.begin(), window, 0.f);
                int first = -1, valid = 0, inaccurate = 0, wrongFirst = 0;
                double low = 1e9, high = -1e9;
                for (int end = window; end <= (int)audio.size(); end += hop)
                {
                    const auto frame = tracker.process (audio.data() + end - window, window, end);
                    if (! frame.pitch) continue;
                    const double error = cents (frame.pitch->frequencyHz, hz);
                    if (first < 0)
                    {
                        first = end - window;
                        wrongFirst = std::abs (error) > 2.5;
                    }
                    if (end - window < rate * 0.2) continue;
                    ++valid;
                    worstCents = std::max (worstCents, std::abs (error));
                    low = std::min (low, error);
                    high = std::max (high, error);
                    if (std::abs (error) > 2.5) ++inaccurate;
                }
                const std::string label = "MIDI " + std::to_string (midi) + ", voice " + std::to_string (voice) + ", rate " + std::to_string (rate);
                check (first >= 0 && first < rate * 0.20, label + " acquisition " + std::to_string ((double)first / rate));
                check (! wrongFirst, label + " wrong first pitch");
                check (valid >= 20 && inaccurate == 0, label + " tuning errors " + std::to_string (inaccurate) + ", range " + std::to_string (low) + ".." + std::to_string (high));
                check (high - low < 2.5, label + " unstable sustain");
                worstAcquisition = std::max (worstAcquisition, (double)first / rate);
                worstMotion = std::max (worstMotion, high - low);
            }
}

void detuningAndTransitions()
{
    constexpr int rate = 48000;
    for (int midi : { 21, 36, 60, 69, 96, 108 })
        for (double offset : { -17.0, 12.0 })
        {
            const double expected = 440.0 * std::exp2 ((midi - 69) / 12.0 + offset / 1200.0);
            auto audio = tone (rate, expected, 0.6, 1);
            PitchTracker tracker;
            tracker.prepare (rate);
            PitchTracker::Frame frame;
            const int window = tracker.frameLength();
            for (int end = window; end <= (int)audio.size(); end += 960)
                frame = tracker.process (audio.data() + end - window, window, end);
            check (frame.pitch && std::abs (cents (frame.pitch->frequencyHz, expected)) < 1.0,
                   "detuning preserved MIDI " + std::to_string (midi));
        }
    for (const auto& pair : { std::pair { 440.0, 880.0 }, { 440.0, 27.5 }, { 27.5, 4186.0090448 }, { 440.0, 466.1637615 } })
    {
        auto audio = tone (rate, pair.first, 0.4, 0);
        auto next = tone (rate, pair.second, 0.5, 0);
        const int transition = (int)audio.size();
        audio.insert (audio.end(), next.begin(), next.end());
        PitchTracker tracker;
        tracker.prepare (rate);
        int settled = -1;
        bool invented = false;
        const int window = tracker.frameLength();
        for (int end = window; end <= (int)audio.size(); end += 960)
        {
            const auto frame = tracker.process (audio.data() + end - window, window, end);
            if (! frame.pitch || end < transition) continue;
            const double oldError = std::abs (cents (frame.pitch->frequencyHz, pair.first));
            const double newError = std::abs (cents (frame.pitch->frequencyHz, pair.second));
            if (newError < 2.5 && settled < 0) settled = end - transition;
            if (oldError > 10 && newError > 10) invented = true;
        }
        check (! invented, "note change must not average unrelated notes");
        check (settled >= 0 && settled < 0.24 * rate, "note change should acquire promptly");
    }
}

void sustainAndResponse()
{
    constexpr int rate = 48000;
    // Decaying, slightly inharmonic partials and beating unison strings, for
    // longer than the acquisition tests. The fundamental remains A440/12-TET.
    for (int midi : { 21, 36, 60, 69, 84, 96, 108 })
    {
        const double hz = 440 * std::exp2 ((midi - 69) / 12.0);
        std::vector<float> audio (3 * rate);
        for (int i = 0; i < (int)audio.size(); ++i)
        {
            const double t = (double)i / rate;
            double value = 0.0;
            for (int h = 1; h <= 8; ++h)
            {
                const double partial = hz * h * std::sqrt ((1.0 + 0.00004 * h * h) / 1.00004);
                if (partial >= 0.45 * rate) break;
                value += std::exp (-t * (0.4 + h * 0.04)) / (h * h)
                       * std::sin (2 * pi * partial * t + h * 0.21);
            }
            value += 0.2 * std::exp (-t * 0.5) * std::sin (2 * pi * hz * std::exp2 (0.8 / 1200) * t);
            audio[i] = (float)(0.15 * value);
        }
        PitchTracker tracker;
        tracker.prepare (rate);
        const int window = tracker.frameLength();
        int valid = 0;
        double low = 1e9, high = -1e9;
        for (int end = window; end <= (int)audio.size(); end += 960)
        {
            const auto frame = tracker.process (audio.data() + end - window, window, end);
            if (end < rate / 2) continue;
            if (frame.pitch)
            {
                ++valid;
                const double error = cents (frame.pitch->frequencyHz, hz);
                low = std::min (low, error);
                high = std::max (high, error);
            }
        }
        check (valid > 120 && low > -2.5 && high < 2.5 && high - low < 2.5,
               "inharmonic/beating sustain MIDI " + std::to_string (midi));
    }

    // A real tuning change must survive smoothing, including changes too small
    // to trigger the note-switch logic. No dead band or snapping to concert pitch.
    auto audio = tone (rate, 440, 0.6, 0);
    auto changed = tone (rate, 440 * std::exp2 (8.0 / 1200), 0.7, 0);
    audio.insert (audio.end(), changed.begin(), changed.end());
    PitchTracker tracker;
    tracker.prepare (rate);
    const int window = tracker.frameLength();
    PitchTracker::Frame final;
    for (int end = window; end <= (int)audio.size(); end += 960)
        final = tracker.process (audio.data() + end - window, window, end);
    check (final.pitch && std::abs (cents (final.pitch->frequencyHz, 440) - 8) < 0.3,
           "small real tuning change survives smoothing");

    auto opening = tone (rate, 440, 0.4, 0, 0.02);
    auto middle = tone (rate, 440, 0.4, 0, 0.003);
    auto quiet = tone (rate, 440, 0.2, 0, 0.0007);
    audio = opening;
    audio.insert (audio.end(), middle.begin(), middle.end());
    audio.insert (audio.end(), quiet.begin(), quiet.end());
    audio.insert (audio.end(), middle.begin(), middle.end());
    tracker.reset();
    bool held = false, reopened = false;
    for (int end = window; end <= (int)audio.size(); end += 960)
    {
        const auto frame = tracker.process (audio.data() + end - window, window, end);
        if (end > rate * 0.65 && end < rate * 0.8) held |= (bool)frame.pitch;
        if (end > rate * 1.15) reopened |= (bool)frame.pitch;
    }
    check (held && ! reopened, "level hysteresis holds a decay but rejects quiet acquisition");
}

void silenceAndNoise()
{
    constexpr int rate = 48000;
    for (int mode = 0; mode < 7; ++mode)
    {
        PitchTracker tracker;
        tracker.prepare (rate);
        auto audio = tone (rate, 440, 0.5, 0);
        const int release = (int)audio.size();
        audio.resize (release + rate / 2);
        std::mt19937 random (43);
        std::uniform_real_distribution<float> noise (-1.f, 1.f);
        for (size_t i = release; i < audio.size(); ++i)
        {
            if (mode == 1) audio[i] = noise (random) * 0.0008f;
            if (mode == 2) audio[i] = (float)(0.0007 * std::sin (2 * pi * 440 * i / rate));
            if (mode == 3) audio[i] = 0.2f;
            if (mode == 4) audio[i] = noise (random) * 0.1f;
            if (mode == 5) audio[i] = std::numeric_limits<float>::quiet_NaN();
            if (mode == 6) audio[i] = i == (size_t)release ? 1.f : 0.f;
        }
        const int window = tracker.frameLength();
        int lateReadings = 0;
        for (int end = window; end <= (int)audio.size(); end += 960)
        {
            const auto frame = tracker.process (audio.data() + end - window, window, end);
            const double allowance = mode == 4 || mode == 3 ? 0.14 : 0.06;
            if (end > release + rate * allowance && frame.pitch) ++lateReadings;
        }
        check (lateReadings == 0, "release/noise mode " + std::to_string (mode));
    }
    YinTracker yin;
    std::vector<float> silence (5763, 0.f);
    check (! yin.run (silence.data(), (int)silence.size(), rate, 9, 1920), "YIN rejects silence");
    std::fill (silence.begin(), silence.end(), 0.3f);
    check (! yin.run (silence.data(), (int)silence.size(), rate, 9, 1920), "YIN rejects DC");
}
}

int main()
{
    const auto start = std::chrono::steady_clock::now();
    pianoRange();
    detuningAndTransitions();
    sustainAndResponse();
    silenceAndNoise();
    const auto seconds = std::chrono::duration<double> (std::chrono::steady_clock::now() - start).count();
    std::cout << checks << " checks, " << failures << " failures in " << seconds << " s\n"
              << "Worst sustained error: " << worstCents << " cents; movement: " << worstMotion
              << " cents; acquisition: " << worstAcquisition * 1000 << " ms\n";
    return failures ? EXIT_FAILURE : EXIT_SUCCESS;
}
