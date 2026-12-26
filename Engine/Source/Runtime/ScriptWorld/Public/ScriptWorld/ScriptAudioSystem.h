#pragma once

#include <Meta/Annotations.h>
#include <Object/Object.h>

namespace rocks {

// Sparks `World.Audio`가 가리키는 객체다(Docs/Design/ScriptRuntime/26-EI5f.ko.md 30.1절 f-D1 —
// Sparks schema 이름 `AudioSystem`). ScriptWorldSubsystem이 묶은 World마다 하나 만들어
// ScriptWorldContext의 `audio` 필드에 넣는다. 게임 코드는 만들지 않는다.
//
// 멤버는 없다: 오디오 bridge(ScriptAudio)가 host 정의 엔진 함수로 준다 — `Play2D(sound)`·
// `PlayAt(sound, location)`·`StartLoop(sound): LoopHandle?`. 그래서 ScriptWorld는 오디오 모듈을
// 모른다.
//
// 사용 예(Sparks):
//   class Door : Actor {
//       var Hum: LoopHandle? = null;
//       on Enable() { Hum = World.Audio.StartLoop(Asset("/Game/Audio/Hum")); }
//       fn Open() { World.Audio.PlayAt(Asset("/Game/Audio/Open"), Owner.Location); }
//   }
//
// WorldOnly가 아니다: World registry에 직접 만드는 transient 객체이고, 문맥 객체의 강한 참조가
// 수명을 쥔다(문맥을 놓으면 함께 수거된다). 저장·복제되지 않는다.
//
// 스레드: World의 게임 스레드에서만 접근한다.
ROCKS_CLASS(ScriptType, Name = "AudioSystem")
class ROCKS_SCRIPTWORLD_API ScriptAudioSystem : public Object {
    ROCKS_GENERATED_BODY()

public:
    explicit ScriptAudioSystem(Allocator&) noexcept {
    }
};

} // namespace rocks
