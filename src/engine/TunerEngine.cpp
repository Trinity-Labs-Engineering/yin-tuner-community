#include "TunerEngine.h"

#include <algorithm>
#include <cmath>
#include <stdexcept>

// ── Note helpers ──────────────────────────────────────────────────────────────

static const struct { const char* id; const char* label; const char* noteName; }
kGuitarStrings[] = {
    { "string-low-e",  "Low E", "E2" },
    { "string-a",      "A",     "A2" },
    { "string-d",      "D",     "D3" },
    { "string-g",      "G",     "G3" },
    { "string-b",      "B",     "B3" },
    { "string-high-e", "High E","E4" },
};

int TunerEngine::midiFromNoteName (const juce::String& noteName)
{
    juce::String raw = noteName.trim().toUpperCase();
    if (raw.length() < 2)
        throw std::invalid_argument ("Could not parse note name.");

    juce::String label, octaveStr;
    if (raw[1] == '#') { label = raw.substring (0, 2); octaveStr = raw.substring (2); }
    else               { label = raw.substring (0, 1); octaveStr = raw.substring (1); }

    int noteIndex = -1;
    for (int i = 0; i < 12; ++i)
        if (label == kNoteNames[i]) { noteIndex = i; break; }

    if (noteIndex < 0)
        throw std::invalid_argument ("Unknown note label.");

    return (octaveStr.getIntValue() + 1) * 12 + noteIndex;
}

double TunerEngine::midiToFrequency (int midi, double a4Hz)
{
    return a4Hz * std::pow (2.0, (midi - 69) / 12.0);
}

juce::String TunerEngine::noteNameFromMidi (int midi)
{
    const int octave = (midi / 12) - 1;
    return juce::String (kNoteNames[midi % 12]) + juce::String (octave);
}

double TunerEngine::centsDifference (double freqHz, double refHz) noexcept
{
    if (freqHz <= 0.0 || refHz <= 0.0) return 0.0;
    return 1200.0 * std::log2 (freqHz / refHz);
}

juce::String TunerEngine::describeJackStatus (jack_status_t status)
{
    juce::StringArray messages;

    if (status & JackFailure)        messages.add ("JACK reported a generic client error.");
    if (status & JackInvalidOption)  messages.add ("JACK rejected one of the requested client options.");
    if (status & JackNameNotUnique)  messages.add ("The requested JACK client name is already in use.");
    if (status & JackServerFailed)   messages.add ("Unable to connect to the JACK server.");
    if (status & JackServerError)    messages.add ("The JACK server reported an internal error.");
    if (status & JackNoSuchClient)   messages.add ("The requested JACK client does not exist.");
    if (status & JackLoadFailure)    messages.add ("JACK could not load an internal client.");
    if (status & JackInitFailure)    messages.add ("JACK could not initialise the client.");
    if (status & JackShmFailure)     messages.add ("JACK shared-memory setup failed.");
    if (status & JackVersionError)   messages.add ("The JACK protocol version is incompatible.");
    if (status & JackBackendError)   messages.add ("The JACK backend reported an error.");
    if (status & JackClientZombie)   messages.add ("The JACK client is no longer usable.");

    if (messages.isEmpty())
        messages.add ("The JACK client could not be opened.");

    return messages.joinIntoString (" ");
}

// ── ctor / dtor ───────────────────────────────────────────────────────────────

TunerEngine::TunerEngine()
    : startedAt (std::chrono::steady_clock::now())
{
    lastResult = buildIdleResult();
}

TunerEngine::~TunerEngine()
{
    shutdown();
}

// ── JACK lifecycle ────────────────────────────────────────────────────────────

