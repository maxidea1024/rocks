#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Math/BoxSphereBounds.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>
#include <Core/Math/Vector4.h>
#include <RenderData/RenderCustomDepth.h>
#include <RenderData/RenderIds.h>
#include <RenderData/RenderMeshDesc.h>
#include <RenderData/RenderPrimitiveVirtualTexture.h>
#include <RenderData/RenderShadowCacheBehavior.h>
#include <RenderData/RenderTerrainVirtualTexture.h>
#include <RenderData/TerrainHeightBlocks.h>

// 지형 렌더 값이다(Docs/Design/Renderer 45.2.2절 TNR1 — UE FLandscapeComponentSceneProxy가
// component 에서 읽는 값의 렌더 몫). 게임 lane의 WorldIntegration이 지형 component 값(Terrain 모듈
// — 3.2절 목록)으로 채워 SceneChangeList 지형 목록에 싣는다. 렌더러는 RenderTerrainTable에 담고
// 그린다.
//
// 사용 예(WorldIntegration — 머티리얼 id를 채운 뒤):
//   render::TerrainRenderDesc desc = component.BuildRenderDesc();   // 지형 모듈(TN4)
//   desc.materials = materialIds;                                   // 렌더 머티리얼 캐시 결과
//   adds[n] = render::RenderTerrainAdd{id, desc};                   // Span은 arena로 복사한다
namespace rocks::render {

// 강제 LOD가 없다는 값이다(UE ForcedLOD −1).
inline constexpr int32 NoTerrainForcedLod = -1;
// 격자 좌표·시작 칸 절댓값 상한이다(레코드가 float로 정확히 싣는 정수 범위 2^24).
inline constexpr int32 TerrainMaxGridCoord = 1 << 24;

// heightmap·weightmap 삽입 텍스처의 기술이다(45.2.1절 — 텍스처 에셋이 아니다). 형식은 BGRA8 선형
// (sRGB 끔)·Clamp로 고정이다(Terrain 2.2절 7·9, 9.4절 TND17). 픽셀은 mip 0부터 꽉 찬 행으로 이은
// mip 사슬 전체다.
struct TerrainTextureDesc {
    uint32 width = 0;
    uint32 height = 0;
    // mip 수(1 이상, 그 크기의 전체 mip 수 이하)다.
    uint32 mipCount = 1;
};

// 지형 component 하나의 렌더 값이다(값만 — 45.2.2절).
struct TerrainRenderDesc {
    // --- 배치 ---
    // 같은 키의 component가 한 LOD 격자(이웃 LOD 읽기)를 쓴다(Terrain TND16 — UE LandscapeKey)다.
    uint64 lodGroupKey = 0;
    // LOD 그룹 격자 좌표다(UE RenderCoord — LOD 그룹 키 0이면 sectionBase / componentSizeQuads,
    // 그룹이면 그룹 첫 component 중심을 원점으로 component X·Y 축에 투영해 반올림한 값 —
    // LandscapeRender.cpp: 731–769). 같은 그룹의 같은 칸에는 하나만 그린다. |x|·|y| ≤
    // TerrainMaxGridCoord다.
    IntVec2 gridCoord{};
    // component 시작 칸(자기 지형 안 칸 좌표 — UE SectionBase)이다. layer UV 이동(UE
    // SubsectionSizeVertsLayerUVPan.zw)이 쓴다. |x|·|y| ≤ TerrainMaxGridCoord다.
    IntVec2 sectionBase{};
    // component 칸 수·subsection 칸 수·subsection 수(한 변 — 1 또는 2)다.
    uint32 componentSizeQuads = 0;
    uint32 subsectionSizeQuads = 0;
    uint32 numSubsections = 1;

    // --- 변환 ---
    // component local → world 행렬(지형 scale 포함, 행 벡터 p · M, cm)이다.
    Mat4d localToWorld = Mat4d::Identity();
    // actor world 위치(cm — UE ActorWorldPosition)다.
    Vec3d actorWorldPosition;
    // local bounds(UE CalcLocalBounds — 위·아래 확장 포함, GPU Scene 항목 bounds)다.
    RenderLocalBounds localBounds;
    // world bounds(위·아래 확장 포함 — UE NegativeZBoundsExtension·PositiveZBoundsExtension, 가시성
    // 판정)다.
    BoxSphereBounds<double> bounds;

