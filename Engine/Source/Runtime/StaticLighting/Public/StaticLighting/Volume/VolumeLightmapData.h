#pragma once

#include <Base/Compiler.h>
#include <Core/Containers/Array.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Shapes.h>
#include <Meta/Annotations.h>
#include <StaticLighting/LightBakeKey.h>
#include <StaticLighting/Lightmap/LightmapConstants.h>
#include <StaticLighting/Volume/VolumeLightmapLayer.h>

namespace rocks {

// 레벨(또는 레벨 인스턴스) 몫의 볼륨 라이트맵이다(Docs/Design/Ignis 9.5·14.6.3절 — UE
// FPrecomputedVolumetricLightmapData의 직렬화 칸). 표본은 SampleVolumeLightmap이고, 레벨 합치기는
// 렌더러가 한다(Docs/Design/Renderer 30.6.10절).
//
// - bounds: 범위(cm).
// - indirectionDimensions·indirection: 셀마다 (벽돌 x, y, z, 하위 벽돌 수) RGBA8Uint 색인. 하위
//   레벨의 자료는 색인이 비고 subLevelBrickPositions가 찬다(차원은 주 레벨과 같다). 자리는
//   VolumeBrickPositionLess 순이고 겹치지 않는다.
// - brickSize: 벽돌 한 변 셀 수(패딩 뺀 값), 0이면 벽돌 자료가 없다(모든 벽돌 층이 빈다).
// - brickDataDimensions: 벽돌 atlas texel 차원.
// - ambientVector·shCoefficients·skyBentNormal·directionalLightShadowing: 벽돌 atlas 층(texel
//   인코딩은 EncodeVolumeLightmapTexel·DecodeVolumeLightmapTexel).
// - subLevelBrickPositions·indirectionOriginalValues: 하위 레벨 합치기 자료(UE
//   SubLevelBrickPositions·IndirectionTextureOriginalValues — RGBA8 값).
// - includedStaticLights(에디터 데이터만): 결과에 든 Static 광원 키(유효성 hook — 14.6.8절).
ROCKS_STRUCT()
struct VolumeLightmapData {
    ROCKS_GENERATED_BODY()

    explicit VolumeLightmapData(Allocator& allocator) noexcept
        : subLevelBrickPositions(allocator), indirectionOriginalValues(allocator)
#if ROCKS_WITH_EDITOR_DATA
          ,
          includedStaticLights(allocator)
#endif
    {
    }

    ROCKS_PROPERTY(ReadOnly, DisplayOnly, Category = "Volumetric Lightmap") Box<double> bounds;
    ROCKS_PROPERTY(ReadOnly, DisplayOnly, Category = "Volumetric Lightmap")
    IntVec3 indirectionDimensions;
    ROCKS_PROPERTY(ReadOnly, DisplayOnly, Category = "Volumetric Lightmap")
    VolumeLightmapLayer indirection;
    ROCKS_PROPERTY(ReadOnly, DisplayOnly, Category = "Volumetric Lightmap") int32 brickSize = 0;
    ROCKS_PROPERTY(ReadOnly, DisplayOnly, Category = "Volumetric Lightmap")
    IntVec3 brickDataDimensions;
    ROCKS_PROPERTY(ReadOnly, DisplayOnly, Category = "Volumetric Lightmap")
    VolumeLightmapLayer ambientVector;
    ROCKS_PROPERTY(ReadOnly, DisplayOnly, Category = "Volumetric Lightmap")
    VolumeLightmapLayer shCoefficients[VolumeLightmapShLayerCount];
    ROCKS_PROPERTY(ReadOnly, DisplayOnly, Category = "Volumetric Lightmap")
    VolumeLightmapLayer skyBentNormal;
    ROCKS_PROPERTY(ReadOnly, DisplayOnly, Category = "Volumetric Lightmap")
    VolumeLightmapLayer directionalLightShadowing;
    ROCKS_PROPERTY(ReadOnly, DisplayOnly, Category = "Volumetric Lightmap")
    Array<IntVec3> subLevelBrickPositions;
    ROCKS_PROPERTY(ReadOnly, DisplayOnly, Category = "Volumetric Lightmap")
    Array<uint32> indirectionOriginalValues;

#if ROCKS_WITH_EDITOR_DATA
    ROCKS_PROPERTY(EditorOnly, ReadOnly, DisplayOnly, Category = "Volumetric Lightmap")
    Array<LightBakeKey> includedStaticLights;
#endif
};

} // namespace rocks