void TunerEngine::initialise (const juce::String& clientName,
                              double a4Hz,
                              bool autostartJack,
                              bool allowRenamedClient)
{
    if (jackClient != nullptr)
        return;

    requestedJackClientName = clientName.trim();
    if (requestedJackClientName.isEmpty())
        requestedJackClientName = "houston_tuner";

    activeJackClientName = requestedJackClientName;
    a4Frequency.store (juce::jlimit (400.0, 480.0, a4Hz));
    shutdownRequested.store (false);
    jackShutdownNotified.store (false);
    xrunCount.store (0);
    droppedBlocks.store (0);
    sampleRate.store (0);
    bufferSize.store (0);
    startedAt = std::chrono::steady_clock::now();

    {
        juce::ScopedLock sl (analysisLock);
        lastEvent = "starting";
        lastWarning.clear();
        shutdownReason.clear();
        lastResult = buildIdleResult();
    }

    jack_options_t options = JackNullOption;
    if (! autostartJack)
        options = static_cast<jack_options_t> (options | JackNoStartServer);
    if (! allowRenamedClient)
        options = static_cast<jack_options_t> (options | JackUseExactName);

    jack_status_t status = static_cast<jack_status_t> (0);
    jackClient = jack_client_open (requestedJackClientName.toRawUTF8(), options, &status);
    if (jackClient == nullptr)
        throw std::runtime_error (describeJackStatus (status).toStdString());

    try
    {
        if (auto* name = jack_get_client_name (jackClient))
            activeJackClientName = juce::String (name);

        signalInPort = jack_port_register (jackClient,
                                           "signal_in",
                                           JACK_DEFAULT_AUDIO_TYPE,
                                           JackPortIsInput,
                                           0);
        if (signalInPort == nullptr)
            throw std::runtime_error ("Failed to register JACK input port 'signal_in'.");

        if (jack_set_process_callback (jackClient, &TunerEngine::jackProcessCallback, this) != 0)
            throw std::runtime_error ("Failed to register the JACK process callback.");

        if (jack_set_buffer_size_callback (jackClient, &TunerEngine::jackBufferSizeCallback, this) != 0)
            throw std::runtime_error ("Failed to register the JACK buffer-size callback.");

        if (jack_set_sample_rate_callback (jackClient, &TunerEngine::jackSampleRateCallback, this) != 0)
            throw std::runtime_error ("Failed to register the JACK sample-rate callback.");

        if (jack_set_xrun_callback (jackClient, &TunerEngine::jackXRunCallback, this) != 0)
            throw std::runtime_error ("Failed to register the JACK xrun callback.");

        jack_on_shutdown (jackClient, &TunerEngine::jackShutdownCallback, this);

        sampleRate.store ((int)jack_get_sample_rate (jackClient));
        bufferSize.store ((int)jack_get_buffer_size (jackClient));
        configureAnalysisBuffers();

        if (jack_activate (jackClient) != 0)
            throw std::runtime_error ("Failed to activate the JACK client.");

        analysisStopRequested.store (false);
        analysisThread = std::thread ([this]
        {
            while (! analysisStopRequested.load())
            {
                runAnalysisCycle();
                std::this_thread::sleep_for (std::chrono::milliseconds (5));
            }
        });

        juce::ScopedLock sl (analysisLock);
        lastEvent = "ready";
    }
    catch (...)
    {
        closeJackClient();
        throw;
    }
}

void TunerEngine::shutdown()
{
    analysisStopRequested.store (true);
    if (analysisThread.joinable())
        analysisThread.join();

    closeJackClient();
}

void TunerEngine::closeJackClient() noexcept
{
    auto* client = jackClient;
    if (client == nullptr)
        return;

    if (jack_deactivate (client) != 0)
    {
        juce::ScopedLock sl (analysisLock);
        if (lastWarning.isEmpty())
            lastWarning = "The JACK client did not deactivate cleanly.";
    }

    jack_client_close (client);
    jackClient = nullptr;
    signalInPort = nullptr;
}

