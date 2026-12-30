// worker tile job 시험 접점(Docs/Design/Navigation 4.10절 NV4b).
#include <Navigation/NavTileJobTestHooks.h>

namespace rocks::navigation {

namespace {

const NavTileJobTestHooks* tileJobTestHooks = nullptr;

} // namespace

void SetTileJobHooksForTesting(const NavTileJobTestHooks* hooks) noexcept {
    tileJobTestHooks = hooks;
}

const NavTileJobTestHooks* TileJobHooksForTesting() noexcept {
    return tileJobTestHooks;
}

} // namespace rocks::navigation
