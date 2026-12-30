#pragma once

#include <Base/Types.h>
#include <Core/Math/Vector3.h>
#include <Core/Text/StringView.h>
#include <Plume/PlumeBoundsCalculatorKind.h>

namespace rocks {

// 이미터 렌더러 하나의 경계 계산 서술이다(UE FNiagaraBoundsCalculator 인자 — Docs/Design/Plume/
// 08-Simulation/08.19-Pu5eSpaceAndBounds.ko.md 8.19.4절). 렌더러 속성(PU6 Sprite → PU8 나머지)이
// UE CreateBoundsCalculator 규칙으로 만들고, 시험은 손으로 준다. 이미터 설정
// PlumeEmitterSimSettings::boundsCalculators에 렌더러마다 하나씩 둔다(Volume·Component 렌더러와
// 소스 모드 Emitter인 Sprite·Mesh·Light·Decal 렌더러는 두지 않는다).
// - kind: 계산 식(PlumeBoundsCalculatorKind).
// - meshExtents·maxLocalMeshOffset·maxWorldMeshOffset: Mesh만. 메시 extent(메시 경계 × 메시 크기
//   비율 합 box의 max(|max|, |min|)), 로컬·세계 pivot offset 최댓값(렌더러가 공간 규칙을 풀어 둠).
// - radiusScale·radiusAttribute: Light만. 반경 배율과 반경 열 이름(렌더러 결합).
// - positionAttribute: Light·Decal의 위치 열 이름(렌더러 결합). Sprite·Mesh·Ribbon은
//   Particles.Position 고정.
// - sizeAttribute: Decal만. 크기 열 이름(렌더러 결합).
//
// 사용 예:
//   PlumeBoundsCalculator sprite;
//   sprite.kind = PlumeBoundsCalculatorKind::Sprite;
//   const PlumeBoundsCalculator calculators[] = {sprite};
//   emitterSettings.boundsCalculators = calculators;
//
// 수명: 이름 StringView는 이름을 소유한 실행 설정의 수명 동안 유효해야 한다(이미터 인스턴스를
// 만들 때마다 PlumeEmitterBoundsCalculators::Bind가 이름으로 열을 다시 찾는다 — 10.14.6절,
// 실행 설정은 PlumeRendererBoundsNames로 가진다).
struct PlumeBoundsCalculator {
    PlumeBoundsCalculatorKind kind = PlumeBoundsCalculatorKind::Sprite;
    Vec3d meshExtents = Vec3d::One();
    Vec3d maxLocalMeshOffset = Vec3d::Zero();
    Vec3d maxWorldMeshOffset = Vec3d::Zero();
    float radiusScale = 1.0f;
    StringView positionAttribute;
    StringView radiusAttribute;
    StringView sizeAttribute;
};

} // namespace rocks
