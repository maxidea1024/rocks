#pragma once

#include <Base/Compiler.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/OrderedMap.h>
#include <Core/Guid.h>
#include <Core/Math/IntVector.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Meta/Annotations.h>
#include <Object/EditChange.h>
#include <Object/ObjectRefs.h>
#include <Terrain/Actors/TerrainSharedRenderSettings.h>
#include <Terrain/Actors/TerrainTargetLayerSettings.h>
#include <World/Actor.h>
#include <World/Lights/LightingChannels.h>
#include <World/Primitives/PrimitiveTypes.h>
#include <World/SceneComponent.h>

namespace rocks {

// 지형 Actor의 공통 바탕이다(Docs/Design/Terrain 2.2절·2.5절, TN2b 세부 — UE ALandscapeProxy,
// L/Classes/LandscapeProxy.h). 주인 Terrain과 격자 한 칸 TerrainRegion이 이것을 잇는다. 선언 root
// SceneComponent 아래 TerrainComponent들이 sectionBase 차이만큼 놓인다.
//
// 공유 속성(2.5절)은 상속(주인 값을 region이 그대로 받는다)과 덮어쓰기 가능(region이 바꿀 수
// 있다)으로 나뉜다. 그 표와 region 복사는 TerrainSharedProperties(TN2b2)가 갖는다. 이 단계가 들이지
// 않은 2.5절 값(머티리얼·충돌·내비게이션·grass·쿠킹 빼기)은 쓰는 단계가 더한다.
//
// component 목록은 따로 두지 않는다 — Actor의 소유 component 목록에서 TerrainComponent만 고른다
// (TerrainComponents). 그림자·custom depth·조명 채널·최대 그리기 거리 값은 component에 그대로
// 들어간다 (등록 때와, 에디터 데이터 빌드에서 이 Actor를 편집하거나 undo·redo한 뒤 — UE
// UpdatedSharedPropertiesFromActor).
//
// 사용 예:
//   auto terrain = world.SpawnActor<Terrain>();
//   auto component = world.AddComponent<TerrainComponent>(terrain.Value());
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS(Abstract)
class ROCKS_TERRAIN_API TerrainProxy : public Actor {
    ROCKS_GENERATED_BODY()

public:
    // 새 지형의 크기 기본이다(UE 새 지형 화면 기본 — 63 quad·subsection 하나).
    static constexpr int32 DefaultComponentSizeQuads = 63;
    static constexpr int32 DefaultSubsectionSizeQuads = 63;
    static constexpr int32 DefaultNumSubsections = 1;

    explicit TerrainProxy(Allocator& allocator) noexcept;
    ~TerrainProxy() noexcept override;

    // 같은 지형의 모든 proxy가 공유하는 식별자다(UE LandscapeGuid — 상속).
    ROCKS_PROPERTY()
    Guid terrainGuid;

    // 지형 quad 좌표에서 이 Actor 원점이다(UE SectionBase — 공유 속성 아님, 주인은 보통 (0, 0)).
    ROCKS_PROPERTY()
    IntVec2 sectionBase{};

    // component 크기다(UE ComponentSizeQuads·SubsectionSizeQuads·NumSubsections — 상속,
    // TerrainSizing 규칙).
    ROCKS_PROPERTY()
    int32 componentSizeQuads = DefaultComponentSizeQuads;

    ROCKS_PROPERTY()
    int32 subsectionSizeQuads = DefaultSubsectionSizeQuads;

    ROCKS_PROPERTY()
    int32 numSubsections = DefaultNumSubsections;

    // 쓸 수 있는 가장 낮은 LOD다(UE MaxLODLevel — −1은 제한 없음, 상속).
    ROCKS_PROPERTY(Edit, Category = "LOD", DisplayName = "Max LOD Level",
                   Help = "Max LOD level to use when rendering, -1 means the max available.")
    int32 maxLodLevel = -1;

