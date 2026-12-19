#pragma once

#include "core/types.h"

#include <filesystem>
#include <functional>

struct ITargetControl;

namespace renderdoc::core::detail {

// The connector transfers ownership of the target control to this call.
CaptureResult waitForCapture(uint32_t rootIdent, const CaptureRequest& request,
                             const std::filesystem::path& readyFile,
                             const std::function<ITargetControl*(uint32_t)>& connect);

} // namespace renderdoc::core::detail
