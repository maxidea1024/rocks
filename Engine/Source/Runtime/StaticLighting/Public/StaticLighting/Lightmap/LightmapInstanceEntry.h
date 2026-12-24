#pragma once

#include <Base/Compiler.h>
#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Vector4.h>
#include <Meta/Annotations.h>
#include <StaticLighting/LightBakeKey.h>
#include <StaticLighting/Lightmap/LightmapConstants.h>

namespace rocks {

// 컴포넌트 LOD 하나의 라이트맵·정적 그림자 굽기 결과다(Docs/Design/Ignis 9.1·9.3·9.6·14.6.3절 —
// UE FMeshMapBuildData, FLightMap2D 상수, FShadowMap2D::bChannelValid·InvUniformPenumbraSize).
// LevelLightingData::instances의 원소이고 (key, lod) 오름차순이다.
//
// - key·lod: 컴포넌트 굽기 키와 LOD 번호.
// - atlas: LevelLightingData::atlases 번호, NoLightmapAtlas(−1)면 라이트맵이 없다.
// - lightmapCoordinateScaleBias·shadowmapCoordinateScaleBias: atlas 안 자리(xy scale, zw bias —
//   패딩을 뺀 크기·시작 / atlas 크기, 9.2절).
// - scaleVectors·addVectors: 계수 넷의 양자화 되돌리기(HQ 0·1, LQ 2·3 — UE FLightMap2D
//   ScaleVectors·AddVectors). 런타임은 NormalizeLightmapScaleAdd를 거친 값을 쓴다.
// - shadowChannelMask: 정적 그림자 채널 bit 0–3(UE bChannelValid).
// - invUniformPenumbraSize: 채널마다 1 / 반그림자 폭(UE InvUniformPenumbraSize).
// - irrelevantLights: 이 컴포넌트에 영향이 없는 Static·Stationary 광원 키(UE IrrelevantLights).
// - relevantStaticLights·inputFingerprint(에디터 데이터만): 결과에 든 Static 광원 키(유효성
//   hook — 14.6.8절)와 입력 지문(12.5절).
// - owner·ownerIsPlacement(에디터 데이터만): 결과가 속한 Actor의 World 안 Entity Guid나, 배치의
//   인스턴스 Guid다. 쿠킹이 스트리밍 행(StreamingActorDescriptor의 entity·kind)과 맞춰 결과를
//   셀에 나눈다. 맞는 행이 없으면 주 본문에 남는다(14.17.3절). 따로 읽는 레벨 인스턴스 안의
//   결과는 비어 있다.
//
// 사용 예:
//   LightmapInstanceEntry entry(allocator);
//   entry.key = key;
//   entry.atlas = 0;
//   entry.lightmapCoordinateScaleBias = Vec4(0.25f, 0.25f, 0.5f, 0.0f);
ROCKS_STRUCT()
struct LightmapInstanceEntry {
    ROCKS_GENERATED_BODY()

    explicit LightmapInstanceEntry(Allocator& allocator) noexcept
        : irrelevantLights(allocator)
#if ROCKS_WITH_EDITOR_DATA
          ,
          relevantStaticLights(allocator)
#endif
    {
    }

    ROCKS_PROPERTY(ReadOnly, DisplayOnly, Category = "Lightmap") LightBakeKey key;
    ROCKS_PROPERTY(ReadOnly, DisplayOnly, Category = "Lightmap") uint32 lod = 0;
    ROCKS_PROPERTY(ReadOnly, DisplayOnly, Category = "Lightmap") int32 atlas = NoLightmapAtlas;
    ROCKS_PROPERTY(ReadOnly, DisplayOnly, Category = "Lightmap") Vec4 lightmapCoordinateScaleBias;
    ROCKS_PROPERTY(ReadOnly, DisplayOnly, Category = "Lightmap") Vec4 shadowmapCoordinateScaleBias;
    ROCKS_PROPERTY(ReadOnly, DisplayOnly, Category = "Lightmap")
    Vec4 scaleVectors[LightmapCoefficientCount];
    ROCKS_PROPERTY(ReadOnly, DisplayOnly, Category = "Lightmap")
    Vec4 addVectors[LightmapCoefficientCount];
    ROCKS_PROPERTY(ReadOnly, DisplayOnly, Category = "Lightmap") uint8 shadowChannelMask = 0;
    ROCKS_PROPERTY(ReadOnly, DisplayOnly, Category = "Lightmap") Vec4 invUniformPenumbraSize;
    ROCKS_PROPERTY(ReadOnly, DisplayOnly, Category = "Lightmap")
    Array<LightBakeKey> irrelevantLights;

#if ROCKS_WITH_EDITOR_DATA
    ROCKS_PROPERTY(EditorOnly, ReadOnly, DisplayOnly, Category = "Lightmap")
    Array<LightBakeKey> relevantStaticLights;

    ROCKS_PROPERTY(EditorOnly, ReadOnly, DisplayOnly, Category = "Lightmap")
    uint64 inputFingerprint = 0;

    ROCKS_PROPERTY(EditorOnly, ReadOnly, DisplayOnly, Category = "Lightmap")
    Guid owner{};

    ROCKS_PROPERTY(EditorOnly, ReadOnly, DisplayOnly, Category = "Lightmap")
    bool ownerIsPlacement = false;
#endif
};

} // namespace rocks
