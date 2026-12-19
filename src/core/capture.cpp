#include "core/capture.h"
#include "core/capture_control.h"
#include "core/errors.h"
#include "core/session.h"

#include <renderdoc_replay.h>

#include <chrono>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <string>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#elif defined(__APPLE__)
#include <mach-o/dyld.h>
#elif defined(__linux__)
#include <limits.h>
#include <unistd.h>
#endif

namespace renderdoc::core {

namespace fs = std::filesystem;

namespace {

fs::path generateOutputPath(const fs::path& exePath) {
    auto tempDir = fs::temp_directory_path() / "renderdoc-mcp";

    auto exeName = exePath.stem().u8string();

    auto now = std::chrono::system_clock::now();
    auto timeT = std::chrono::system_clock::to_time_t(now);
    std::tm tm{};
#ifdef _WIN32
    localtime_s(&tm, &timeT);
#else
    localtime_r(&timeT, &tm);
#endif

    char buf[32];
    std::strftime(buf, sizeof(buf), "%Y%m%d_%H%M%S", &tm);

    return tempDir / fs::u8path(exeName + "_" + buf + ".rdc");
}

CaptureOptions makeDefaultOptions() {
    CaptureOptions opts;
    memset(&opts, 0, sizeof(opts));
    opts.allowVSync = true;
    opts.allowFullscreen = true;
    opts.apiValidation = false;
    opts.captureCallstacks = false;
    opts.captureCallstacksOnlyActions = false;
    opts.delayForDebugger = 0;
    opts.verifyBufferAccess = false;
    opts.hookIntoChildren = true;
    opts.refAllResources = true;
    opts.captureAllCmdLists = false;
    opts.debugOutputMute = true;
    opts.softMemoryLimit = 0;
    return opts;
}

fs::path currentExecutablePath() {
#ifdef _WIN32
    std::wstring buffer(MAX_PATH, L'\0');

    while (true) {
        DWORD length = GetModuleFileNameW(nullptr, buffer.data(),
                                          static_cast<DWORD>(buffer.size()));
        if (length == 0)
            throw CoreError(CoreError::Code::InternalError,
                            "Failed to locate the renderdoc-mcp executable");

        if (length < buffer.size() - 1) {
            buffer.resize(length);
            return fs::path(buffer);
        }

        buffer.resize(buffer.size() * 2);
    }
#elif defined(__APPLE__)
    uint32_t size = 0;
    _NSGetExecutablePath(nullptr, &size);
    std::string buffer(size, '\0');
    if (_NSGetExecutablePath(buffer.data(), &size) != 0)
        throw CoreError(CoreError::Code::InternalError,
                        "Failed to locate the renderdoc-mcp executable");
    return fs::weakly_canonical(fs::path(buffer.c_str()));
#elif defined(__linux__)
    std::vector<char> buffer(PATH_MAX);
    while (true) {
        ssize_t length = readlink("/proc/self/exe", buffer.data(), buffer.size());
        if (length < 0)
            throw CoreError(CoreError::Code::InternalError,
                            "Failed to locate the renderdoc-mcp executable");

        if (static_cast<size_t>(length) < buffer.size())
            return fs::path(std::string(buffer.data(), static_cast<size_t>(length)));

        buffer.resize(buffer.size() * 2);
    }
#else
    return fs::current_path();
#endif
}

fs::path renderDocRuntimeDir() {
    return currentExecutablePath().parent_path();
}

} // anonymous namespace

CaptureResult captureFrame(Session& session, const CaptureRequest& req) {
    for (const auto* arg : {&req.exePath, &req.workingDir, &req.cmdLine,
                            &req.outputPath, &req.readyFile, &req.targetName}) {
        if (arg->find('\0') != std::string::npos)
            throw CoreError(CoreError::Code::InvalidPath, "Capture arguments cannot contain NUL");
    }
    if (uint64_t(req.delayFrames) * 16 >= req.readyTimeoutMs)
        throw CoreError(CoreError::Code::InternalError,
                        "readyTimeoutMs must exceed the requested delay (16 ms per frame)");

    // JSON and RenderDoc use UTF-8. Keep native paths at the filesystem boundary.
    const auto exe = fs::absolute(fs::u8path(req.exePath));
    if (!fs::is_regular_file(exe))
        throw CoreError(CoreError::Code::FileNotFound,
                        "Target executable not found: " + req.exePath);

    const auto workingDir = req.workingDir.empty() ? exe.parent_path()
                                                  : fs::absolute(fs::u8path(req.workingDir));
    if (!fs::is_directory(workingDir))
        throw CoreError(CoreError::Code::InvalidPath,
                        "Working directory not found: " + workingDir.u8string());

    const auto output = req.outputPath.empty() ? generateOutputPath(exe)
                                               : fs::absolute(fs::u8path(req.outputPath));
    if (output.filename().empty() || fs::is_directory(output) ||
        (fs::exists(output) && fs::equivalent(output, exe)))
        throw CoreError(CoreError::Code::InvalidPath, "Invalid output path: " + output.u8string());

    fs::path readyFile;
    if (!req.readyFile.empty()) {
        readyFile = workingDir / fs::u8path(req.readyFile);
        if (readyFile.lexically_normal() == output.lexically_normal())
            throw CoreError(CoreError::Code::InvalidPath,
                            "Ready file and capture output must be different");
        if (fs::exists(readyFile))
            throw CoreError(CoreError::Code::InvalidPath,
                            "Ready file already exists, use a fresh path: " + readyFile.u8string());
    }
    fs::create_directories(output.parent_path());
    auto captureTemplate = output;
    if (captureTemplate.extension() == ".rdc")
        captureTemplate.replace_extension();

    auto opts = makeDefaultOptions();
    session.ensureReplayInitialized();

    rdcarray<EnvironmentModification> envMods;
    EnvironmentModification enableVk;
    enableVk.mod = EnvMod::Set;
    enableVk.sep = EnvSep::NoSep;
    enableVk.name = "ENABLE_VULKAN_RENDERDOC_CAPTURE";
    enableVk.value = "1";
    envMods.push_back(enableVk);

    EnvironmentModification implicitLayerPath;
    implicitLayerPath.mod = EnvMod::Set;
    implicitLayerPath.sep = EnvSep::NoSep;
    implicitLayerPath.name = "VK_IMPLICIT_LAYER_PATH";
    const std::string runtimeDir = renderDocRuntimeDir().u8string();
    implicitLayerPath.value = runtimeDir.c_str();
    envMods.push_back(implicitLayerPath);

    ExecuteResult execResult = RENDERDOC_ExecuteAndInject(
        rdcstr(exe.u8string().c_str()),
        rdcstr(workingDir.u8string().c_str()),
        rdcstr(req.cmdLine.c_str()),
        envMods,
        rdcstr(captureTemplate.u8string().c_str()),
        opts,
        false
    );

    if (execResult.result.code != ResultCode::Succeeded)
        throw CoreError(CoreError::Code::InternalError,
                        "Failed to launch and inject: " +
                        std::string(execResult.result.Message().c_str()));

    auto result = detail::waitForCapture(execResult.ident, req, readyFile, [](uint32_t ident) {
        return RENDERDOC_CreateTargetControl(rdcstr(), ident, rdcstr("renderdoc-mcp"), false);
    });

    // A directory search can pick up another launch's capture, even after a timeout.
    const auto source = fs::u8path(result.capturePath);
    if (!fs::is_regular_file(source))
        throw CoreError(CoreError::Code::FileNotFound,
                        "Reported capture file not found: " + result.capturePath);
    // The application may have created the output while we were waiting, e.g.
    // through a different spelling of the same signal path on Windows.
    if (fs::exists(output) && (fs::equivalent(output, exe) ||
        (!readyFile.empty() && fs::exists(readyFile) && fs::equivalent(output, readyFile))))
        throw CoreError(CoreError::Code::InvalidPath, "Invalid output path: " + output.u8string());
    if (!fs::exists(output) || !fs::equivalent(source, output))
        fs::copy_file(source, output, fs::copy_options::overwrite_existing);

    result.capturePath = output.u8string();
    session.open(result.capturePath);
    return result;
}

} // namespace renderdoc::core
