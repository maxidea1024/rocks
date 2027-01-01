#include "PinnedWarpDevice.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Text/StringView.h>
#include <Graphics/GraphicsLog.h>

#if SANDBOX_PINNED_WARP
#include <PinnedWarp/PinnedWarp.h>
#endif

using namespace rocks;

namespace sandbox {

#if SANDBOX_PINNED_WARP

namespace {

void ReportLoadedWarp(const warp::LoadedWarp& loaded) noexcept {
    Log::Info(graphics::LogGraphics,
              "WARP {Major}.{Minor}.{Build}.{Revision} is loaded from {Path}", loaded.version[0],
              loaded.version[1], loaded.version[2], loaded.version[3], StringView(loaded.path));
}

} // namespace

bool PreparePinnedWarp() noexcept {
    const warp::PinnedWarpStatus loaded = warp::LoadPinnedWarp();
    warp::LoadedWarp used;
    if (warp::QueryLoadedWarp(used)) {
        ReportLoadedWarp(used);
    }

    if (!loaded) {
        Log::Error(graphics::LogGraphics,
                   "The pinned WARP {Version} cannot be used: {Reason} (native {Native})",
                   StringView(warp::PinnedWarpVersion()),
                   StringView(warp::PinnedWarpMessage(loaded.code)), loaded.file.nativeError);
        return false;
    }

    return true;
}

bool PinnedWarpInUse() noexcept {
    warp::LoadedWarp used;
    if (!warp::QueryLoadedWarp(used)) {
        return false;
    }

    if (warp::IsPinnedWarp(used)) {
        return true;
    }

    ReportLoadedWarp(used);
    Log::Error(graphics::LogGraphics,
               "{Count} copies of WARP are loaded; only the pinned WARP {Version} is expected",
               used.count, StringView(warp::PinnedWarpVersion()));
    return false;
}

#else

bool PreparePinnedWarp() noexcept {
    Log::Info(graphics::LogGraphics,
              "This build has no pinned WARP; a WARP device uses the version of Windows");
    return true;
}

bool PinnedWarpInUse() noexcept {
    return true;
}

#endif

} // namespace sandbox
