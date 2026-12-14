#pragma once

#include <AssetRuntime/Package.h>
#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>
#include <Plume/PlumeCullReaction.h>
#include <Plume/PlumeScaleUpdateFrequency.h>
#include <Plume/PlumeSignificance.h>

namespace rocks {

// 효과 규모 프로필 자산이다(Docs/Design/Plume/11-Scalability.ko.md 11.3절, UE UNiagaraEffectType).
// 품질별 시스템·이미터 설정(systemSettings·emitterSettings)과 성능 기준은 PU12에서 더한다.
//
// 스레드: 자산 객체 Registry의 소유 스레드 전용이다.
ROCKS_CLASS()
class ROCKS_PLUME_API PlumeScaleProfile final : public Asset {
    ROCKS_GENERATED_BODY()

public:
    explicit PlumeScaleProfile(Allocator& allocator) noexcept {
        (void)allocator;
    }

    ROCKS_PROPERTY()
    PlumeScaleUpdateFrequency updateFrequency = PlumeScaleUpdateFrequency::SpawnOnly;
    ROCKS_PROPERTY() PlumeCullReaction cullReaction = PlumeCullReaction::KillAndClear;
    ROCKS_PROPERTY() PlumeSignificance significance = PlumeSignificance::None;
    ROCKS_PROPERTY() bool allowCullingForLocalPlayers = false;
};

} // namespace rocks
