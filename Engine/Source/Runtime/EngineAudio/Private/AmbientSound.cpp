#include <EngineAudio/AmbientSound.generated.h>
#include <EngineAudio/AmbientSound.h>
#include <EngineAudio/AudioComponent.generated.h>
#include <World/SceneComponent.generated.h>

namespace rocks {

Result<void> AmbientSound::InitSubobjectDefaults(SubobjectDefaultsContext& context) noexcept {
    // UE AmbientSound.cpp:21–31. 자동 재생과 Movable은 컴포넌트의 기본값이다.
    return context.With(&AmbientSound::audio, [](AudioComponent& audio) noexcept {
        audio.remainActiveIfDropped = true;
        return Result<void>::Success();
    });
}

} // namespace rocks
