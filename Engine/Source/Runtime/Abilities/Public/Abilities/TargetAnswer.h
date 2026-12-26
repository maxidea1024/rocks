#pragma once

#include <Base/InitializerList.h>
#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 조준이 어떻게 되었는지다(Docs/Design/Abilities 7.4절).
ROCKS_ENUM(ScriptType)
enum class TargetAnswer : uint8 {
    // 대상을 골랐다. 고른 것이 없는 빈 목록일 수 있다.
    Chosen,
    // 플레이어가 취소했거나, 더 조준할 수 없다.
    Cancelled,
    // 정한 시간이 지났다.
    TimedOut,
};

} // namespace rocks