void TunerEngine::requestShutdown (const juce::String& reason,
                                   const juce::String& eventName)
{
    shutdownRequested.store (true);

    juce::ScopedLock sl (analysisLock);
    if (shutdownReason.isEmpty())
        shutdownReason = reason;
    if (eventName.isNotEmpty())
        lastEvent = eventName;
}

bool TunerEngine::isShutdownRequested() const noexcept
{
    return shutdownRequested.load() || jackShutdownNotified.load();
}

double TunerEngine::getUptimeSeconds() const noexcept
{
    const auto uptime = std::chrono::steady_clock::now() - startedAt;
    return juce::roundToIntAccurate (
               std::chrono::duration<double> (uptime).count() * 1000.0)
         / 1000.0;
}

juce::String TunerEngine::currentShutdownReason() const
{
    juce::ScopedLock sl (analysisLock);
    if (shutdownReason.isNotEmpty())
        return shutdownReason;

    if (jackShutdownNotified.load())
        return "JACK server shutdown";

    return {};
}

juce::String TunerEngine::currentLastWarning() const
{
    juce::ScopedLock sl (analysisLock);
    if (lastWarning.isNotEmpty())
        return lastWarning;

    if (jackShutdownNotified.load())
        return "JACK server shutdown";

    const int dropped = droppedBlocks.load();
    if (dropped > 0)
    {
        return "Tuner callback dropped "
             + juce::String (dropped)
             + " audio block"
             + (dropped == 1 ? "" : "s")
             + " while analysis was catching up.";
    }

    return {};
}

// ── JACK callbacks ────────────────────────────────────────────────────────────

int TunerEngine::jackProcessCallback (jack_nframes_t frames, void* ctx)
{
    return static_cast<TunerEngine*> (ctx)->process (frames);
}

int TunerEngine::jackBufferSizeCallback (jack_nframes_t frames, void* ctx)
{
    return static_cast<TunerEngine*> (ctx)->handleBufferSizeChange (frames);
}

int TunerEngine::jackSampleRateCallback (jack_nframes_t frames, void* ctx)
{
    return static_cast<TunerEngine*> (ctx)->handleSampleRateChange (frames);
}

int TunerEngine::jackXRunCallback (void* ctx)
{
    return static_cast<TunerEngine*> (ctx)->handleXRun();
}

void TunerEngine::jackShutdownCallback (void* ctx)
{
    static_cast<TunerEngine*> (ctx)->handleJackShutdown();
}

int TunerEngine::process (jack_nframes_t frames)
{
    if (signalInPort == nullptr || frames == 0)
        return 0;

    const auto* src = static_cast<const jack_default_audio_sample_t*> (
        jack_port_get_buffer (signalInPort, frames));

    if (src == nullptr)
        return 0;

    juce::SpinLock::ScopedTryLockType lock (ringLock);
    if (! lock.isLocked() || ring.empty() || ringCapacity <= 0)
    {
        droppedBlocks.fetch_add (1);
        return 0;
    }

    const auto write = writeSampleIndex.load();
    const auto numSamples = (int)frames;
    const auto writeOffset = (int)(write % ringCapacity);
    const auto firstSpan = std::min (numSamples, ringCapacity - writeOffset);

    std::copy_n (src, (size_t)firstSpan, ring.begin() + writeOffset);

    if (firstSpan < numSamples)
    {
        std::copy_n (src + firstSpan,
                     (size_t)(numSamples - firstSpan),
                     ring.begin());
    }

    writeSampleIndex.store (write + numSamples);
    return 0;
}

int TunerEngine::handleBufferSizeChange (jack_nframes_t frames)
{
    bufferSize.store ((int)frames);
    return 0;
}

int TunerEngine::handleSampleRateChange (jack_nframes_t frames)
{
    sampleRate.store ((int)frames);
    analysisReconfigure.store (true);
    return 0;
}

int TunerEngine::handleXRun()
{
    xrunCount.fetch_add (1);
    return 0;
}

