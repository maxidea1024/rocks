#pragma once

#include <Meta/Annotations.h>
#include <Object/Object.h>

namespace rocks {

// Sparks WorldService의 C++ 기반이다(Docs/Design/ScriptRuntime/15-EI3f.ko.md 19.3·19.5절).
// 패키지 manifest `services`에 적은 Sparks 클래스가 `class Score : WorldService { ... }`로
// 파생하면, ScriptWorldSubsystem이 Game·Tryout World마다 instance 하나를 만들고 수명 hook(Awake·
// Enable·Start·Tick·FixedTick·Disable·Destroy)을 부른다. 멤버·가상 함수 재정의가 없는 순수
// 기반이다(ScriptableComponent와 같은 꼴 — 추상이 아니어야 Sparks 기반이 된다).
//
// 사용 예(Sparks — SparksPackage.json5에 `services: ["Rules.Score"]`):
//   class Score : WorldService {
//       var Points: int = 0;
//       on Start() { ... }          // World BeginPlay(Actor OnStart 앞)
//       on Tick(dt: float) { ... }  // 프레임마다(LateUpdate 시작 — pause 중 없음)
//   }
//
// WorldOnly가 아니다: World 문맥 객체(ScriptWorldContext)와 같이 Actor·Level 장부 밖 transient
// 객체다. 문맥 객체의 `services` 배열이 수명을 쥐고, 저장·복제되지 않는다. 게임 코드는 만들지
// 않는다(LateTick hook·`@tick` 인자는 아직 받지 않는다 — 그런 클래스가 있으면 World 초기화가
// 실패한다).
//
// 스레드: World의 게임 스레드에서만 접근한다.
ROCKS_CLASS(ScriptType, ScriptExtensible)
class ROCKS_SCRIPTWORLD_API WorldService : public Object {
    ROCKS_GENERATED_BODY()

public:
    explicit WorldService(Allocator&) noexcept {
    }
};

} // namespace rocks
