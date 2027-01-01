#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// primitive의 무엇이 달라졌을 때 가상 그림자를 다시 그리는가다(UE EShadowCacheInvalidationBehavior
// — Docs/Design/VirtualShadows 13.3절).
// - Auto: 움직이거나 모양이 달라지면 다시 그린다.
// - Always: 프레임마다 다시 그린다. 엔진이 알 수 없는 방법으로 달라지는 물체에 쓴다.
// - Rigid: 머티리얼의 WPO와 스킨 자세처럼 정점만 움직이는 것은 보지 않는다. 그림자는 그 자리를
//   마지막으로 그린 때의 모양이라, 많이 움직이는 물체에서는 표가 난다.
// - Static: 변환이 달라진 것도 보지 않는다. 더하고 지우는 것은 본다. 옮기면 옛 자리에 그림자가 남을
//   수 있다.
//
// 사용 예:
//   tree.SetShadowCacheBehavior(ShadowCacheBehavior::Rigid);
ROCKS_ENUM()
enum class ShadowCacheBehavior : uint8 {
    Auto,
    Always,
    Rigid,
    Static
};

} // namespace rocks