void TunerEngine::handleJackShutdown() noexcept
{
    jackShutdownNotified.store (true);
}

// ── Analysis thread body ──────────────────────────────────────────────────────

// ── Internal analysis helpers ─────────────────────────────────────────────────

void TunerEngine::configureAnalysisBuffers()
{
    const int currentSampleRate = std::max (1, sampleRate.load());

    juce::ScopedLock sl (analysisLock);
    juce::SpinLock::ScopedLockType ringScope (ringLock);

    tracker.prepare (currentSampleRate);
    frameLengthSamples = tracker.frameLength();
    hopFrames = std::max (1, (int)std::lround (currentSampleRate * PitchTracker::hopSeconds));
    ringCapacity = std::max (16384, currentSampleRate * kRingCapacitySeconds);
    ring.assign ((size_t)ringCapacity, 0.0f);
    writeSampleIndex.store (0);
    nextAnalysisEndIndex = frameLengthSamples;
    lastObservedWrite = 0;
    lastAudioAt = std::chrono::steady_clock::now();
    inputPeak    = 0.f;
    inputRms     = 0.f;
    backlogSkips = 0;
    droppedBlocks.store (0);
    lastResult = buildIdleResult();
}

void TunerEngine::runAnalysisCycle()
{
    if (analysisReconfigure.exchange (false))
        configureAnalysisBuffers();

    const auto write = writeSampleIndex.load();
    const auto now = std::chrono::steady_clock::now();
    if (write != lastObservedWrite)
    {
        lastObservedWrite = write;
        lastAudioAt = now;
    }
    else if (now - lastAudioAt > std::chrono::milliseconds (150))
    {
        // JACK can stop delivering callbacks without supplying silence. Expire
        // the display on wall time too, independently of the sample clock.
        tracker.reset();
        juce::ScopedLock sl (analysisLock);
        inputPeak = inputRms = 0.f;
        lastResult = buildIdleResult();
        lastEvent = "listening";
        return;
    }
    if (write < nextAnalysisEndIndex)
        return;

    // Analyse the latest complete hop once, never drain a stale backlog. This
    // bounds CPU work per cycle and keeps release detection current under load.
    const auto end = write - (write - frameLengthSamples) % hopFrames;
    if (end - nextAnalysisEndIndex >= 2 * hopFrames)
    {
        tracker.reset();
        juce::ScopedLock sl (analysisLock);
        ++backlogSkips;
    }
    auto samples = snapshotFrame (end - frameLengthSamples, end);
    if (! samples)
        return;
    const auto frame = tracker.process (samples->data(), (int)samples->size(), end);
    AnalysisCandidate candidate { frame.rms, frame.peak };
    auto result = buildResult (frame.pitch, &candidate);
    result.getDynamicObject()->setProperty ("raw_frequency_hz", (double)frame.rawFrequencyHz);

    juce::ScopedLock sl (analysisLock);
    inputPeak = frame.peak;
    inputRms = frame.rms;
    lastResult = result;
    lastEvent = frame.pitch ? "tracking" : "listening";
    nextAnalysisEndIndex = end + hopFrames;
}

std::optional<std::vector<float>>
TunerEngine::snapshotFrame (int64_t startIdx, int64_t endIdx)
{
    const auto count = (int)(endIdx - startIdx);
    if (count <= 0)
        return std::nullopt;

    std::vector<float> frame ((size_t)count);
    juce::SpinLock::ScopedLockType lock (ringLock);
    if (ring.empty() || ringCapacity <= 0)
        return std::nullopt;

    const auto write = writeSampleIndex.load();
    const auto availableStart = std::max ((int64_t)0, write - (int64_t)ringCapacity);
    if (startIdx < availableStart || endIdx > write)
        return std::nullopt;

    const auto head = (int)(startIdx % ringCapacity);

    if (head + count <= ringCapacity)
    {
        std::copy (ring.begin() + head, ring.begin() + head + count, frame.begin());
    }
    else
    {
        const auto first = ringCapacity - head;
        std::copy (ring.begin() + head, ring.end(), frame.begin());
        std::copy (ring.begin(),
                   ring.begin() + (count - first),
                   frame.begin() + first);
    }

    return frame;
}

