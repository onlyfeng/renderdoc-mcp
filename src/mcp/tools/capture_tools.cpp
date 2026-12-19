#include "mcp/tools/tools.h"
#include "mcp/tool_registry.h"
#include "mcp/serialization.h"
#include "core/capture.h"
#include "core/info.h"
#include "core/session.h"

namespace renderdoc::mcp::tools {

void registerCaptureTools(ToolRegistry& registry) {
    registry.registerTool({
        "capture_frame",
        "Launch an application and follow its RenderDoc children. Capture one frame "
        "from a supported, presenting target, optionally after a scene-ready signal. "
        "Open it and return capture info, path, pid, targetName and frameNumber.",
        {{"type", "object"},
         {"properties",
          {{"exePath", {{"type", "string"}, {"minLength", 1},
                        {"description", "Absolute path to the target executable"}}},
           {"workingDir", {{"type", "string"},
                           {"description", "Working directory for the target. "
                                           "Defaults to exePath's parent directory"}}},
           {"cmdLine", {{"type", "string"},
                        {"description", "Command line arguments for the target"}}},
           {"targetName", {{"type", "string"}, {"minLength", 1},
                           {"description", "Optional RenderDoc target name for apps with several "
                                           "renderers. Defaults to the first eligible target."}}},
           {"readyFile", {{"type", "string"}, {"minLength", 1},
                          {"description", "Wait for a new regular file. Must be absent before "
                                          "launch. Relative paths resolve against workingDir."}}},
           {"readyTimeoutMs", {{"type", "integer"}, {"minimum", 1}, {"maximum", UINT32_MAX},
                               {"description", "Deadline in milliseconds for target, file and "
                                               "delay before triggering. Default: 120000."}}},
           {"delayFrames", {{"type", "integer"}, {"minimum", 0}, {"maximum", UINT32_MAX},
                            {"description", "Approximate delay after readiness (16 ms per frame). "
                                            "Default: 0 with readyFile, otherwise 100."}}},
           {"outputPath", {{"type", "string"},
                           {"description", "Path for the .rdc file. Default: auto-generated "
                                           "in temp directory"}}}}},
         {"required", {"exePath"}}},
        [](mcp::ToolContext& ctx, const nlohmann::json& args) -> nlohmann::json {
            auto& session = ctx.session;
            core::CaptureRequest req;
            req.exePath = args.at("exePath").get<std::string>();
            req.workingDir = args.value("workingDir", "");
            req.cmdLine = args.value("cmdLine", "");
            req.outputPath = args.value("outputPath", "");
            req.targetName = args.value("targetName", "");
            req.readyFile = args.value("readyFile", "");
            req.readyTimeoutMs = args.value("readyTimeoutMs", req.readyTimeoutMs);
            req.delayFrames = args.value("delayFrames", req.readyFile.empty() ? 100u : 0u);

            auto result = core::captureFrame(session, req);

            auto info = core::getCaptureInfo(session);
            auto j = to_json(info);
            j["path"] = result.capturePath;
            j["pid"] = result.pid;
            j["targetName"] = result.targetName;
            j["frameNumber"] = result.frameNumber;
            return j;
        }
    });
}

} // namespace renderdoc::mcp::tools
