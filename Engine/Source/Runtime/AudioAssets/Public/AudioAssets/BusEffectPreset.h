#pragma once

#include <AssetRuntime/Package.h>
#include <AudioAssets/BusEffectTypes.h>
#include <Core/Containers/Span.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectRefs.h>

// 버스 효과 프리셋 기반이다(Docs/Design/AudioSystem 3.47.6절 AU7g2b, UE USoundEffectSubmixPreset).
// MixBus::effects와 체인 재정의가 가리킨다. 값은 MakeEffectValue가 만든 스냅숏으로 넘긴다(장치는
// 프리셋마다가 아니라 버스마다 효과 인스턴스를 만든다 — UE).
//
// 스레드: 에셋 객체 Registry의 소유 스레드(게임 스레드) 전용이다.
namespace rocks {

class ObjectRegistry;

ROCKS_CLASS(Abstract)
class ROCKS_AUDIOASSETS_API BusEffectPreset : public Asset {
    ROCKS_GENERATED_BODY()

public:
    explicit BusEffectPreset(Allocator& allocator) noexcept {
        (void)allocator;
    }

    // 값 스냅숏이다(presetKey = 이 객체의 AudioObjectKey). 오류: 범위 밖 값 InvalidArgument(UE는
    // 자른다 — 07장), 참조(key 버스)를 찾지 못함 InvalidArgument.
    virtual Result<void> MakeEffectValue(BusEffectValue& out, ObjectRegistry& registry,
                                         const ObjectAccessContext& access) const noexcept = 0;
};

// 프리셋 열의 체인 스냅숏이다(체인 재정의 API·MixBus 스냅숏이 쓴다 — serial은 만든 때의
// NextMixBusSerial). 빈 칸·찾지 못한 프리셋은 건너뛰고 Warning을 남긴다(UE FMixerSubmix::Init도
// null 프리셋을 건너뛴다). 9개 이상은 CapacityExceeded, 값 오류는 그 오류다. allocator는 스레드
// 안전해야 한다(제어 pipe가 마지막 참조를 놓는다).
ROCKS_AUDIOASSETS_API Result<BusEffectChainRef>
MakeBusEffectChainValue(Span<const ObjectHandle> presets, bool autoDisable, float autoDisableTime,
                        Allocator& allocator, ObjectRegistry& registry,
                        const ObjectAccessContext& access) noexcept;

} // namespace rocks