    // --- 텍스처 ---
    // heightmap 삽입 텍스처와 UV scale·bias(UE HeightmapUVScaleBias)다.
    RenderTextureRef heightmap;
    Vec4 heightmapScaleBias{1.0f, 1.0f, 0.0f, 0.0f};
    // heightmap mip 0 텍셀 크기다(UE HeightmapTextureSize — 렌더러 CPU에는 텍스처 테이블이 없어
    // 값으로 싣는다, Renderer 45.2.9절). WorldIntegration이 삽입 텍스처 등록부에서 채운다(공급자
    // 값은 무시한다). x·y > 0이다.
    IntVec2 heightmapSize{};
    // 이 component가 읽는 heightmap texel의 내용 번호다. WorldIntegration이 갱신 사각형이 이
    // component의 영역과 겹칠 때만 올린다(공급자 값은 무시한다 — 45.2.12절). 그림자 캐시 서명과
    // voxel 바뀜 추적이 읽는다.
    uint32 heightmapRevision = 0;
    // weightmap UV scale·bias와 subsection offset(UE WeightmapUVScaleBias·WeightmapSubsectionOffset
    // — weightmap 텍스처는 머티리얼 파라미터다)이다.
    Vec4 weightmapScaleBias{1.0f, 1.0f, 0.0f, 0.0f};
    Vec2 weightmapSubsectionOffset{0.0f, 0.0f};
    // 구멍의 무게가 있는 weightmap 삽입 텍스처와 그 channel(R·G·B·A = 0–3)이다. 전역 거리장과
    // Radia 카드가 읽는다(37.5s절 RDD161 — 화면의 구멍은 머티리얼이 뚫는다). UV는 위
    // weightmapScaleBias·weightmapSubsectionOffset을 쓴다. null이면 구멍이 없는 것으로 본다.
    RenderTextureRef holeWeightmap;
    uint32 holeChannel = 0;
    // 그 weightmap에서 이 component가 읽는 영역의 내용 번호다. heightmapRevision처럼
    // WorldIntegration이 채운다. 구멍을 칠하면 거리장과 카드를 다시 만든다.
    uint32 holeRevision = 0;

    // --- 머티리얼 ---
    // 머티리얼 목록과 LOD마다 그 목록 번호(UE LODIndexToMaterialIndex — 수가 lastLodIndex + 1)다.
    // null 머티리얼은 엔진 기본 머티리얼로 그린다. 구멍이 있는 component는 구멍을 뚫는 머티리얼을
    // 목록에 넣는다(Terrain 14.7.1절). 지형 모듈은 비워 두고 WorldIntegration이 채운다.
    Span<const RenderMaterialId> materials;
    Span<const uint8> lodToMaterial;

    // --- Polyte(Terrain 16.6절) ---
    // 이 component가 든 묶음의 Polyte 메시 인스턴스다(RenderInstancePolyteOnly). null이거나 살아
    // 있지 않으면 heightmap으로만 그린다. 묶음의 모든 component가 같은 값을 가져야 한다. 그 메시를
    // Polyte로 그리는 view에서는 이 component를 그리지 않는다. 한쪽만 빠지는 view가 없어야 하므로
    // 메시와 component의 castShadow가 같고 둘 다 주 pass에 보이며 그리기 거리가 없어야 한다. 아니면
    // 묶음을 heightmap으로 그린다.
    RenderInstanceId polyteInstance;

