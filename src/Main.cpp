#include <atomic>
#include <csignal>
#include <thread>

#include <juce_core/juce_core.h>

#include "engine/TunerEngine.h"
#include "http/HttpApiServer.h"

// ── CLI argument defaults ─────────────────────────────────────────────────────

static constexpr const char* kDefaultHost       = "127.0.0.1";
static constexpr int         kDefaultPort       = 7714;
static constexpr const char* kDefaultClientName = "houston_tuner";
static constexpr double      kDefaultA4Hz       = 440.0;

static std::atomic<int> gPendingSignal { 0 };

static void handleSignal (int signalNumber)
{
    gPendingSignal.store (signalNumber);
}

static void printUsage()
{
    juce::Logger::writeToLog (
        "Usage: houston_tuner_service [options]\n"
        "  --host <addr>              HTTP bind address (default: 127.0.0.1)\n"
        "  --port <n>                 HTTP bind port    (default: 7714)\n"
        "  --jack-name <name>         JACK client name  (default: houston_tuner)\n"
        "  --a4 <hz>                  A4 reference Hz   (default: 440.0)\n"
        "  --a4-frequency <hz>        Alias for --a4\n"
        "  --autostart-jack           Allow JACK to start automatically\n"
        "  --allow-renamed-client     Allow JACK to rename the client if needed\n"
    );
}

int main (int argc, char* argv[])
{
    juce::String host = kDefaultHost;
    int port = kDefaultPort;
    double a4 = kDefaultA4Hz;
    juce::String clientName = kDefaultClientName;
    bool autostartJack = false;
    bool allowRenamedClient = false;

    juce::StringArray args;
    for (int i = 1; i < argc; ++i)
        args.add (juce::String (argv[i]));

    for (int i = 0; i < args.size(); ++i)
    {
        const auto& arg = args[i];

        auto getNext = [&]() -> juce::String {
            return (i + 1 < args.size()) ? args[++i] : juce::String();
        };

        if (arg == "--host")                         host = getNext();
        else if (arg == "--port")                   port = getNext().getIntValue();
        else if (arg == "--jack-name")              clientName = getNext();
        else if (arg == "--a4" || arg == "--a4-frequency") a4 = getNext().getDoubleValue();
        else if (arg == "--autostart-jack")         autostartJack = true;
        else if (arg == "--allow-renamed-client")   allowRenamedClient = true;
        else if (arg == "--help")
        {
            printUsage();
            return 0;
        }
    }

    if (host.isEmpty())
        host = kDefaultHost;
    if (clientName.isEmpty())
        clientName = kDefaultClientName;
    if (port <= 0)
        port = kDefaultPort;

    juce::Logger::writeToLog ("Starting Houston tuner service");

    TunerEngine engine;
    HttpApiServer apiServer;

    try
    {
        engine.initialise (clientName, a4, autostartJack, allowRenamedClient);
        apiServer.start (engine, host.toStdString(), port);
    }
    catch (const std::exception& e)
    {
        juce::Logger::writeToLog ("Startup failed: " + juce::String (e.what()));
        apiServer.stop();
        engine.shutdown();
        return 1;
    }

    juce::Logger::writeToLog ("Tuner API listening on http://"
                              + host + ":" + juce::String (port));
    juce::Logger::writeToLog ("JACK ports: "
                              + juce::JSON::toString (engine.getPortMap(), true));

    std::signal (SIGINT, &handleSignal);
    std::signal (SIGTERM, &handleSignal);

    while (true)
    {
        const auto signalNumber = gPendingSignal.exchange (0);
        if (signalNumber != 0)
        {
            engine.requestShutdown (signalNumber == SIGTERM
                                        ? "Received SIGTERM"
                                        : "Received SIGINT");
        }

        if (engine.isShutdownRequested())
            break;

        std::this_thread::sleep_for (std::chrono::milliseconds (100));
    }

    apiServer.stop();
    engine.shutdown();
    return 0;
}