    // LOD 0을 쓰는 화면 크기다(UE LOD0ScreenSize, 0.1–10 — 상속).
    ROCKS_PROPERTY(Edit, Category = "LOD Distribution", DisplayName = "LOD 0 Screen Size",
                   Min = 0.1, Max = 10, Help = "The screen size for the first LOD to use.")
    float lod0ScreenSize = 0.5f;

    // LOD 0의 거리 배율이다(UE LOD0DistributionSetting, 1–10 — 상속).
    ROCKS_PROPERTY(Edit, Category = "LOD Distribution", DisplayName = "LOD 0", Min = 1, Max = 10,
                   Help = "Specifies the LOD 0 distribution.")
    float lod0DistributionSetting = 1.25f;

    // 나머지 LOD의 거리 배율이다(UE LODDistributionSetting, 1–10 — 상속).
    ROCKS_PROPERTY(Edit, Category = "LOD Distribution", DisplayName = "Other LODs", Min = 1,
                   Max = 10, Help = "Specifies the distribution for the other LODs.")
    float lodDistributionSetting = 3.0f;

    // LOD를 함께 계산하는 지형 묶음 키다(UE LODGroupKey — 0은 묶음 없음, 상속, TND16).
    ROCKS_PROPERTY(Edit, Category = "LOD", Advanced, DisplayName = "LOD Group Key",
                   Help = "Terrains with the same non-zero key compute their LODs together.")
    uint32 lodGroupKey = 0;

    // LOD 사이 섞기 범위다(UE LODBlendRange, 0.01–1 — 상속).
    ROCKS_PROPERTY(Edit, Category = "LOD Distribution", DisplayName = "Blend Range", Min = 0.01,
                   Max = 1, Help = "Blend range between LODs.")
    float lodBlendRange = 0.1f;

    // 칠 layer 이름 → 설정이다(UE TargetLayers — 상속).
    ROCKS_PROPERTY(Edit, Category = "Target Layers",
                   Help = "Paint layers of this terrain, by name.")
    OrderedMap<Name, TerrainTargetLayerSettings> targetLayers;

    // 그림자를 드리우는지다(UE CastShadow — 덮어쓰기 가능). 아래 다섯은 이것이 참일 때만 뜻이 있다.
    ROCKS_PROPERTY(Edit, Category = "Lighting",
                   Help = "Whether the terrain components cast a shadow.")
    bool castShadow = true;

    ROCKS_PROPERTY(Edit, Category = "Lighting", Advanced, DisplayName = "Dynamic Shadow",
                   Help = "Whether the terrain casts shadows from dynamic shadowing.")
    bool castDynamicShadow = true;

    ROCKS_PROPERTY(Edit, Category = "Lighting", Advanced, DisplayName = "Contact Shadow",
                   Help = "Whether the terrain casts contact shadows.")
    bool castContactShadow = true;

    ROCKS_PROPERTY(Edit, Category = "Lighting", Advanced, DisplayName = "Far Shadow",
                   Help = "Whether the terrain renders into the far shadow cascades.")
    bool castFarShadow = true;

    ROCKS_PROPERTY(Edit, Category = "Lighting", Advanced, DisplayName = "Hidden Shadow",
                   Help = "Whether the terrain casts shadows even when hidden.")
    bool castHiddenShadow = false;

    ROCKS_PROPERTY(Edit, Category = "Lighting", Advanced, DisplayName = "Shadow Two Sided",
                   Help = "Whether the terrain casts shadows as if its material were two sided.")
    bool castShadowAsTwoSided = false;

    // 조명 채널이다(UE LightingChannels — 덮어쓰기 가능).
    ROCKS_PROPERTY(Edit, Category = "Lighting", Advanced,
                   Help = "Lighting channels the terrain is affected by.")
    LightingChannels lightingChannels{};

    // custom depth pass에 그리는지와 그 stencil 값이다(UE bRenderCustomDepth·
    // CustomDepthStencilWriteMask·CustomDepthStencilValue — 덮어쓰기 가능, 값은 0–255).
    ROCKS_PROPERTY(Edit, Category = "Rendering", Advanced, DisplayName = "Render CustomDepth Pass",
                   Help = "Whether the terrain is rendered in the custom depth pass.")
    bool renderCustomDepth = false;

