#include "ApplyLightingData.h"

#include "FindLevelByAsset.h"

#include <Core/Diagnostics/Log.h>
#include <World/World.h>

namespace rocks::bake_session {

namespace ApplyLightingData_cpp {

namespace {

constexpr LogCategory LogIgnisSession{"Ignis"};

} // namespace

} // namespace ApplyLightingData_cpp

bool ApplyLightingData(World& world, AssetId level, AssetId data) noexcept {
    using namespace ApplyLightingData_cpp;
    const ObjectHandle handle = FindLevelByAsset(world, level);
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
