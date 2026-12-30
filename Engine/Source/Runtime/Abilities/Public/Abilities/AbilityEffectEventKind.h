#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 효과에 일어난 일이다(Docs/Design/Abilities 4.7절).
ROCKS_ENUM(ScriptType)
enum class AbilityEffectEventKind : uint8 {
    // 이 컴포넌트에 붙거나 쌓였다. 즉시 효과면 실행이 끝났다.
    Applied,
    // 이 컴포넌트가 원본인 효과가 어딘가에 적용되었다. 자기에게 건 것도 온다.
    AppliedToTarget,
    // 이 컴포넌트가 원본인 주기 효과가 대상에서 실행되었다. 원본만 받는다.
    ExecutedOnTarget,
    // 즉시 효과나 주기 효과가 한 번 실행되었다.
    Executed,
    StacksChanged,
    // 시작이나 기간이 바뀌었다.
    TimeChanged,
    // 기간이 끝났지만 stackExpiration 때문에 남았다. 쌓인 수와 시간은 이미 바뀌었다.
    DurationEnded,
    // 억제되었거나 풀렸다.
    InhibitionChanged,
    // 붙어 있는 효과의 면역이 다른 적용을 막았다. effect는 막은 효과의 것이고 나머지는 막힌 적용의
    // 값이다.
    Blocked,
    Removed,
    // 저장한 상태에서 다시 붙었다(10.3절). Applied 대신 온다.
    Restored,
};

} // namespace rocks
