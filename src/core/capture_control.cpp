#include "core/capture_control.h"
#include "core/errors.h"

#include <renderdoc_replay.h>

#include <chrono>
#include <ctime>
#include <list>
#include <memory>
#include <set>
#include <thread>

namespace renderdoc::core::detail {

namespace {
using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;
using Message = TargetControlMessageType;

struct Shutdown {
    void operator()(ITargetControl* control) const { control->Shutdown(); }
};

struct Target {
    uint32_t ident;
    uint32_t expectedPid;
    std::unique_ptr<ITargetControl, Shutdown> control;
    std::chrono::milliseconds retryDelay = 50ms;
    Clock::time_point retryAt{};
    std::string name;
    std::set<std::string> presenting;
    std::optional<Clock::time_point> readySince;

    Target(uint32_t id, uint32_t pid) : ident(id), expectedPid(pid) {}
};

// TargetControl sanitises the reported executable name (one '_' per non-basic byte).
std::string targetKey(std::string name) {
    for (char& c : name) {
#ifdef _WIN32
        if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
#endif
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
              (c >= '0' && c <= '9') || c == '.' || c == ' '))
            c = '_';
    }
#ifdef _WIN32
    if (name.size() > 4 && name.compare(name.size() - 4, 4, ".exe") == 0)
        name.resize(name.size() - 4);
#endif
    return name;
}

CaptureResult trigger(Target& target) {
    auto& control = *target.control;
    const auto pid = control.GetPID();
    const auto label = target.name + " (PID " + std::to_string(pid) + ")";
    const auto requestedAt = static_cast<uint64_t>(std::time(nullptr));
    control.TriggerCapture(1);

    const auto deadline = Clock::now() + 60s;
    while (Clock::now() < deadline && control.Connected()) {
        auto msg = control.ReceiveMessage(nullptr);
        if (msg.type == Message::Disconnected || msg.type == Message::Busy)
            break;
        if (msg.type == Message::NewCapture) {
            // A delayed notification can follow a keepalive. RenderDoc reports
            // the creation time in whole Unix seconds when available.
            if (msg.newCapture.timestamp && msg.newCapture.timestamp < requestedAt)
                continue;
            if (msg.newCapture.path.empty())
                throw CoreError(CoreError::Code::FileNotFound,
                                "No local capture path reported by " + label);
            return {msg.newCapture.path.c_str(), pid, target.name, msg.newCapture.frameNumber};
        }
        if (msg.type == Message::Noop)
            std::this_thread::sleep_for(10ms);
    }
    throw CoreError(CoreError::Code::InternalError,
                    (Clock::now() >= deadline ? "Capture timed out on " :
                                                "Disconnected after capture request to ") + label);
}
} // namespace

CaptureResult waitForCapture(uint32_t rootIdent, const CaptureRequest& req,
                             const std::filesystem::path& readyFile,
                             const std::function<ITargetControl*(uint32_t)>& connect) {
    if (!rootIdent)
        throw CoreError(CoreError::Code::TargetNotFound, "Launch returned no target control ID");

    const auto deadline = Clock::now() + std::chrono::milliseconds(req.readyTimeoutMs);
    const auto delay = std::chrono::milliseconds(uint64_t(req.delayFrames) * 16);
    const auto wanted = targetKey(req.targetName);
    std::list<Target> targets;
    targets.emplace_back(rootIdent, 0);
    std::set<std::pair<uint32_t, uint32_t>> seen;
    std::string diagnostic;

    // Only follow the launch ID and explicit NewChild reports. Keep pumping the
    // launcher and intermediate processes even if they never use a graphics API.
    while (!targets.empty() && Clock::now() < deadline) {
        for (auto it = targets.begin(); it != targets.end() && Clock::now() < deadline;) {
            auto current = it++;
            auto& target = *current;
            auto& ctrl = target.control;
            if (!ctrl) {
                if (Clock::now() < target.retryAt)
                    continue;
                ctrl.reset(connect(target.ident));
                if (!ctrl) {
                    // The control ID may be announced before the connection is
                    // ready. Back off per target without delaying its siblings.
                    target.retryAt = Clock::now() + target.retryDelay;
                    if (target.retryDelay < 800ms)
                        target.retryDelay *= 2;
                    continue;
                }
                if (!ctrl->GetBusyClient().empty()) {
                    diagnostic = "Target busy: " + std::string(ctrl->GetTarget().c_str());
                    targets.erase(current);
                    continue;
                }
                if (target.expectedPid && ctrl->GetPID() != target.expectedPid) {
                    diagnostic = "Child PID mismatch for target " + std::to_string(target.ident);
                    targets.erase(current);
                    continue;
                }
                target.name = ctrl->GetTarget().c_str();
            }

            auto msg = ctrl->ReceiveMessage(nullptr);
            if (!ctrl->Connected() || msg.type == Message::Disconnected || msg.type == Message::Busy) {
                diagnostic = target.name + " disconnected before readiness";
                targets.erase(current);
                continue;
            }
            if (msg.type == Message::NewChild) {
                const auto& child = msg.newChild;
                if (child.ident && child.processId && child.ident != target.ident &&
                    seen.emplace(child.ident, child.processId).second)
                    targets.emplace_back(child.ident, child.processId);
            }
            if (msg.type == Message::RegisterAPI) {
                const auto& api = msg.apiUse;
                if (api.supported && api.presenting)
                    target.presenting.insert(api.name.c_str());
                else
                    target.presenting.erase(api.name.c_str());
            }

            if (target.presenting.empty() || (!wanted.empty() && targetKey(target.name) != wanted) ||
                (!readyFile.empty() && !std::filesystem::is_regular_file(readyFile))) {
                target.readySince.reset();
                continue;
            }
            const auto now = Clock::now();
            if (!target.readySince)
                target.readySince = now;
            // Process pending announcements (including older NewCapture messages)
            // before triggering on an idle poll or keepalive.
            if (msg.type == Message::Noop && now < deadline && now - *target.readySince >= delay)
                return trigger(target);
        }
        if (!targets.empty())
            std::this_thread::sleep_for(10ms);
    }

    std::string reason = targets.empty() ? "No live RenderDoc targets" : "Readiness timed out";
    reason += " waiting for a supported presenting API";
    if (!wanted.empty()) reason += " on " + req.targetName;
    if (!readyFile.empty() && !std::filesystem::is_regular_file(readyFile))
        reason += " and ready file " + readyFile.u8string();
    for (const auto& target : targets) {
        if (!target.control) {
            reason += ". Could not connect to target " + std::to_string(target.ident);
            break;
        }
    }
    if (!diagnostic.empty()) reason += ". " + diagnostic;
    throw CoreError(CoreError::Code::TargetNotFound, reason);
}

} // namespace renderdoc::core::detail
