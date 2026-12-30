#pragma once

#include <Base/Types.h>

namespace rocks {

// step의 lodLimit이 음수면 LOD와 상관없이 돈다(Docs/Design/PoseRetarget 2.7절).
inline constexpr int32 EveryRetargetLod = -1;

// 메시의 lod가 limit보다 커서 step이 쉬는지다.
constexpr bool IsPastLodLimit(uint32 lod, int32 limit) noexcept {
    return limit >= 0 && lod > static_cast<uint32>(limit);
}

} // namespace rocks