    // --- LOD 설정(Terrain 3.1절 1의 결과 — UE FLandscapeRenderSystem LOD 값) ---
    // 기본값은 UE 지형 기본값(LOD0ScreenSize 0.5, LOD0DistributionSetting 1.25,
    // LODDistributionSetting 3, LODBlendRange 0.1)에서 나온 값이다(LandscapeRender.cpp:1547–1559).
    // LOD0² > LOD1² ≥ 0이고 분포² > 1이다(UE 나눔수 ≥ 1.01).
    float lod0ScreenSizeSquared = 0.25f;
    float lod1ScreenSizeSquared = 0.16f;
    float lodOnePlusDistributionScalarSquared = 9.0f;
    float lastLodScreenSizeSquared = 0.0f;
    // 마지막 LOD 번호(ceil(log2(subsection 정점 수)) − 1 이하)다.
    int32 lastLodIndex = 0;
    // component 강제 LOD(NoTerrainForcedLod = 없음 — 있으면 lastLodIndex와 같다, UE가 강제 LOD를
    // 마지막 LOD로 둔다)다.
    int32 forcedLod = NoTerrainForcedLod;
    // heightmap mip bias(스트리밍으로 빠진 앞 mip 수 — 정점 셰이더가 heightmap mip에서 뺀다)다.
    int32 lodBias = 0;
    // LOD 이음매 섞기 범위(UE InvLODBlendRange의 역수 — 0보다 크다, 레코드는 0.01 이상으로 쓴다)다.
    float lodBlendRange = 0.1f;

    // --- 마커 ---
    bool castShadow = true;
    // 그림자를 양면으로 드리우는가다(UE bCastShadowAsTwoSided — Renderer 53.3절).
    bool castShadowTwoSided = false;
    // 무엇이 달라졌을 때 가상 그림자를 다시 그리는가다(Docs/Design/VirtualShadows 13.3절). 지형에서
    // Static은 Rigid와 같다.
    RenderShadowCacheBehavior shadowCacheBehavior = RenderShadowCacheBehavior::Auto;
    // custom depth pass에 그리는가와 그때 쓰는 stencil 값, 쓰는 방식이다(Renderer 37.5s절 6).
    bool renderCustomDepth = false;
    uint8 customDepthStencilValue = 0;
    RenderStencilMask customDepthStencilMask = RenderStencilMask::Default;
    bool visibleInMainPass = true;
    // 광선 추적 장면에 넣는가다(UE bVisibleInRayTracing — Docs/Design/RayScene 4.11절).
    bool visibleInRayTracing = true;
    // decal을 받는가와 contact shadow를 드리우는가다(UE primitive 기본 decal 수신·지형 proxy
    // bCastContactShadow — 둘 다 기본 참, base pass 스텐실 기준 값·그리기 flag가 읽는다, 45.2.9절).
    bool receivesDecals = true;
    bool castContactShadow = true;
    // 전역 거리장에 넣는가다(UE bAffectDistanceFieldLighting — 37.5s절 3.1).
    bool affectDistanceFieldLighting = true;
    // 동적 간접 조명에 기여하는가다(UE bAffectDynamicIndirectLighting — 37.5s절 RDD168). 거짓이면
    // Radia 카드가 없고 경로 추적의 간접 광선에 보이지 않는다.
    bool affectDynamicIndirectLighting = true;
    // 장면에서 뚫린 자리로 그린다(UE ALandscapeProxy::bHoldout — Renderer 46.5절 HO2). view가
    // primitive alpha holdout을 켰을 때만 뜻이 있다.
    bool holdout = false;
    // 투명 머티리얼일 때 광원마다 볼륨 반투명 그림자를 드리운다(UE bCastVolumetricTranslucentShadow
    // ∧ 동적 그림자 시전 — Renderer 45.2.12절 TNR1d2).
    bool castVolumetricTranslucentShadow = false;
    // 투명·굴절·물의 그리기 순서 첫 키다(UE TranslucencySortPriority — 작은 값을 먼저 그린다,
    // 같으면 먼 것부터). 메시는 0이다.
    int32 translucencySortPriority = 0;
    // 편집 선택 표시다(RenderInstanceEditorSelectionMask 안의 비트 — SceneChangeList.h, 45.2.13절).
    // WorldIntegration이 채운다(공급자 값은 무시한다). 표시만 바뀌면 terrainEditorFlagUpdates로
    // 보낸다.
    uint32 editorFlags = 0;
    // 최대 그리기 거리(cm — 0 = 끝없음)다.
    double maxDrawDistance = 0.0;
    // 화면에 필요한 텍스처의 크기에 곱하는 값이다(UE StreamingDistanceMultiplier — 0 이상).
    // 텍스처의 사용을 적는 WorldIntegration이 읽고 렌더러는 읽지 않는다. 가상 텍스처의 페이지에
    // 필요한 크기에는 곱하지 않는다(Docs/Design/TextureStreaming 5.10.6절).
    float streamingDistanceMultiplier = 1.0f;

