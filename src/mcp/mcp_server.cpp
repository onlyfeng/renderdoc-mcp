#include "mcp/mcp_server.h"
#include "mcp/tool_registry.h"
#include "core/session.h"
#include "core/diff_session.h"
#include "core/errors.h"
#include <algorithm>
#include <array>
#include <stdexcept>
#include <string_view>

using json = nlohmann::json;

namespace renderdoc::mcp {

namespace {

constexpr auto kModernVersion = "2026-07-28";
constexpr std::array<std::string_view, 3> kLegacyVersions{
    "2025-11-25", "2025-06-18", "2025-03-26"
};
constexpr auto kVersionKey = "io.modelcontextprotocol/protocolVersion";
constexpr auto kCapabilitiesKey = "io.modelcontextprotocol/clientCapabilities";
constexpr auto kServerInfoKey = "io.modelcontextprotocol/serverInfo";

const json kServerInfo = {{"name", "renderdoc-mcp"}, {"version", "1.0.0"}};
const json kCapabilities = {{"tools", json::object()}};

} // namespace

// ── Injection constructor ──────────────────────────────────────────────────

McpServer::McpServer(core::Session& session, core::DiffSession& diffSession, ToolRegistry& registry)
    : m_session(&session)
    , m_diffSession(&diffSession)
    , m_registry(&registry)
    , m_initialized(false)
{
}

McpServer::~McpServer() = default;

void McpServer::shutdown()
{
    if(m_session)
        m_session->close();
    if(m_diffSession)
        m_diffSession->close();
}

// ── JSON-RPC helpers ────────────────────────────────────────────────────────

json McpServer::makeResponse(const json& id, const json& result)
{
    json resp;
    resp["jsonrpc"] = "2.0";
    resp["id"] = id;
    resp["result"] = result;
    return resp;
}

json McpServer::makeError(const json& id, int code, const std::string& message)
{
    json resp;
    resp["jsonrpc"] = "2.0";
    resp["id"] = id;
    resp["error"]["code"] = code;
    resp["error"]["message"] = message;
    return resp;
}

json McpServer::makeToolResult(const json& data, bool isError)
{
    json result;
    json content;
    content["type"] = "text";

    if(data.is_string())
        content["text"] = data.get<std::string>();
    else
        content["text"] = data.dump();

    result["content"] = json::array({content});
    if(isError)
        result["isError"] = true;
    return result;
}

// ── Message dispatch ────────────────────────────────────────────────────────

json McpServer::handleMessage(const json& msg)
{
    if(!msg.is_object())
        return makeError(nullptr, -32600, "Invalid Request: expected object");
    const json id = msg.value("id", json(nullptr));
    if(!msg.contains("jsonrpc") || msg["jsonrpc"] != "2.0" ||
       !msg.contains("method") || !msg["method"].is_string())
        return makeError(id, -32600, "Invalid Request: expected jsonrpc 2.0 and a method");

    const auto& method = msg["method"].get_ref<const std::string&>();
    const json params = msg.value("params", json::object());
    const json meta = params.is_object() ? params.value("_meta", json::object()) : json::object();
    const bool isModern = method == "server/discover" || meta.contains(kVersionKey) ||
                          meta.contains(kCapabilitiesKey);

    if(!msg.contains("id"))
    {
        if(!isModern && method == "notifications/initialized" && m_initializeReceived)
            m_initialized = true;
        return nullptr;
    }

    if(!params.is_object() || !meta.is_object())
        return makeError(id, -32602, "Invalid params: params and _meta must be objects");

    if(isModern)
        return handleModernRequest(msg, method, id, meta);

    // Route methods
    if(method == "initialize")
    {
        if(m_initializeReceived)
            return makeError(id, -32600, "Server already initialized");
        return handleInitialize(msg);
    }
    else if(method == "ping")
        return makeResponse(id, json::object());
    else if(method == "shutdown")
    {
        shutdown();
        return makeResponse(id, json::object());
    }
    else if(method == "tools/list" || method == "tools/call")
    {
        if(!m_initialized)
            return makeError(id, -32002, "Server not initialized");
        if(method == "tools/list")
            return handleToolsList(msg);
        return handleToolsCall(msg);
    }
    else
        return makeError(id, -32601, "Method not found: " + method);
}

json McpServer::handleBatch(const json& arr)
{
    // Check for initialize in batch (forbidden by MCP spec)
    for(const auto& msg : arr)
    {
        if(msg.is_object() && msg.contains("method") && msg["method"] == "initialize")
            return makeError(nullptr, -32600, "Invalid Request: initialize must not appear in a JSON-RPC batch");
    }

    json responses = json::array();
    for(const auto& msg : arr)
    {
        if(!msg.is_object())
        {
            responses.push_back(makeError(nullptr, -32600, "Invalid Request: batch element is not an object"));
            continue;
        }
        json resp = handleMessage(msg);
        if(!resp.is_null())
            responses.push_back(resp);
    }

    // If all were notifications, return nothing
    if(responses.empty())
        return nullptr;

    return responses;
}

// ── MCP method handlers ─────────────────────────────────────────────────────

json McpServer::handleInitialize(const json& msg)
{
    json id = msg.value("id", json(nullptr));
    const json params = msg.value("params", json::object());
    const auto requested = params.find("protocolVersion");
    std::string_view version = kLegacyVersions.back();

    if(requested != params.end())
    {
        if(!requested->is_string())
            return makeError(id, -32602, "Invalid params: protocolVersion must be a string");
        const auto& clientVersion = requested->get_ref<const std::string&>();
        const auto match = std::find(kLegacyVersions.begin(), kLegacyVersions.end(), clientVersion);
        version = match == kLegacyVersions.end() ? kLegacyVersions.front() : *match;
    }

    m_initializeReceived = true;
    return makeResponse(id, {{"protocolVersion", version}, {"capabilities", kCapabilities},
                             {"serverInfo", kServerInfo}});
}

json McpServer::handleModernRequest(const json& msg, const std::string& method,
                                    const json& id, const json& meta)
{
    if(!meta.contains(kVersionKey) || !meta[kVersionKey].is_string() ||
       !meta.contains(kCapabilitiesKey) || !meta[kCapabilitiesKey].is_object())
        return makeError(id, -32602, "Invalid params: _meta requires protocolVersion and clientCapabilities");

    if(meta[kVersionKey] != kModernVersion)
    {
        auto response = makeError(id, -32022, "Unsupported protocol version");
        response["error"]["data"] = {{"supported", json::array({kModernVersion})},
                                     {"requested", meta[kVersionKey]}};
        return response;
    }

    json response;
    if(method == "server/discover")
        response = makeResponse(id, {{"supportedVersions", json::array({kModernVersion})},
                                     {"capabilities", kCapabilities}});
    else if(method == "tools/list")
        response = handleToolsList(msg);
    else if(method == "tools/call")
        response = handleToolsCall(msg);
    else
        return makeError(id, -32601, "Method not found: " + method);

    if(response.contains("result"))
    {
        auto& result = response["result"];
        result["resultType"] = "complete";
        result["_meta"][kServerInfoKey] = kServerInfo;
        if(method != "tools/call")
        {
            result["ttlMs"] = 0;
            result["cacheScope"] = "private";
        }
    }
    return response;
}

json McpServer::handleToolsList(const json& msg)
{
    json id = msg.value("id", json(nullptr));
    json result;
    result["tools"] = m_registry->getToolDefinitions();
    return makeResponse(id, result);
}

json McpServer::handleToolsCall(const json& msg)
{
    json id = msg.value("id", json(nullptr));
    json params = msg.value("params", json::object());

    const auto name = params.find("name");
    json arguments = params.value("arguments", json::object());

    if(name == params.end() || !name->is_string() || name->get_ref<const std::string&>().empty())
        return makeError(id, -32602, "Invalid params: expected a tool name");
    if(!arguments.is_object())
        return makeError(id, -32602, "Invalid params: tool arguments must be an object");

    try
    {
        ToolContext ctx{*m_session, *m_diffSession};
        json rawResult = m_registry->callTool(name->get_ref<const std::string&>(), ctx, arguments);
        return makeResponse(id, makeToolResult(rawResult));
    }
    catch(const InvalidParamsError& e)
    {
        // Protocol-level error: unknown tool, missing required, type mismatch, bad enum
        return makeError(id, -32602, std::string("Invalid params: ") + e.what());
    }
    catch(const core::CoreError& e)
    {
        // Core-level error: no capture open, invalid event id, etc.
        return makeResponse(id, makeToolResult(std::string(e.what()), true));
    }
    catch(const std::exception& e)
    {
        // Tool-level error: renderdoc API failure, etc.
        return makeResponse(id, makeToolResult(std::string(e.what()), true));
    }
}

} // namespace renderdoc::mcp
