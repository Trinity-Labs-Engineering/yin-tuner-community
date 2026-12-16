#pragma once

#include <juce_core/juce_core.h>
#include "../engine/TunerEngine.h"

#include <string>
#include <thread>

// Forward-declare httplib types to avoid pulling in the heavy header everywhere
namespace httplib
{
    class Server;
    class Response;
}

/**
 * HttpApiServer
 *
 * Thin wrapper around cpp-httplib that exposes the same four endpoints as the
 * Python ThreadingHTTPServer:
 *
 *   GET  /          – service info
 *   GET  /health    – TunerEngine::getHealth()
 *   GET  /state     – TunerEngine::getSnapshot()
 *   GET  /ports     – TunerEngine::getPortMap()
 *   POST /api       – TunerEngine::handleAction()
 *
 * All responses are JSON with permissive CORS headers, matching the Python
 * server's behaviour so the React frontend needs no changes.
 */
class HttpApiServer
{
public:
    HttpApiServer();
    ~HttpApiServer();

    /** Bind and start serving in a background thread. */
    void start (TunerEngine& engine,
                const std::string& host = "127.0.0.1",
                int                port = 7714);

    /** Signal the server to stop and join the background thread. */
    void stop();

private:
    std::unique_ptr<httplib::Server> server;
    std::thread                      serverThread;

    static void addCorsHeaders (httplib::Response& res);
    static std::string varToJson (const juce::var& v);

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (HttpApiServer)
};
