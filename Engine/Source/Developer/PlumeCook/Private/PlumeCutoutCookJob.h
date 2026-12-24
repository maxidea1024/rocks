#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Vector2.h>
#include <Core/Memory/Allocator.h>
#include <Object/ObjectHandle.h>
#include <Plume/PlumeCutoutOpacitySource.h>
#include <Plume/PlumeCutoutVertexCount.h>

namespace rocks {

// 패키지 cutout 쿠킹의 렌더러 하나다(Docs/Design/Plume/10-Renderers/10.13-Pu6bCutoutBake.ko.md
// 10.13.4절): Sprite 렌더러와 그 cutout 설정, 쿠킹 값. 교환 뒤에는 vertices가 편집 값을 잠시
// 쥔다(되돌릴 때 돌려준다).
//
// 사용 예(PlumeCutoutCook 안 — 모으기가 채운다):
//   PlumeCutoutCookJob job(allocator);
//   job.renderer = rendererHandle;
//   job.texture = sprite.cutoutTexture.Handle();
//
// 수명: 핸들은 쿠킹 호출 동안만 쓴다.
struct PlumeCutoutCookJob {
    explicit PlumeCutoutCookJob(Allocator& allocator) noexcept : vertices(allocator) {
    }

    ObjectHandle renderer{};
    // 빈 핸들이면 굽지 않는다(쿠킹 값은 빈 배열).
    ObjectHandle texture{};
    bool ignoreSubUv = false;
    // SubUV 수(10.13.1절 규칙으로 정한 값)다.
    int32 framesX = 1;
    int32 framesY = 1;
    PlumeCutoutVertexCount vertexCount = PlumeCutoutVertexCount::Eight;
    float alphaThreshold = 0.0f;
    PlumeCutoutOpacitySource opacitySource = PlumeCutoutOpacitySource::Alpha;
    Array<Vec2> vertices;
};

} // namespace rocks