    // mip 사이 최대 높이 차(LOD 오차 bounds 보정 — UE MipToMipMaxDeltas)다.
    Span<const float> mipToMipMaxDeltas;

    // 높이 묶음마다 local 높이의 (최소, 최대)다(배치는 TerrainHeightBlocks.h — 45.2.12절).
    // voxel 점유가 표면이 지나는 자리만 잡는 데 쓴다. 비우면 component 상자 전체를 표면으로 본다.
    // 수는 0이거나 TerrainHeightBlockCount(componentSizeQuads)다. voxel 바뀜 추적은 이 값을
    // 비교하지 않는다: 높이가 바뀌면 heightmap 내용 번호(heightmapRevision)도 함께 올라야 한다.
    Span<const Vec2> heightBlocks;

    // --- 런타임 가상 텍스처(Docs/Design/VirtualTexture 6.4절과 8.1절) ---
    // 그려 넣을 가상 텍스처와 주 pass에서 빼는 방식이다. 최대 그리기 거리는 읽지 않는다.
    RenderPrimitiveVirtualTextureDesc virtualTexture;
    // 페이지에 쓸 LOD의 수에서 하나를 뺀 값이다(0–TerrainMaxVirtualTextureLods). 가장 거친 LOD부터
    // 센다.
    uint8 virtualTextureNumLods = 6;
    RenderTerrainVirtualTextureHeight virtualTextureHeight =
        RenderTerrainVirtualTextureHeight::Mesh;
    // 이 값 교체에서 고친 자리다. 추가할 때는 읽지 않는다.
    RenderTerrainVirtualTextureEdit virtualTextureEdit;
    // 이 component의 머티리얼이 읽는 weightmap이다. WorldIntegration이 고친 weightmap에서
    // virtualTextureEdit를 만들 때만 읽는다. 렌더러는 읽지 않는다.
    Span<const RenderTextureRef> weightmaps;
    // 머티리얼이 번호로 읽는 값이다(Docs/Design/Renderer 58.2절). 값만 바꿀 때는
    // SceneChangeList::terrainCustomPrimitiveDataUpdates를 쓴다. 렌더러는 행의 사본을 따로 갖고
    // RenderTerrainTable::Desc의 것은 비운다.
    Span<const float> customPrimitiveData;
};

struct RenderTerrainAdd {
    RenderTerrainId id;
    TerrainRenderDesc desc;
};

// 값 교체다(변환·LOD 설정·머티리얼·텍스처 참조 전체).
struct RenderTerrainUpdate {
    RenderTerrainId id;
    TerrainRenderDesc desc;
    // desc가 virtualTextureEdit 말고는 렌더러가 가진 값과 같은가다. 참이면 가상 텍스처의 페이지만
    // 다시 그리고, 정적 그림자와 광선 추적의 삼각형은 그대로 쓴다.
    bool onlyVirtualTextureEdit = false;
};

// 편집 선택 표시 교체다(TerrainRenderDesc::editorFlags — 다른 값은 그대로다).
struct RenderTerrainEditorFlagsUpdate {
    RenderTerrainId id;
    uint32 editorFlags = 0;
};

// custom primitive data만 통째로 바꾼다(다른 값은 그대로다 — Docs/Design/Renderer 58.2절). 비유한
// 값은 0이 되고 RenderMaxCustomPrimitiveData개 뒤는 버린다. 비면 모든 번호가 0이다.
struct RenderTerrainCustomPrimitiveDataUpdate {
    RenderTerrainId id;
    Span<const float> values;
};

// component가 든 묶음의 Polyte 메시만 바꾼다(TerrainRenderDesc::polyteInstance — 다른 값은
// 그대로다). 메시의 장면 인스턴스는 머티리얼이 바뀔 때마다 새로 만들어진다. 이 갱신은 component의
// 새 머티리얼을 기다리지 않고 그 추가와 같은 packet에 간다.
struct RenderTerrainPolyteUpdate {
    RenderTerrainId id;
    RenderInstanceId instance;
};

} // namespace rocks::render
