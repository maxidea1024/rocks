#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Vector2.h>
#include <Core/Memory/Allocator.h>
#include <Plume/PlumePixelCoverageMode.h>
#include <Plume/PlumeRendererMotionVectorSetting.h>
#include <Plume/PlumeRendererSourceMode.h>
#include <Plume/PlumeSortMode.h>
#include <Plume/PlumeSortPrecision.h>
#include <Plume/PlumeSpriteAlignment.h>
#include <Plume/PlumeSpriteFacing.h>

namespace rocks {

// 실행 설정이 복사해 가진 Sprite 렌더러의 그리기 설정이다(Docs/Design/Plume/10-Renderers/
// 10.18-Pu6cRenderData.ko.md 10.18.5절 — 저장 값 그대로, 렌더러 객체를 프레임 사이에 빌리지
// 않는다). Automatic 값은 장면 표현이 렌더러 상태를 만들 때 푼다.
// - subImagesX·subImagesY: 10.13.1절 SubUV 수 규칙으로 정한 축마다 프레임 수(1 이상).
// - cutoutVertexCount: 프레임당 cutout 정점 수(0·4·8), cutoutVertices는 모든 프레임 순이다.
// - includeInHitProxy: 편집 데이터가 없는 빌드에서는 참이다(UE 쿠킹 기본값).
//
// 사용 예:
//   const PlumeSpriteDrawSettings& draw = data.spriteRenderers[0].settings;
//   batch.sprite.subImageSize = Vec2(float(draw.subImagesX), float(draw.subImagesY));
//
// 수명: 실행 설정이 가진다. cutoutVertices는 그 allocator에서 빌린다.
struct PlumeSpriteDrawSettings {
    explicit PlumeSpriteDrawSettings(Allocator& allocator) noexcept : cutoutVertices(allocator) {
    }

    PlumeRendererSourceMode sourceMode = PlumeRendererSourceMode::Particles;
    PlumeSpriteAlignment alignment = PlumeSpriteAlignment::Automatic;
    PlumeSpriteFacing facing = PlumeSpriteFacing::Automatic;
    Vec2d pivotInUvSpace = Vec2d(0.5, 0.5);
    float macroUvRadius = 0.0f;
    bool removeHmdRollInVr = false;
    bool castShadows = true;
    bool includeInHitProxy = true;
    PlumePixelCoverageMode pixelCoverageMode = PlumePixelCoverageMode::Automatic;
    float pixelCoverageBlend = 1.0f;
    float minFacingCameraBlendDistance = 0.0f;
    float maxFacingCameraBlendDistance = 0.0f;
    PlumeSortMode sortMode = PlumeSortMode::None;
    bool sortOnlyWhenTranslucent = true;
    PlumeSortPrecision sortPrecision = PlumeSortPrecision::Default;
    int32 subImagesX = 1;
    int32 subImagesY = 1;
    bool subImageBlend = true;
    bool enableCameraDistanceCulling = false;
    float minCameraDistance = 0.0f;
    float maxCameraDistance = 1000.0f;
    uint32 rendererVisibility = 0;
    PlumeRendererMotionVectorSetting motionVectorSetting =
        PlumeRendererMotionVectorSetting::AutoDetect;
    uint32 cutoutVertexCount = 0;
    Array<Vec2> cutoutVertices;
};

} // namespace rocks
