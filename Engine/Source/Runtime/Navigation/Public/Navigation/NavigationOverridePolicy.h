#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 올라온 내비게이션 설정 덮어쓰기를 지금 설정에 어떻게 적용할지다(Docs/Design/Navigation 12.7.3절 —
// UE ENavSystemOverridePolicy). World에 navigation이 없으면 어느 정책이든 덮는 설정을 그대로 쓴다.
ROCKS_ENUM()
enum class NavigationOverridePolicy : uint8 {
    // 덮는 설정으로 바꾼다.
    Override,
    // 덮는 설정의 agent를 더 켠다. 기본 agent는 없을 때만 채우고 갱신 방식은 그대로 둔다.
    Append,
    // 지금 설정을 그대로 둔다.
    Skip
};

} // namespace rocks