// ── Result builders ───────────────────────────────────────────────────────────

juce::var TunerEngine::buildIdleResult() const
{
    auto obj = std::make_unique<juce::DynamicObject>();
    obj->setProperty ("detected",            false);
    obj->setProperty ("tracking_confident",  false);
    obj->setProperty ("frequency_hz",        0.0);
    obj->setProperty ("raw_frequency_hz",    0.0);
    obj->setProperty ("note_name",           "--");
    obj->setProperty ("note_label",          "--");
    obj->setProperty ("octave",              juce::var());
    obj->setProperty ("midi_note",           juce::var());
    obj->setProperty ("target_frequency_hz", 0.0);
    obj->setProperty ("cents",               0.0);
    obj->setProperty ("direction",           "idle");
    obj->setProperty ("in_tune",             false);
    obj->setProperty ("clarity",             0.0);
    obj->setProperty ("selected_cmndf",      1.0);
    obj->setProperty ("period_frames",       0.0);
    obj->setProperty ("period_seconds",      0.0);
    obj->setProperty ("rms_level",           0.0);
    obj->setProperty ("peak_level",          0.0);
    obj->setProperty ("status",              "Listening for a stable note");
    return juce::var (obj.release());
}

juce::var TunerEngine::buildResult (const std::optional<YinTracker::Result>& yOpt,
                                    const AnalysisCandidate* c) const
{
    const auto rms  = c ? c->rmsLevel  : 0.f;
    const auto peak = c ? c->peakLevel : 0.f;

    if (! yOpt)
    {
        auto idle = buildIdleResult();
        idle.getDynamicObject()->setProperty ("rms_level",  (double)rms);
        idle.getDynamicObject()->setProperty ("peak_level", (double)peak);
        return idle;
    }

    const auto referenceA4 = a4Frequency.load();
    const auto freqHz = (double)yOpt->frequencyHz;
    const auto midiFloat = 69.0 + 12.0 * std::log2 (freqHz / referenceA4);
    const auto midiNote = (int)std::round (midiFloat);
    const auto nearestHz = midiToFrequency (midiNote, referenceA4);
    const auto cents = centsDifference (freqHz, nearestHz);
    const auto name = noteNameFromMidi (midiNote);
    const auto label = name.dropLastCharacters (1);
    const auto octave = name.getLastCharacters (1).getIntValue();
    const auto inTune = std::abs (cents) <= (double)tuningWindowCents;
    const auto direction = inTune ? "in_tune" : (cents > 0 ? "sharp" : "flat");

    auto obj = std::make_unique<juce::DynamicObject>();
    obj->setProperty ("detected",            true);
    obj->setProperty ("tracking_confident",  true);
    obj->setProperty ("frequency_hz",        juce::roundToIntAccurate (freqHz * 10000.0) / 10000.0);
    obj->setProperty ("note_name",           name);
    obj->setProperty ("note_label",          label);
    obj->setProperty ("octave",              octave);
    obj->setProperty ("midi_note",           midiNote);
    obj->setProperty ("target_frequency_hz", juce::roundToIntAccurate (nearestHz * 10000.0) / 10000.0);
    obj->setProperty ("cents",               juce::roundToIntAccurate (cents * 1000.0) / 1000.0);
    obj->setProperty ("direction",           direction);
    obj->setProperty ("in_tune",             inTune);
    obj->setProperty ("clarity",             juce::roundToIntAccurate ((double)yOpt->clarity * 1000000.0) / 1000000.0);
    obj->setProperty ("selected_cmndf",      juce::roundToIntAccurate ((double)yOpt->cmndf * 1000000.0) / 1000000.0);
    obj->setProperty ("period_frames",       juce::roundToIntAccurate ((double)yOpt->tau * 1000000.0) / 1000000.0);
    obj->setProperty ("period_seconds",
                      juce::roundToIntAccurate (((double)yOpt->tau / std::max (1, sampleRate.load())) * 1000000.0) / 1000000.0);
    obj->setProperty ("rms_level",           juce::roundToIntAccurate ((double)rms * 1000000.0) / 1000000.0);
    obj->setProperty ("peak_level",          juce::roundToIntAccurate ((double)peak * 1000000.0) / 1000000.0);
    obj->setProperty ("status",              inTune ? juce::String ("In tune")
                                                    : (cents > 0 ? "Too sharp" : "Too flat"));
    return juce::var (obj.release());
}

