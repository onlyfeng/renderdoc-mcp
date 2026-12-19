#include "core/capture_control.h"
#include "core/errors.h"

#include <gtest/gtest.h>
#include <renderdoc_replay.h>

#include <chrono>
#include <deque>
#include <fstream>
#include <map>

namespace {
using namespace renderdoc::core;
using Kind = TargetControlMessageType;
namespace fs = std::filesystem;

TargetControlMessage message(Kind type) {
    TargetControlMessage msg;
    msg.type = type;
    return msg;
}

TargetControlMessage api(bool presenting, bool supported, const char* name = "D3D12") {
    auto msg = message(Kind::RegisterAPI);
    msg.apiUse.name = name;
    msg.apiUse.presenting = presenting;
    msg.apiUse.supported = supported;
    return msg;
}

TargetControlMessage child(uint32_t id, uint32_t pid) {
    auto msg = message(Kind::NewChild);
    msg.newChild.ident = id;
    msg.newChild.processId = pid;
    return msg;
}

// Use the real RenderDoc message types without launching a process or requiring a GPU.
struct FakeTarget : ITargetControl {
    FakeTarget(uint32_t pid, const char* name) : pid(pid), name(name) {}
    uint32_t pid;
    const char* name;
    unsigned triggers = 0, shutdowns = 0;
    bool busy = false;
    std::deque<TargetControlMessage> messages;
    std::function<void()> onPoll;
    std::function<void()> onTrigger;
    TargetControlMessage reply = message(Kind::NewCapture);

