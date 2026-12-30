#pragma once

#include <AssetRuntime/Package.h>
#include <AudioAssets/Modulation/ControlMixData.h>
#include <AudioAssets/Modulation/ControlMixStage.h>
#include <Object/ObjectAccessContext.h>
#include <Object/StructRefArray.h>

// 제어 버스 믹스다(Docs/Design/AudioSystem 3.53.2·3.53.3절, UE USoundControlBusMix). 활성화하면
// 단계마다 버스 값을 attack으로 목표까지 옮기고, 끄면 release로 버스 기본값까지 되돌린다.
//
// 스레드: 에셋 객체 Registry의 소유 스레드(게임 스레드) 전용이다.
//
// 사용 예:
//   auto ref = mix.MakeRef(allocator, registry, registry.OwnerAccess());
//   if (ref) { (void)audio.ActivateControlMix(ref.Value()); }
namespace rocks {

class ObjectRegistry;

ROCKS_CLASS()
class ROCKS_AUDIOASSETS_API ControlMix final : public Asset {
    ROCKS_GENERATED_BODY()

public:
    explicit ControlMix(Allocator& allocator) noexcept : stages(allocator) {
    }

    // 최대 MaxControlMixStages, 같은 버스 둘은 거부한다.
    ROCKS_PROPERTY(Edit, Category = "Stages", DisplayName = "Mix Stages")
    StructRefArray<ControlMixStage> stages;
    // 초(음수 = 무한, attack 포함·release 제외, 0 = 켜자마자 끔 — UE Duration)다.
    ROCKS_PROPERTY(Edit, Category = "Config", Units = "Seconds",
                   Help = "How long the mix stays active, including attack. Negative keeps it "
                          "active until deactivated; zero deactivates it right away.")
    float duration = -1.0f;
    // 다시 활성화하면 모든 단계를 버스 기본값에서 attack으로 다시 시작한다(UE
    // bRetriggerOnActivation).
    ROCKS_PROPERTY(Edit, Category = "Config") bool retriggerOnActivation = false;

    // 스냅숏과 엔진 명령(DeactivateControlMix 등)이 쓰는 키다. 에셋 id에서 나오므로 같은 에셋이면
    // 다시 읽어도 같다(3.60c.4절).
    uint64 Key() const noexcept;

    // 값 스냅숏이다(단계 버스는 MakeRef로 평탄화, 빈 버스 단계는 Warning과 함께 건너뛴다 — UE).
    // allocator는 스레드 안전하고 엔진(제어 쪽)보다 오래 살아야 한다(스냅숏은 제어 표가 쥔다).
    // 오류: 같은 버스 둘·범위 밖 InvalidArgument, 단계 수 초과 CapacityExceeded, 할당 실패.
    Result<ControlMixRef> MakeRef(Allocator& allocator, ObjectRegistry& registry,
                                  const ObjectAccessContext& access) const noexcept;
};

} // namespace rocks
