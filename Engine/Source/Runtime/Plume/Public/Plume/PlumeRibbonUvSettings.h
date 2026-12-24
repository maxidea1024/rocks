#pragma once

#include <Core/Math/Vector2.h>
#include <Meta/Annotations.h>
#include <Plume/PlumeRibbonUvDistributionMode.h>
#include <Plume/PlumeRibbonUvEdgeMode.h>

namespace rocks {

// 리본 UV 채널 하나의 설정이다(UE FNiagaraRibbonUVSettings — Docs/Design/Plume/10-Renderers/
// 10.14-Pu7RibbonMeshLight.ko.md 10.14.2절). 기본값은 UE 생성자 값이다.
//
// 사용 예:
//   ribbon->uv0Settings.distributionMode = PlumeRibbonUvDistributionMode::TiledOverRibbonLength;
//   ribbon->uv0Settings.tilingLength = 50.0f;
ROCKS_STRUCT()
struct PlumeRibbonUvSettings {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY()
    PlumeRibbonUvDistributionMode distributionMode =
        PlumeRibbonUvDistributionMode::ScaledUsingRibbonSegmentLength;
    ROCKS_PROPERTY() PlumeRibbonUvEdgeMode leadingEdgeMode = PlumeRibbonUvEdgeMode::Locked;
    ROCKS_PROPERTY() PlumeRibbonUvEdgeMode trailingEdgeMode = PlumeRibbonUvEdgeMode::Locked;
    // 입자마다 U 값을 Particles.RibbonU0Override(U1)로 덮어쓴다.
    ROCKS_PROPERTY() bool enablePerParticleUOverride = false;
    // 입자마다 V 범위를 Particles.RibbonV0RangeOverride(V1)로 덮어쓴다.
    ROCKS_PROPERTY() bool enablePerParticleVRangeOverride = false;
    // 되풀이 분배 모드의 한 번 길이(cm)다.
    ROCKS_PROPERTY() float tilingLength = 100.0f;
    ROCKS_PROPERTY() Vec2d offset = Vec2d(0.0, 0.0);
    ROCKS_PROPERTY() Vec2d scale = Vec2d(1.0, 1.0);
};

} // namespace rocks
