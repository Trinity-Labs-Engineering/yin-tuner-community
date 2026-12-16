#pragma once

#include <jack/jack.h>
#include <juce_core/juce_core.h>

#include "../yin/PitchTracker.h"

#include <atomic>
#include <chrono>
#include <optional>
#include <thread>
#include <vector>

// ── Constants ─────────────────────────────────────────────────────────────────

inline constexpr double kDefaultA4Frequency       = 440.0;
inline constexpr float kDefaultTuningWindowCents = 2.5f;
inline constexpr int kRingCapacitySeconds = 2;

// ── Note helpers ──────────────────────────────────────────────────────────────

static const char* const kNoteNames[] =
    { "C","C#","D","D#","E","F","F#","G","G#","A","A#","B" };

struct StringTarget
{
    juce::String id, label, noteName;
    double frequencyHz { 0.0 };
    double centsOff    { 0.0 };
    bool   nearest     { false };
    bool   inTune      { false };
};

// ── AnalysisCandidate ─────────────────────────────────────────────────────────

struct AnalysisCandidate
{
    float rmsLevel { 0.f };
    float peakLevel { 0.f };
};

// ── TunerEngine ───────────────────────────────────────────────────────────────

class TunerEngine
{
public:
    TunerEngine();
    ~TunerEngine();

    /** Open the JACK client and start the analysis thread. */
    void initialise (const juce::String& jackClientName = "houston_tuner",
                     double a4FrequencyHz = kDefaultA4Frequency,
                     bool autostartJack = false,
                     bool allowRenamedClient = false);

    /** Stop everything cleanly. */
    void shutdown();

    /** Mark the service for shutdown without tearing down the HTTP response in flight. */
    void requestShutdown (const juce::String& reason,
                          const juce::String& eventName = "shutdown requested");

    // ── Queries (called from HTTP thread) ────────────────────────────────
    juce::var getHealth()   const;
    juce::var getSnapshot() const;
    juce::var getPortMap()  const;

    /** Dispatch one JSON control action. Returns a result var or throws
     *  std::invalid_argument on an unknown/invalid action. */
    juce::var handleAction (const juce::String& action,
                            const juce::var&    params);

    bool isShutdownRequested() const noexcept;

private:
    // ── Configuration ─────────────────────────────────────────────────────
    std::atomic<double> a4Frequency { kDefaultA4Frequency };
    float tuningWindowCents { kDefaultTuningWindowCents };

    // ── JACK state ────────────────────────────────────────────────────────
    jack_client_t* jackClient { nullptr };
    jack_port_t*   signalInPort { nullptr };
    juce::String   requestedJackClientName { "houston_tuner" };
    juce::String   activeJackClientName    { "houston_tuner" };
    std::atomic<int> sampleRate { 0 };
    std::atomic<int> bufferSize { 0 };
    std::atomic<int> xrunCount  { 0 };
    std::chrono::steady_clock::time_point startedAt {};

    // ── Ring buffer (written on JACK RT thread, read on analysis thread) ─
    mutable juce::SpinLock ringLock;
    std::vector<float>     ring;
    int                    ringCapacity { 0 };
    std::atomic<int64_t>   writeSampleIndex { 0 };
    std::atomic<int>       droppedBlocks { 0 };

    // ── Analysis parameters (computed in configureAnalysisBuffers) ───────
    int frameLengthSamples { 8 };
    int hopFrames { 1 };
    std::atomic<bool> analysisReconfigure { false };

    mutable juce::CriticalSection analysisLock;
    int64_t nextAnalysisEndIndex { 0 };
    int64_t lastObservedWrite { 0 };
    std::chrono::steady_clock::time_point lastAudioAt {};
    float        inputPeak                 { 0.f };
    float        inputRms                  { 0.f };
    int          backlogSkips              { 0 };
    juce::var    lastResult;
    juce::String lastEvent   { "idle" };
    juce::String lastWarning { "" };
    juce::String shutdownReason;

    // ── Analysis thread ───────────────────────────────────────────────────
    std::thread       analysisThread;
    std::atomic<bool> analysisStopRequested { false };

    // ── Shutdown flags ────────────────────────────────────────────────────
    std::atomic<bool> shutdownRequested   { false };
    std::atomic<bool> jackShutdownNotified{ false };

    // ── YIN helper ────────────────────────────────────────────────────────
    PitchTracker tracker;

    // ── JACK callbacks ────────────────────────────────────────────────────
    static int  jackProcessCallback (jack_nframes_t frames, void* ctx);
    static int  jackBufferSizeCallback (jack_nframes_t frames, void* ctx);
    static int  jackSampleRateCallback (jack_nframes_t frames, void* ctx);
    static int  jackXRunCallback (void* ctx);
    static void jackShutdownCallback (void* ctx);

    int  process (jack_nframes_t frames);
    int  handleBufferSizeChange (jack_nframes_t frames);
    int  handleSampleRateChange (jack_nframes_t frames);
    int  handleXRun();
    void handleJackShutdown() noexcept;

    // ── Internal helpers ──────────────────────────────────────────────────
    void configureAnalysisBuffers();
    void runAnalysisCycle();
    void closeJackClient() noexcept;
    double getUptimeSeconds() const noexcept;
    juce::String currentShutdownReason() const;
    juce::String currentLastWarning() const;
    std::optional<std::vector<float>> snapshotFrame (int64_t startIdx,
                                                     int64_t endIdx);
    juce::var         buildResult   (const std::optional<YinTracker::Result>& y,
                                     const AnalysisCandidate* c) const;
    juce::var         buildIdleResult() const;
    juce::var         refreshReferenceMetadata (const juce::var& result) const;
    std::vector<StringTarget> buildStringTargets (double detectedHz,
                                                  bool   detected)   const;
    juce::var stringTargetsToVar (const std::vector<StringTarget>&)  const;

    static int    midiFromNoteName  (const juce::String& noteName);
    static double midiToFrequency   (int midi, double a4Hz);
    static juce::String noteNameFromMidi (int midi);
    static double centsDifference   (double freqHz, double refHz) noexcept;
    static juce::String describeJackStatus (jack_status_t status);

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (TunerEngine)
};