juce::var TunerEngine::refreshReferenceMetadata (const juce::var& result) const
{
    if (! (bool)result["detected"])
        return buildIdleResult();

    const auto freqHz = (double)result["frequency_hz"];
    if (freqHz <= 0.0)
        return buildIdleResult();

    YinTracker::Result fakeYin;
    fakeYin.tau         = (float)result["period_frames"];
    fakeYin.integerTau  = std::max (1, (int)std::round (fakeYin.tau));
    fakeYin.frequencyHz = (float)freqHz;
    fakeYin.cmndf       = (float)result["selected_cmndf"];
    fakeYin.clarity     = (float)result["clarity"];

    AnalysisCandidate fakeCandidate;
    fakeCandidate.rmsLevel  = (float)result["rms_level"];
    fakeCandidate.peakLevel = (float)result["peak_level"];

    auto refreshed = buildResult (fakeYin, &fakeCandidate);
    refreshed.getDynamicObject()->setProperty ("raw_frequency_hz", result["raw_frequency_hz"]);
    return refreshed;
}

std::vector<StringTarget>
TunerEngine::buildStringTargets (double detectedHz, bool detected) const
{
    const auto referenceA4 = a4Frequency.load();
    juce::String nearestId;
    auto nearestDistance = std::numeric_limits<double>::infinity();

    if (detected && detectedHz > 0.0)
    {
        for (const auto& target : kGuitarStrings)
        {
            const auto targetFrequency = midiToFrequency (midiFromNoteName (target.noteName), referenceA4);
            const auto distance = std::abs (centsDifference (detectedHz, targetFrequency));
            if (distance < nearestDistance)
            {
                nearestDistance = distance;
                nearestId = target.id;
            }
        }
    }

    std::vector<StringTarget> targets;
    targets.reserve ((int)std::size (kGuitarStrings));

    for (const auto& target : kGuitarStrings)
    {
        const auto midi = midiFromNoteName (target.noteName);
        const auto frequency = midiToFrequency (midi, referenceA4);
        const auto centsOff = (detected && detectedHz > 0.0)
                            ? centsDifference (detectedHz, frequency)
                            : 0.0;
        targets.push_back ({
            target.id,
            target.label,
            target.noteName,
            frequency,
            centsOff,
            juce::String (target.id) == nearestId,
            detected && std::abs (centsOff) <= (double)tuningWindowCents
        });
    }

    return targets;
}

juce::var TunerEngine::stringTargetsToVar (const std::vector<StringTarget>& targets) const
{
    juce::Array<juce::var> values;
    for (const auto& target : targets)
    {
        auto obj = std::make_unique<juce::DynamicObject>();
        obj->setProperty ("id",           target.id);
        obj->setProperty ("label",        target.label);
        obj->setProperty ("note_name",    target.noteName);
        obj->setProperty ("frequency_hz", juce::roundToIntAccurate (target.frequencyHz * 10000.0) / 10000.0);
        obj->setProperty ("cents_off",    juce::roundToIntAccurate (target.centsOff * 1000.0) / 1000.0);
        obj->setProperty ("nearest",      target.nearest);
        obj->setProperty ("in_tune",      target.inTune);
        values.add (juce::var (obj.release()));
    }

    return juce::var (values);
}

