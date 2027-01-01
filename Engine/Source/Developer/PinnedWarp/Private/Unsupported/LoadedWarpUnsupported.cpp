#include <PinnedWarp/PinnedWarp.h>

// WARP는 Windows에만 있다.
namespace rocks::warp {

bool QueryLoadedWarp(LoadedWarp& loaded) noexcept {
    loaded = {};
    return false;
}

} // namespace rocks::warp