    ROCKS_PROPERTY(Edit, Category = "Rendering", Advanced,
                   Help = "Mask used for stencil buffer writes in the custom depth pass.")
    RendererStencilMask customDepthStencilWriteMask = RendererStencilMask::Default;

    ROCKS_PROPERTY(Edit, Category = "Rendering", Advanced,
                   DisplayName = "CustomDepth Stencil Value", Min = 0, Max = 255,
                   Help = "Stencil value written in the custom depth pass.")
    int32 customDepthStencilValue = 0;

    // 설계 최대 그리기 거리(cm, 0 = 제한 없음)다(UE LDMaxDrawDistance — 덮어쓰기 가능).
    ROCKS_PROPERTY(Edit, Category = "Rendering", Advanced,
                   DisplayName = "Desired Max Draw Distance", Min = 0, Units = "Centimeters",
                   Help = "Maximum draw distance of the terrain components (0 means no limit).")
    float maxDrawDistance = 0.0f;

    // bounds의 Z 넓힘(cm)이다(UE Negative·PositiveZBoundsExtension — 덮어쓰기 가능, world position
    // offset으로 모양을 바꾸는 머티리얼용).
    ROCKS_PROPERTY(Edit, Category = "Terrain", Units = "Centimeters",
                   Help = "Extends the terrain bounds downward.")
    float negativeZBoundsExtension = 0.0f;

    ROCKS_PROPERTY(Edit, Category = "Terrain", Units = "Centimeters",
                   Help = "Extends the terrain bounds upward.")
    float positiveZBoundsExtension = 0.0f;

#if ROCKS_WITH_EDITOR_DATA
    // component 하나에 칠할 수 있는 칠 layer 수 상한이다(UE MaxPaintedLayersPerComponent — 0은 상한
    // 없음, 덮어쓰기 가능, 에디터 전용).
    ROCKS_PROPERTY(EditorOnly, Edit, Category = "Terrain", Min = 0,
                   Help = "Maximum number of paint layers painted on one component (0 means no "
                          "limit).")
    int32 maxPaintedLayersPerComponent = 0;
#endif

    // 선언 root(UE RootComponent)의 handle이다. SpawnActor부터 있고 파괴되면 null이다.
    ObjectHandle SceneRootHandle() const noexcept {
        return sceneRoot.Handle();
    }

    // component에 넣을 렌더 값이다(위 그림자·조명 채널·custom depth·최대 그리기 거리).
    TerrainSharedRenderSettings SharedRenderSettings() const noexcept;

    // 소유 component 중 파괴 대기가 아닌 TerrainComponent를 소유 순서로 out에 담는다(먼저 비운다 —
    // 등록을 거부당한 component는 파괴 대기라 빠진다). 이 Actor의 Borrow 범위(World::With 안)에서
    // 부른다. 오류: World에 붙지 않음 InvalidArgument, 할당 실패 OutOfMemory(out은 빈다).
    // 예: Array<ObjectHandle> components(allocator); (void)proxy.TerrainComponents(components);
    Result<void> TerrainComponents(Array<ObjectHandle>& out) const noexcept;

    // 렌더 값을 모든 TerrainComponent에 넣는다(UE PostEditChangeProperty의 component 갱신). 이
    // Actor의 Borrow 범위에서 부른다. 오류: TerrainComponents의 오류, 첫 넣기
    // 실패(TerrainSharedRenderSettings:: ApplyTo — 나머지 component에도 넣어 본다).
    Result<void> PushSharedRenderSettings() noexcept;

protected:
    ROCKS_PROPERTY(Subobject, Root) ObjectRef<SceneComponent> sceneRoot;

private:
#if ROCKS_WITH_EDITOR_DATA
    // 편집·undo 뒤 렌더 값을 component에 다시 넣는다(component 값은 Transaction이 기록하지 않는다).
    void AfterEdit(const EditChange& change) noexcept;
    void AfterUndo(const UndoEvent& event) noexcept;
#endif
};

} // namespace rocks