// ── Public queries ────────────────────────────────────────────────────────────

juce::var TunerEngine::getHealth() const
{
    auto obj = std::make_unique<juce::DynamicObject>();
    obj->setProperty ("ok",
                      jackClient != nullptr
                      && signalInPort != nullptr
                      && ! isShutdownRequested());
    obj->setProperty ("service",             "houston-tuner");
    obj->setProperty ("jack_client_name",    activeJackClientName);
    obj->setProperty ("sample_rate",         sampleRate.load());
    obj->setProperty ("buffer_size",         bufferSize.load());
    obj->setProperty ("uptime_seconds",      getUptimeSeconds());
    obj->setProperty ("shutdown_requested",  isShutdownRequested());
    obj->setProperty ("shutdown_reason",     currentShutdownReason());
    return juce::var (obj.release());
}

juce::var TunerEngine::getPortMap() const
{
    auto obj = std::make_unique<juce::DynamicObject>();

    const auto portName = signalInPort != nullptr
                        ? juce::String (jack_port_name (signalInPort))
                        : (activeJackClientName + ":signal_in");

    obj->setProperty ("signal_in", portName);
    return juce::var (obj.release());
}

juce::var TunerEngine::getSnapshot() const
{
    juce::var tunerState;
    float peak = 0.f;
    float rms = 0.f;
    int backlogSkipsCopy = 0, frameLengthCopy = 0, hopFramesCopy = 0;
    juce::String event;

    {
        juce::ScopedLock sl (analysisLock);
        tunerState = lastResult.clone();
        peak = inputPeak;
        rms = inputRms;
        backlogSkipsCopy = backlogSkips;
        frameLengthCopy = frameLengthSamples;
        hopFramesCopy = hopFrames;
        event = lastEvent;
    }

    auto* tuner = tunerState.getDynamicObject();
    if (tuner != nullptr)
    {
        tuner->setProperty ("peak_level",          juce::roundToIntAccurate ((double)peak * 1000000.0) / 1000000.0);
        tuner->setProperty ("rms_level",           juce::roundToIntAccurate ((double)rms * 1000000.0) / 1000000.0);
        tuner->setProperty ("a4_frequency",        juce::roundToIntAccurate (a4Frequency.load() * 10000.0) / 10000.0);
        tuner->setProperty ("threshold",           juce::roundToIntAccurate ((double)0.10f * 10000.0) / 10000.0);
        tuner->setProperty ("search_range_hz",
                            juce::var (new juce::DynamicObject()));
        tuner->setProperty ("tuning_window_cents", juce::roundToIntAccurate ((double)tuningWindowCents * 1000.0) / 1000.0);
        tuner->setProperty ("analysis_window_ms",
                            juce::roundToIntAccurate (((double)frameLengthCopy / std::max (1, sampleRate.load())) * 1000000.0) / 1000.0);
        tuner->setProperty ("analysis_hop_ms",
                            juce::roundToIntAccurate (((double)hopFramesCopy / std::max (1, sampleRate.load())) * 1000000.0) / 1000.0);
        tuner->setProperty ("pitch_smoothing_window_ms",
                            juce::roundToIntAccurate (PitchTracker::smoothingSeconds * 1000.0));
        tuner->setProperty ("level_gate_open_rms", (double)PitchTracker::openLevel);
        tuner->setProperty ("level_gate_close_rms", (double)PitchTracker::closeLevel);
        tuner->setProperty ("best_local_window_ms",
                            0.0);

        if (auto* range = tuner->getProperty ("search_range_hz").getDynamicObject())
        {
            range->setProperty ("min", juce::roundToIntAccurate (PitchTracker::minFrequency * 1000.0) / 1000.0);
            range->setProperty ("max", juce::roundToIntAccurate (PitchTracker::maxFrequency * 1000.0) / 1000.0);
        }

        const auto detectedHz = (double)tunerState["frequency_hz"];
        const auto detected = (bool)tunerState["detected"];
        tuner->setProperty ("string_targets",
                            stringTargetsToVar (buildStringTargets (detectedHz, detected)));
    }

    auto serviceObj = std::make_unique<juce::DynamicObject>();
    serviceObj->setProperty ("ready",              jackClient != nullptr);
    serviceObj->setProperty ("shutdown",           isShutdownRequested());
    serviceObj->setProperty ("shutdown_requested", isShutdownRequested());
    serviceObj->setProperty ("shutdown_reason",    currentShutdownReason());
    serviceObj->setProperty ("last_event",         jackShutdownNotified.load() ? juce::String ("shutdown requested") : event);
    serviceObj->setProperty ("last_warning",       currentLastWarning());
    serviceObj->setProperty ("uptime_seconds",     getUptimeSeconds());

    auto jackObj = std::make_unique<juce::DynamicObject>();
    jackObj->setProperty ("client_name",            activeJackClientName);
    jackObj->setProperty ("sample_rate",            sampleRate.load());
    jackObj->setProperty ("buffer_size",            bufferSize.load());
    jackObj->setProperty ("cpu_load_percent",
                          jackClient != nullptr
                              ? juce::roundToIntAccurate ((double)jack_cpu_load (jackClient) * 1000.0) / 1000.0
                              : 0.0);
    jackObj->setProperty ("xrun_count",             xrunCount.load());
    jackObj->setProperty ("dropped_process_blocks", droppedBlocks.load());
    jackObj->setProperty ("analysis_backlog_skips", backlogSkipsCopy);
    jackObj->setProperty ("ports",                  getPortMap());

    auto root = std::make_unique<juce::DynamicObject>();
    root->setProperty ("service", juce::var (serviceObj.release()));
    root->setProperty ("jack",    juce::var (jackObj.release()));
    root->setProperty ("tuner",   tunerState);
    return juce::var (root.release());
}

