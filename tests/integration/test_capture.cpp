#include <gtest/gtest.h>
#include "core/capture.h"
#include "core/errors.h"
#include "core/info.h"
#include "core/session.h"

#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>

using namespace renderdoc::core;

namespace fs = std::filesystem;

// Only this smoke test needs an external graphics application.
TEST(CaptureFrameTest, CaptureAndOpen) {
#ifdef _WIN32
    const auto* exe = _wgetenv(L"RENDERDOC_TEST_EXE");
#else
    const auto* exe = std::getenv("RENDERDOC_TEST_EXE");
#endif
    if (!exe || !fs::is_regular_file(exe))
        GTEST_SKIP() << "Set RENDERDOC_TEST_EXE to a graphics app for capture tests";

    Session session;
    CaptureRequest req;
    req.exePath = fs::path(exe).u8string();
    req.delayFrames = 5; // low delay for test speed

    CaptureResult result = captureFrame(session, req);

    EXPECT_FALSE(result.capturePath.empty());
    EXPECT_TRUE(fs::exists(fs::u8path(result.capturePath)));
    EXPECT_GT(result.pid, 0u);

    // Session should be open with valid capture
    EXPECT_TRUE(session.isOpen());

    CaptureInfo info = getCaptureInfo(session);
    EXPECT_GT(info.totalEvents, 0u);

    // Cleanup
    session.close();
    fs::remove(fs::u8path(result.capturePath));
}

TEST(CaptureFrameTest, InvalidExePath) {
    Session session;
    CaptureRequest req;
    req.exePath = "C:/nonexistent/app.exe";

    EXPECT_THROW(captureFrame(session, req), CoreError);
}

TEST(CaptureFrameTest, RejectsOutputOverlappingSignalBeforeLaunch) {
    Session session;
    CaptureRequest req;
    req.exePath = fs::absolute(fs::path(__FILE__)).u8string();
    req.workingDir = fs::temp_directory_path().u8string();
    req.readyFile = "./scene.ready";
    req.outputPath = (fs::temp_directory_path() / "scene.ready").u8string();
    try {
        captureFrame(session, req);
        ADD_FAILURE() << "Expected conflicting output and signal paths to be rejected";
    } catch (const CoreError& e) {
        EXPECT_EQ(e.code(), CoreError::Code::InvalidPath);
        EXPECT_NE(std::string(e.what()).find("must be different"), std::string::npos);
    }
}

TEST(CaptureFrameTest, RejectsStaleRelativeSignalBeforeLaunchingFromUnicodePath) {
    const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    auto dir = fs::temp_directory_path() / fs::u8path(u8"\u6e32\u67d3 " + std::to_string(stamp));
    ASSERT_TRUE(fs::create_directory(dir));
    const auto file = dir / fs::u8path(u8"\u7a0b\u5e8f.exe");
    std::ofstream(file) << "placeholder";
    Session session;
    CaptureRequest req;
    req.exePath = file.u8string();
    req.readyFile = file.filename().u8string();
    try {
        captureFrame(session, req);
        ADD_FAILURE() << "Expected an error for a stale signal";
    } catch (const CoreError& e) {
        EXPECT_EQ(e.code(), CoreError::Code::InvalidPath);
        EXPECT_NE(std::string(e.what()).find(file.u8string()), std::string::npos);
    }
    fs::remove(file);
    fs::remove(dir);
}
