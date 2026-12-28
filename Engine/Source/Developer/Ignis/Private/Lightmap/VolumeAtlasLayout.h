#pragma once

#include <Base/Types.h>
#include <Core/Math/IntVector.h>

namespace rocks::bake_publish {

// 색인이 벽돌 자리를 8 bit로 적으므로 atlas의 한 축에 이보다 많이 놓지 않는다.
inline constexpr int32 VolumeAtlasAxisBricks = 256;

// brick번째 벽돌의 자리다. x, y, z 순으로 채운다.
constexpr IntVec3 VolumeAtlasSlot(uint32 brick) noexcept {
    constexpr uint32 Axis = VolumeAtlasAxisBricks;
    return IntVec3(static_cast<int32>(brick % Axis), static_cast<int32>(brick / Axis % Axis),
                   static_cast<int32>(brick / (Axis * Axis)));
}

// 벽돌 count개(1 이상)를 놓는 atlas의 크기다.
constexpr IntVec3 VolumeAtlasBricks(uint32 count) noexcept {
    const IntVec3 last = VolumeAtlasSlot(count - 1);
    return IntVec3(last.y > 0 || last.z > 0 ? VolumeAtlasAxisBricks : last.x + 1,
                   last.z > 0 ? VolumeAtlasAxisBricks : last.y + 1, last.z + 1);
}

} // namespace rocks::bake_publish
