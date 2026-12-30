#pragma once

#include <Meta/Annotations.h>
#include <Object/Object.h>

namespace rocks {

// Sparks 문맥 이름 `Input`이 가리키는 객체다(Docs/Design/ScriptRuntime/20-EI5c.ko.md 24.13절
// c4b-D1 — Sparks schema 이름 `InputSystem`). ScriptWorldSubsystem이 묶은 World마다
// ScriptWorldContext와 함께 하나 만들어 runtime 문맥으로 둔다. 게임 코드는 만들지 않는다
// (subsystem `InputContext()`로 찾는다).
//
// 멤버는 없다: 기능 bridge가 host 정의 엔진 함수로 준다(예 ScriptInput의
// `Input.StartContext(context, priority)` — 입력 context 유지 자원). 그래서 ScriptWorld는 입력
// 모듈을 모른다.
//
// 사용 예(Sparks):
//   class Cutscene : PlayerController {
//       async fn Play() {
//           let ctx = Input.StartContext(Asset("/Game/Input/Cinematic"), 10);  // 블록 끝에 해제
//           await Delay(3.0, Clock.Game);
//       }
//   }
//
// WorldOnly가 아니다: ScriptWorldContext와 같이 World registry에 직접 만드는 transient 객체이고
// subsystem이 RootRef로 수명을 쥔다. 저장·복제되지 않는다.
//
// 스레드: World의 게임 스레드에서만 접근한다.
ROCKS_CLASS(ScriptType, Name = "InputSystem")
class ROCKS_SCRIPTWORLD_API ScriptInputSystem : public Object {
    ROCKS_GENERATED_BODY()

public:
    explicit ScriptInputSystem(Allocator&) noexcept {
    }
};

} // namespace rocks
