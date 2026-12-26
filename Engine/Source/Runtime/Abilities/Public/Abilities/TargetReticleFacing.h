#pragma once

#include <Base/InitializerList.h>
#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 가늠쇠가 보는 쪽이다(Docs/Design/Abilities 7.4절).
ROCKS_ENUM(ScriptType)
enum class TargetReticleFacing : uint8 {
    // 돌리지 않는다.
    World,
    // 시작점을 보되 눕지 않는다.
    SourceLevel,
    // 시작점을 본다.
    Source,
};

} // namespace rocks
