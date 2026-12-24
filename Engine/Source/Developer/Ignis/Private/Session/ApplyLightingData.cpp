#include "ApplyLightingData.h"

#include <Base/Guid.h>
#include <Core/Diagnostics/Log.h>
#include <World/World.h>

namespace rocks::bake_session {

namespace ApplyLightingData_cpp {

namespace {

constexpr LogCategory LogIgnisSession{"Ignis"};

ObjectHandle FindLevel(World& world, AssetId asset) noexcept {
    ObjectHandle found{};
    world.ForEachLevel([&](ObjectHandle level) noexcept {
        auto levelAsset = world.GetLevelAsset(level);
        auto instance = world.GetLevelInstanceGuid(level);
        if (levelAsset && instance && levelAsset.Value() == asset && instance.Value() == Guid{}) {
            found = level;
        }
    });
    return found;
}

} // namespace

} // namespace ApplyLightingData_cpp

bool ApplyLightingData(World& world, AssetId level, AssetId data) noexcept {
    using namespace ApplyLightingData_cpp;
    const ObjectHandle handle = FindLevel(world, level);
    if (handle.IsNull()) {
        return true;
    }

    auto applied = world.SetLevelLightingData(handle, data);
    if (!applied && applied.Error() == ErrorCode::Busy) {
        return false;
    }

    if (!applied && applied.Error() != ErrorCode::Destroyed) {
        Log::Warning(LogIgnisSession,
                     "The baked lighting was saved but could not be shown in the open level: "
                     "{Error}; reopen the level to see it",
                     ErrorCodeName(applied.Error()));
    }

    return true;
}

} // namespace rocks::bake_session
