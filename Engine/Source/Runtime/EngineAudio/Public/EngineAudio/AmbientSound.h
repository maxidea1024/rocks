#pragma once

#include <EngineAudio/AudioComponent.h>
#include <Meta/Annotations.h>
#include <Object/SubobjectDefaultsContext.h>
#include <World/Actor.h>

namespace rocks {

// 레벨에 놓는 소리다(Docs/Design/AudioSystem 3.63.13절, UE AAmbientSound). 선언 root가
// AudioComponent 하나이고, 그 컴포넌트의 sound에 에셋을 넣으면 게임을 시작할 때 자동으로 재생된다.
//
// 사용 예(코드로 놓기):
//   auto actor = world.SpawnActor<AmbientSound>(SpawnParams::At(transform));
//   world.With<AmbientSound>(actor.Value(), [&](AmbientSound& sound) noexcept {
//       return world.With<AudioComponent>(sound.AudioHandle(), [&](AudioComponent& audio) noexcept
//       {
//           return audio.SetSoundAsset(windLoop);
//       });
//   });
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS(Help = "A sound placed in the level.")
class ROCKS_ENGINEAUDIO_API AmbientSound : public Actor {
    ROCKS_GENERATED_BODY()

public:
    explicit AmbientSound(Allocator& allocator) noexcept : Actor(allocator) {
    }

    // 선언 root AudioComponent다(SpawnActor부터 있다. 파괴되면 null).
    ObjectHandle AudioHandle() const noexcept {
        return audio.Handle();
    }

    // 선언 root의 기본값을 정한다(Docs/Design/Prefab 10.2절 — SpawnActor와 로드가 부른다).
    static Result<void> InitSubobjectDefaults(SubobjectDefaultsContext& context) noexcept;

protected:
    ROCKS_PROPERTY(Subobject, Root) ObjectRef<AudioComponent> audio;
};

} // namespace rocks
