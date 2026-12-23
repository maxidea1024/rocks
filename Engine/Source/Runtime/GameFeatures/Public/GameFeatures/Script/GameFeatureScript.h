#pragma once

#include <Meta/Annotations.h>
#include <Object/Object.h>

namespace rocks {

// 게임 기능의 일을 하는 Sparks 클래스의 기반이다(Docs/Design/ModularGameplay 7.4절). 기능 데이터의
// GameFeatureActionAddScripts에 적으면, 기능이 켜져 있는 동안 게임 World마다 객체 하나가 산다.
//
// 사용 예(Sparks):
//   class FishingRules : GameFeatureScript {
//       // 기능이 켜졌거나 켜진 채 World가 열린다. 맵의 Actor는 아직 없을 수 있다.
//       on Enable() { ... }
//       // 기능이 꺼지거나 World가 끝난다.
//       on Disable() { ... }
//   }
//
// Awake·Enable·Disable·Destroy만 온다. Start나 Tick을 구현한 클래스는 만들지 못하고 기능이 켜지지
// 않는다. 매 프레임 할 일은 기능이 붙이는 컴포넌트에 둔다. 맵을 바꾸면 새 객체이므로 남길 값은
// 다른 곳에 둔다.
//
// 스레드: World의 게임 스레드에서만 접근한다. 저장·복제되지 않는다.
ROCKS_CLASS(ScriptType, ScriptExtensible)
class ROCKS_GAMEFEATURES_API GameFeatureScript : public Object {
    ROCKS_GENERATED_BODY()

public:
    explicit GameFeatureScript(Allocator&) noexcept {
    }
};

} // namespace rocks