    void Shutdown() override { ++shutdowns; }
    bool Connected() override { return !shutdowns; }
    rdcstr GetTarget() override { return name; }
    uint32_t GetPID() override { return pid; }
    rdcstr GetBusyClient() override { return busy ? "another-client" : ""; }
    rdcstr GetAPI() override { return "D3D12"; } // insufficient on its own
    void TriggerCapture(uint32_t count) override {
        EXPECT_EQ(count, 1u);
        EXPECT_TRUE(messages.empty());
        ++triggers;
        if (onTrigger) onTrigger();
        reply.newCapture.path = u8"\u573a\u666f.rdc";
        reply.newCapture.frameNumber = 42;
        messages.push_back(reply);
    }
    TargetControlMessage ReceiveMessage(RENDERDOC_ProgressCallback) override {
        if (onPoll) onPoll();
        if (messages.empty()) return message(Kind::Noop);
        auto msg = messages.front();
        messages.pop_front();
        return msg;
    }
    void QueueCapture(uint32_t, uint32_t) override { ADD_FAILURE(); }
    void CopyCapture(uint32_t, const rdcstr&) override { ADD_FAILURE(); }
    void DeleteCapture(uint32_t) override { ADD_FAILURE(); }
    void CycleActiveWindow() override { ADD_FAILURE(); }
};

class CaptureControl : public ::testing::Test {
protected:
    CaptureRequest req;
    FakeTarget root{10, "launcher"}, middle{20, "splash"}, renderer{30, "view_app"};
    std::vector<uint32_t> connections;
    std::map<uint32_t, unsigned> unavailable;
    CaptureControl() {
        req.delayFrames = 0;
        req.readyTimeoutMs = 2000;
    }
    CaptureResult capture(const fs::path& signal = {}) {
        return renderdoc::core::detail::waitForCapture(1, req, signal,
            [&](uint32_t id) -> ITargetControl* {
                connections.push_back(id);
                if (unavailable[id]) {
                    --unavailable[id];
                    return nullptr;
                }
                if (id == 1) return &root;
                if (id == 7) return &middle;
                if (id == 20) return &renderer;
                ADD_FAILURE() << "Unannounced connection " << id;
                return nullptr;
            });
    }
};

TEST_F(CaptureControl, FollowsNestedChildrenAndSurvivesLauncherExit) {
    root.messages = {child(7, 20), message(Kind::Disconnected)};
    middle.messages = {child(20, 30), child(20, 30), message(Kind::Disconnected)};
    renderer.messages = {api(false, true), message(Kind::Noop), api(true, true)};
    auto result = capture();
    EXPECT_EQ(connections, (std::vector<uint32_t>{1, 7, 20}));
    EXPECT_EQ(result.pid, 30u);
    EXPECT_EQ(result.targetName, "view_app");
    EXPECT_EQ(result.frameNumber, 42u);
    EXPECT_EQ(result.capturePath, u8"\u573a\u666f.rdc");
    EXPECT_EQ(root.triggers + middle.triggers, 0u);
    EXPECT_EQ(renderer.triggers, 1u);
    EXPECT_EQ(root.shutdowns + middle.shutdowns + renderer.shutdowns, 3u);
}

TEST_F(CaptureControl, RetriesUnavailableLauncherAndChildUntilReady) {
    req.readyTimeoutMs = 5000;
    unavailable = {{1, 3}, {20, 3}};
    root.messages = {child(20, 30), message(Kind::Disconnected)};
    renderer.messages = {api(true, true)};
    EXPECT_EQ(capture().pid, 30u);
    EXPECT_EQ(connections, (std::vector<uint32_t>{1, 1, 1, 1, 20, 20, 20, 20}));
    EXPECT_EQ(renderer.triggers, 1u);
}

TEST_F(CaptureControl, DoesNotBlockOtherTargetsWhileRetrying) {
    unavailable[7] = 100;
    root.messages = {child(7, 20), child(20, 30)};
    renderer.messages = {api(true, true)};
    EXPECT_EQ(capture().pid, 30u);
    EXPECT_EQ(middle.triggers, 0u);
}

TEST_F(CaptureControl, StopsRetryingAtDeadline) {
    req.readyTimeoutMs = 200;
    unavailable[1] = 100;
    try {
        capture();
        ADD_FAILURE() << "Expected readiness timeout";
    } catch (const CoreError& e) {
        EXPECT_NE(std::string(e.what()).find("timed out"), std::string::npos);
    }
    EXPECT_EQ(root.triggers, 0u);
}

TEST_F(CaptureControl, FiltersPresentingLauncherAndDrainsPriorCapture) {
    req.targetName = "view-app";
    root.messages = {api(true, true), child(20, 30)};
    renderer.messages = {api(true, true), api(false, true, "D3D11"), message(Kind::NewCapture)};
    EXPECT_EQ(capture().pid, 30u);
    EXPECT_EQ(root.triggers, 0u);
    EXPECT_EQ(renderer.triggers, 1u);
}

TEST_F(CaptureControl, IgnoresLateNotificationForAnEarlierCapture) {
    root.messages = {api(true, true)};
    root.onTrigger = [&] {
        auto old = message(Kind::NewCapture);
        old.newCapture.path = "old.rdc";
        old.newCapture.timestamp = 1;
        root.messages.push_back(old);
    };
    EXPECT_EQ(capture().frameNumber, 42u);
    EXPECT_EQ(root.triggers, 1u);
}

TEST_F(CaptureControl, RejectsReusedChildIdAndBusyTarget) {
    root.messages = {child(7, 20), child(20, 31), message(Kind::Disconnected)};
    middle.busy = true;
    middle.messages = renderer.messages = {api(true, true)};
    EXPECT_THROW(capture(), CoreError);
    EXPECT_EQ(connections, (std::vector<uint32_t>{1, 7, 20}));
    EXPECT_EQ(root.triggers + middle.triggers + renderer.triggers, 0u);
    EXPECT_EQ(root.shutdowns + middle.shutdowns + renderer.shutdowns, 3u);
}

TEST_F(CaptureControl, RequiresCurrentPresentationAndSupportForTheSameApi) {
    root.messages = {api(true, true), api(false, true), api(true, false, "D3D11"),
                     message(Kind::Noop), message(Kind::Disconnected)};
    EXPECT_THROW(capture(), CoreError);
    EXPECT_EQ(root.triggers, 0u);
    EXPECT_EQ(root.shutdowns, 1u);
}

TEST_F(CaptureControl, WaitsForFileAndKeepsPumping) {
    const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    const auto file = fs::temp_directory_path() / fs::u8path(u8"\u573a\u666f-" + std::to_string(stamp));
    ASSERT_FALSE(fs::exists(file));
    root.messages = {api(true, true)};
    int polls = 0;
    root.onPoll = [&] {
        if (++polls == 4) {
            EXPECT_EQ(root.triggers, 0u);
            std::ofstream(file) << "ready";
        }
    };
    EXPECT_NO_THROW(capture(file));
    EXPECT_GE(polls, 4);
    EXPECT_EQ(root.triggers, 1u);
    fs::remove(file);
}

TEST_F(CaptureControl, TimesOutWithoutTriggeringOrReturningOldCapture) {
    req.readyTimeoutMs = 50;
    req.targetName = "other";
    root.messages = {api(true, true), message(Kind::NewCapture)};
    EXPECT_THROW(capture(), CoreError);
    EXPECT_EQ(root.triggers, 0u);
    EXPECT_EQ(root.shutdowns, 1u);
}

TEST_F(CaptureControl, DoesNotSwitchTargetsAfterTrigger) {
    root.messages = {child(20, 30), api(true, true)};
    root.reply = message(Kind::Disconnected);
    renderer.messages = {api(true, true)};
    EXPECT_THROW(capture(), CoreError);
    EXPECT_EQ(root.triggers, 1u);
    EXPECT_EQ(renderer.triggers, 0u);
    EXPECT_EQ(renderer.shutdowns, 1u);
}
} // namespace
