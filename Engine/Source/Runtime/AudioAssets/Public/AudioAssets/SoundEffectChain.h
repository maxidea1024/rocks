#pragma once

#include <AssetRuntime/Package.h>
#include <AudioAssets/SoundEffectPreset.h>
#include <Meta/Annotations.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectRefs.h>
#include <Object/StructRefArray.h>

// 소리에 거는 효과 체인 에셋이다(Docs/Design/AudioSystem 3.72.3절, UE
// USoundEffectSourcePresetChain). SoundSource::effectChain과 AudioComponent의 effectChain이
// 가리킨다. 채널이 둘보다 많은 소리에는 걸리지 않는다(UE와 같다).
//
// 스레드: 에셋 객체 Registry의 소유 스레드(게임 스레드) 전용이다.
//
// 사용 예(코드로 재생 하나에 건다):
//   auto chain = radioChain.MakeRef(allocator, registry, registry.OwnerAccess());
//   options.effectChain = chain.Value();
//   auto played = audio->Play(sound, Move(options));
namespace rocks {

class ObjectRegistry;

// 체인의 칸이다(UE FSourceEffectChainEntry). 참조 struct라 StructRefArray의 원소로만 둔다.
ROCKS_STRUCT()
struct SoundEffectChainEntry {
    ROCKS_GENERATED_BODY()

    explicit SoundEffectChainEntry(Allocator& allocator) noexcept {
        (void)allocator;
    }

    ROCKS_PROPERTY(Edit, Category = "Sound Effect") ObjectRef<SoundEffectPreset> preset;
    // 켜면 이 칸을 건너뛴다.
    ROCKS_PROPERTY(Edit, Category = "Sound Effect") bool bypass = false;
};

ROCKS_CLASS(ScriptType)
class ROCKS_AUDIOASSETS_API SoundEffectChain final : public Asset {
    ROCKS_GENERATED_BODY()

public:
    explicit SoundEffectChain(Allocator& allocator) noexcept : entries(allocator) {
    }

    // 앞에서부터 차례로 걸린다(최대 audio::MaxVoiceEffects, UE는 제한이 없다 — 07장).
    ROCKS_PROPERTY(Edit, Category = "Sound Effect Chain", DisplayName = "Chain")
    StructRefArray<SoundEffectChainEntry> entries;
    // 켜면 소리가 끝난 뒤에도 메아리와 잔향을 마저 낸다(UE bPlayEffectChainTails).
    ROCKS_PROPERTY(Edit, Category = "Sound Effect Chain", DisplayName = "Play Effect Chain Tails")
    bool playTails = false;

    // 불변 재생 값이다. allocator는 스레드 안전해야 한다(제어 pipe가 마지막 참조를 놓는다). 빈 칸과
    // 찾지 못한 프리셋은 Warning을 남기고 건너뛴다. 오류: 효과가 MaxVoiceEffects보다 많으면
    // CapacityExceeded, 프리셋의 값 오류, 할당 실패.
    Result<SoundEffectChainRef> MakeRef(Allocator& allocator, ObjectRegistry& registry,
                                        const ObjectAccessContext& access) const noexcept;
};

} // namespace rocks
