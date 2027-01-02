#pragma once

#include <AssetRuntime/Package.h>
#include <AudioAssets/SoundEffectTypes.h>
#include <Object/ObjectAccessContext.h>

// 소리마다 거는 효과의 프리셋 기반이다(Docs/Design/AudioSystem 3.72.3절, UE
// USoundEffectSourcePreset). SoundEffectChain의 칸이 가리킨다. 프리셋 하나를 여러 체인이 함께 써도
// 재생마다 효과를 따로 만든다.
//
// 스레드: 에셋 객체 Registry의 소유 스레드(게임 스레드) 전용이다.
namespace rocks {

class ObjectRegistry;

ROCKS_CLASS(Abstract)
class ROCKS_AUDIOASSETS_API SoundEffectPreset : public Asset {
    ROCKS_GENERATED_BODY()

public:
    explicit SoundEffectPreset(Allocator& allocator) noexcept {
        (void)allocator;
    }

    // 값 스냅숏이다(presetKey = 이 객체의 AudioObjectKey). 재생 중인 소리에 새 값을 내려면 결과를
    // AudioEngineSubsystem::UpdateSoundEffectPreset에 넘긴다. 오류: 범위 밖 값 InvalidArgument(UE는
    // 자른다 — 07장).
    virtual Result<void> MakeEffectValue(SoundEffectValue& out, ObjectRegistry& registry,
                                         const ObjectAccessContext& access) const noexcept = 0;
};

} // namespace rocks
