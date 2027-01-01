#pragma once

#include <Base/Types.h>
#include <Plume/PlumePixelCoverageMode.h>
#include <RenderData/RenderParticles.h>

namespace rocks {

// 장면 표현이 Sprite 렌더러마다 가진 종류별 상태다(Docs/Design/Plume/10-Renderers/
// 10.18-Pu6cRenderData.ko.md 10.18.5절, 10.21-Pu7eRenderConnection.ko.md 10.21.2절 —
// PlumeRendererState::sprite).
// - alignment·facing: Automatic을 푼 값(만들 때 한 번 — UE 생성자와 같은 자리).
// - pixelCoverage: 프로젝트 기본값으로 푼 모드(Automatic이면 머티리얼 blend로 묶음마다 푼다),
//   pixelCoverageBlend는 0–1로 자른 값.
//
// 수명: 값 타입이다.
struct PlumeSpriteRendererState {
    render::RenderSpriteAlignment alignment = render::RenderSpriteAlignment::Unaligned;
    render::RenderSpriteFacing facing = render::RenderSpriteFacing::FaceCamera;
    PlumePixelCoverageMode pixelCoverage = PlumePixelCoverageMode::Disabled;
    float pixelCoverageBlend = 0.0f;
};

} // namespace rocks