juce::var TunerEngine::handleAction (const juce::String& action,
                                     const juce::var& params)
{
    const auto actionName = action.trim().toLowerCase();

    if (actionName == "reference.set")
    {
        const auto value = params["frequency"];
        if (! (value.isInt() || value.isInt64() || value.isDouble()))
            throw std::invalid_argument ("'frequency' must be a number between 400 and 480.");

        const auto frequency = juce::jlimit (400.0, 480.0, (double)value);
        if (frequency != (double)value)
            throw std::invalid_argument ("'frequency' must be between 400 and 480.");

        a4Frequency.store (frequency);
        {
            juce::ScopedLock sl (analysisLock);
            lastEvent = "reference set to " + juce::String (frequency, 2) + " Hz";
            lastResult = refreshReferenceMetadata (lastResult);
        }

        auto result = std::make_unique<juce::DynamicObject>();
        result->setProperty ("a4_frequency", frequency);
        return juce::var (result.release());
    }

    if (actionName == "reference.reset")
    {
        a4Frequency.store (kDefaultA4Frequency);
        {
            juce::ScopedLock sl (analysisLock);
            lastEvent = "reference reset";
            lastResult = refreshReferenceMetadata (lastResult);
        }

        auto result = std::make_unique<juce::DynamicObject>();
        result->setProperty ("a4_frequency", kDefaultA4Frequency);
        return juce::var (result.release());
    }

    if (actionName == "service.shutdown")
    {
        requestShutdown ("Requested by API");

        auto result = std::make_unique<juce::DynamicObject>();
        result->setProperty ("shutdown_requested", true);
        return juce::var (result.release());
    }

    throw std::invalid_argument ("Unknown action '" + action.toStdString() + "'.");
}
