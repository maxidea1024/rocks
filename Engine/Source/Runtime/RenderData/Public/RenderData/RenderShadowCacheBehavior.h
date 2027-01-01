#pragma once

#include <Base/Types.h>

namespace rocks::render {

// 물체의 무엇이 달라졌을 때 가상 그림자를 다시 그리는가다(Docs/Design/VirtualShadows 13.3절 — UE
// EShadowCacheInvalidationBehavior). 그림자 atlas는 이 값을 보지 않는다.
//
// 사용 예(바람에 조금 흔들리는 먼 나무의 그림자를 다시 그리지 않는다):
//   desc.shadowCacheBehavior = render::RenderShadowCacheBehavior::Rigid;
enum class RenderShadowCacheBehavior : uint8 {
    // 렌더러가 정한다. 움직이거나 모양이 달라지면 다시 그린다.
    Auto,
    // 프레임마다 다시 그린다. 렌더러가 알 수 없는 방법으로 달라지는 물체에 쓴다.
    Always,
    // 정점의 움직임(머티리얼의 WPO, 스킨 자세, 천)과 화소 모양의 애니메이션을 보지 않는다. 그림자는
    // 그 자리를 마지막으로 그린 때의 모양이다.
    Rigid,
    // Rigid에 더해 변환이 달라진 것도 보지 않는다. 더하고 지우는 것은 본다. 옮기면 옛 자리에
    // 그림자가 남을 수 있다.
    Static
};

} // namespace rocks::render
