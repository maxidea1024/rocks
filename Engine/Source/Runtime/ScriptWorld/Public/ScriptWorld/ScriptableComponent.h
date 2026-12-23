#pragma once

#include <Meta/Annotations.h>
#include <World/Component.h>

namespace rocks {

// Sparks component의 C++ 기반이다(Docs/Design/ScriptRuntime/11-EI3-Plan.ko.md 14절 EI3b1c — SE-W4
// component 몫). Sparks 클래스가 `class Spinner : ScriptableComponent { ... }`로 파생하면 런타임
// 타입이 되어 World::AddComponent로 붙고, 엔진 수명(Awake·Enable·Start·Tick 계열·Disable·Destroy)은
// Component 기반의 외부 instance 수명 통로(EI3b1a)가 Sparks hook으로 잇는다. 멤버·가상 함수
// 재정의가 없는 순수 기반이다(Sparks 전용 C++ 코드가 없다 — 추상이 아니어야 Sparks 기반이 된다).
//
// 사용 예(Sparks):
//   class Spinner : ScriptableComponent {
//       var Speed: float = 90.0;
//       on Tick(dt: float) { ... }
//   }
//
// 스레드: World의 게임 스레드에서만 접근한다(Component와 같다).
ROCKS_CLASS(WorldOnly, ScriptType, ScriptExtensible, HiddenInPicker)
class ROCKS_SCRIPTWORLD_API ScriptableComponent : public Component {
    ROCKS_GENERATED_BODY()

public:
    explicit ScriptableComponent(Allocator& allocator) noexcept : Component(allocator) {
    }
};

} // namespace rocks
