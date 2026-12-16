#include "HttpApiServer.h"

// Pull in the full httplib implementation exactly once (header-only library)
#include "httplib.h"

#include <stdexcept>

// ── Helpers ───────────────────────────────────────────────────────────────────

void HttpApiServer::addCorsHeaders (httplib::Response& res)
{
    res.set_header ("Access-Control-Allow-Origin",  "*");
    res.set_header ("Access-Control-Allow-Headers", "Content-Type");
    res.set_header ("Access-Control-Allow-Methods", "GET,POST,OPTIONS");
}

std::string HttpApiServer::varToJson (const juce::var& v)
{
    return juce::JSON::toString (v, false).toStdString();
}

// ── ctor / dtor ───────────────────────────────────────────────────────────────

HttpApiServer::HttpApiServer()  = default;
HttpApiServer::~HttpApiServer() { stop(); }

// ── start ─────────────────────────────────────────────────────────────────────

void HttpApiServer::start (TunerEngine& engine,
                           const std::string& host,
                           int                port)
{
    server = std::make_unique<httplib::Server>();

    // ── OPTIONS (CORS preflight) ──────────────────────────────────────────
    server->Options (".*", [] (const httplib::Request&, httplib::Response& res)
    {
        addCorsHeaders (res);
        res.status = 204;
    });

    // ── GET / ─────────────────────────────────────────────────────────────
    server->Get ("/", [&] (const httplib::Request&, httplib::Response& res)
    {
        auto obj = std::make_unique<juce::DynamicObject>();
        obj->setProperty ("service", "houston-tuner");
        auto ep = std::make_unique<juce::DynamicObject>();
        ep->setProperty ("health", "/health");
        ep->setProperty ("state",  "/state");
        ep->setProperty ("ports",  "/ports");
        ep->setProperty ("api",    "/api");
        obj->setProperty ("endpoints", juce::var (ep.release()));

        addCorsHeaders (res);
        res.set_content (varToJson (juce::var (obj.release())), "application/json");
    });

    // ── GET /health ───────────────────────────────────────────────────────
    server->Get ("/health", [&] (const httplib::Request&, httplib::Response& res)
    {
        addCorsHeaders (res);
        res.set_content (varToJson (engine.getHealth()), "application/json");
    });

    // ── GET /state ────────────────────────────────────────────────────────
    server->Get ("/state", [&] (const httplib::Request&, httplib::Response& res)
    {
        addCorsHeaders (res);
        res.set_content (varToJson (engine.getSnapshot()), "application/json");
    });

    // ── GET /ports ────────────────────────────────────────────────────────
    server->Get ("/ports", [&] (const httplib::Request&, httplib::Response& res)
    {
        addCorsHeaders (res);
        res.set_content (varToJson (engine.getPortMap()), "application/json");
    });

    // ── POST /api ─────────────────────────────────────────────────────────
    server->Post ("/api", [&] (const httplib::Request& req, httplib::Response& res)
    {
        addCorsHeaders (res);

        juce::var payload;
        {
            auto err = juce::JSON::parse (juce::String (req.body), payload);
            if (err.failed() || payload.getDynamicObject() == nullptr)
            {
                res.status = 400;
                res.set_content ("{\"ok\":false,\"error\":\"Invalid JSON body.\"}",
                                 "application/json");
                return;
            }
        }

        const juce::String action = payload["action"].toString().trim();
        const juce::var    params = payload["params"].isObject()
                                  ? payload["params"]
                                  : juce::var (new juce::DynamicObject());
        try
        {
            auto result = engine.handleAction (action, params);

            auto envelope = std::make_unique<juce::DynamicObject>();
            envelope->setProperty ("ok",     true);
            envelope->setProperty ("action", action);
            envelope->setProperty ("result", result);
            envelope->setProperty ("state",  engine.getSnapshot());

            res.set_content (varToJson (juce::var (envelope.release())),
                             "application/json");
        }
        catch (const std::invalid_argument& e)
        {
            res.status = 400;
            auto err = std::make_unique<juce::DynamicObject>();
            err->setProperty ("ok",    false);
            err->setProperty ("error", juce::String (e.what()));
            res.set_content (varToJson (juce::var (err.release())),
                             "application/json");
        }
        catch (const std::exception& e)
        {
            res.status = 500;
            auto err = std::make_unique<juce::DynamicObject>();
            err->setProperty ("ok",    false);
            err->setProperty ("error", juce::String (e.what()));
            res.set_content (varToJson (juce::var (err.release())),
                             "application/json");
        }
    });

    // ── 404 fallback ──────────────────────────────────────────────────────
    server->set_error_handler ([] (const httplib::Request& req, httplib::Response& res)
    {
        addCorsHeaders (res);
        if (res.status == 404)
        {
            auto obj = std::make_unique<juce::DynamicObject>();
            obj->setProperty ("ok",    false);
            obj->setProperty ("error",
                              juce::String ("Unknown endpoint '")
                                  + juce::String (req.path.c_str())
                                  + "'.");
            res.set_content (varToJson (juce::var (obj.release())), "application/json");
        }
    });

    if (! server->bind_to_port (host, port))
        throw std::runtime_error ("Failed to bind the tuner HTTP API to "
                                  + host + ":" + std::to_string (port) + ".");

    // ── Serve in a detached background thread ─────────────────────────────
    serverThread = std::thread ([this]
    {
        server->listen_after_bind();
    });
}

// ── stop ──────────────────────────────────────────────────────────────────────

void HttpApiServer::stop()
{
    if (server)
        server->stop();

    if (serverThread.joinable())
        serverThread.join();
}
