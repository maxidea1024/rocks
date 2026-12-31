#include "FindLevelByAsset.h"

#include <Base/Guid.h>
#include <World/World.h>

namespace rocks::bake_session {

ObjectHandle FindLevelByAsset(World& world, AssetId level) noexcept {
    ObjectHandle found{};
    world.ForEachLevel([&](ObjectHandle candidate) noexcept {
        auto asset = world.GetLevelAsset(candidate);
        auto instance = world.GetLevelInstanceGuid(candidate);
        if (asset && instance && asset.Value() == level && instance.Value() == Guid{}) {
            found = candidate;
        }
    });
    return found;
}

} // namespace rocks::bake_session
