#pragma once

#include <Base/Types.h>

namespace rocks {

// 경계 계산기 종류다(UE 렌더러 CreateBoundsCalculator — Docs/Design/Plume/08-Simulation/
// 08.19-Pu5eSpaceAndBounds.ko.md 8.19.1·8.19.4절).
enum class PlumeBoundsCalculatorKind : uint8 {
    // Particles.Position box를 Particles.SpriteSize max(x, y)만큼 넓힌다.
    Sprite = 0,
    // 메시 extent × Particles.Scale max 길이와 pivot offset만큼 넓힌다.
    Mesh = 1,
    // Particles.RibbonWidth max만큼 넓힌다.
    Ribbon = 2,
    // 렌더러 결합 반경 열 max × radiusScale만큼 넓힌다.
    Light = 3,
    // 렌더러 결합 크기 열 max의 가장 큰 성분만큼 넓힌다.
    Decal = 4,
};

} // namespace rocks
