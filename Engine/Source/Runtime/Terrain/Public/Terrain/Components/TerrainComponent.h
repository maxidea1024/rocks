#pragma once

#include <Base/Compiler.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Error.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Shapes.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Material/MaterialBase.h>
#include <Meta/Annotations.h>
#include <Object/EditChange.h>
#include <Object/SoftObjectRef.h>
#include <Terrain/Components/TerrainWeightmapAllocation.h>
#include <Terrain/Edit/TerrainComponentEditData.h>
#include <Terrain/Grass/TerrainGrassMap.h>
#include <Terrain/Grass/TerrainGrassTypeTable.h>
#include <Terrain/Grass/TerrainNamedGrassType.h>
#include <Terrain/Layers/TerrainLayerInfo.h>
#include <Terrain/Render/TerrainEditorDisplayState.h>
#include <Terrain/Render/TerrainHeightmapSlot.h>
#include <Terrain/Render/TerrainPerLodMaterial.h>
#include <Terrain/Render/TerrainMaterialParameterValue.h>
#include <Terrain/Render/TerrainRenderState.h>
#include <Terrain/Render/TerrainWeightmaps.h>
#include <Terrain/TerrainSizing.h>
#include <World/Primitives/PrimitiveComponent.h>

namespace rocks {

class CookedLevelDataReader;
class NativeEditDataReader;
class NativeEditDataWriter;
class RenderTerrainScene;

// 지형 component 하나다(Docs/Design/Terrain 2.3절 테이블·2.2절 TN2b 세부 — UE ULandscapeComponent,
// L/Classes/LandscapeComponent.h). TerrainProxy(주인 Terrain 또는 TerrainRegion)의 root 아래
// (sectionBase − proxy sectionBase) quad 자리에 놓인다.
//
// 렌더(3.10.2절): Render 상태가 지형 렌더 접점(World::GetRenderTerrainScene)에 heightmap과 값을
// 보낸다. heightmap 자리(SetHeightmapSlot)·접점·렌더 연결 가운데 하나라도 없거나 숨었으면 보내지
// 않는다(정상이다). 보내기가 실패하면 Error 하나를 남기고 보내지 않은 상태로 두며, 다음 값 변경이나
// 자료 갱신이 다시 보낸다. 머티리얼 값을 되풀이해 주어 다시 보내는 동안의 같은 오류는 한 번만
// 알린다. 필드를 코드로
// 직접 바꿨으면 ResendRenderValues를 부른다(편집·undo· transform 변경은 스스로 부른다).
//
// 생성 기본은 UE 생성자와 같다: Mobility Static, occluder, cull distance volume 무시, 반투명 정렬
// −1, overlap 사건 없음, 충돌 profile NoCollision(충돌은 짝 TerrainCollisionComponent — 4.6절).
//
// 등록(OnRegister) 규칙: 주인이 TerrainProxy가 아니거나 크기 셋이 TerrainSizing 검사를 못 넘거나
// 주인과 다르면 InvalidArgument(Error 로그)로 거부한다. 부모가 없으면 주인 root에 붙이고, 다른
// 부모에 붙어 있으면 InvalidArgument(Error 로그)로 거부한다. 상대 transform이 (sectionBase − proxy
// sectionBase, 0)·회전 0·scale 1이 아니면 고치고 Warning을 남긴다. 에디터 데이터 빌드에서는 주인의
// 렌더 값(TerrainSharedRenderSettings)을 넣는다 — 값 하나가 거부되면 Error 로그만 남기고 등록은
// 계속한다. 거부된 component는 World가 파괴 대기로 둔다(Actor spawn은 성공한다).
//
// 편집 소스(TerrainComponentEditData)은 리플렉션 밖 소유 값이고 에디터 데이터 빌드에서만 채워진다
// (2.3절) — component가 없어지면 함께 해제된다.
//
// 사용 예(sectionBase를 등록 전에 정하려면 주인을 지연 spawn한다):
//   auto terrain = world.SpawnActorDeferred<Terrain>();
//   auto component = world.AddComponent<TerrainComponent>(terrain.Value());
//   // component의 sectionBase를 정한 뒤 world.FinishSpawning(terrain.Value()) — 등록이 root에
//   붙인다
//
// 스레드: World의 게임 스레드 전용이다.
// 가상 텍스처 값은 주인 Actor의 것을 쓰므로 자기 필드를 숨긴다(Docs/Design/VirtualTexture 8.1절).
ROCKS_CLASS(DisplayName = "Terrain", HiddenInPicker,
            HideFields = "virtualTextures;virtualTextureLodBias;virtualTextureCullMips;"
                         "virtualTextureMinCoverage;virtualTextureMainPass")
class ROCKS_TERRAIN_API TerrainComponent : public PrimitiveComponent {
    ROCKS_GENERATED_BODY()

public:
    // 클래스 기본 충돌 profile이다(UE ULandscapeComponent 생성자 NoCollision — 충돌은 짝
    // TerrainCollisionComponent가 맡는다).
    static constexpr const char* TerrainComponentCollisionProfileName = "NoCollision";

    explicit TerrainComponent(Allocator& allocator) noexcept;
    ~TerrainComponent() noexcept override;

    StringView DefaultCollisionProfileName() const noexcept override {
        return StringView(TerrainComponentCollisionProfileName);
    }

    // 지형 전체 quad 좌표에서 이 component의 시작점이다(UE SectionBaseX·SectionBaseY).
    ROCKS_PROPERTY()
    IntVec2 sectionBase{};

    // 크기 셋이다(UE ComponentSizeQuads·SubsectionSizeQuads·NumSubsections — 주인과 같아야 한다).
    ROCKS_PROPERTY()
    int32 componentSizeQuads = TerrainSizing::DefaultComponentSizeQuads;

    ROCKS_PROPERTY()
    int32 subsectionSizeQuads = TerrainSizing::DefaultSubsectionSizeQuads;

    ROCKS_PROPERTY()
    int32 numSubsections = TerrainSizing::DefaultNumSubsections;

    // 칠 layer의 weightmap 자리다(UE WeightmapLayerAllocations — 2.4절 렌더 데이터 규칙 6).
    ROCKS_PROPERTY()
    Array<TerrainWeightmapAllocation> weightmapLayerAllocations;

    // component 로컬 bounds다(UE CachedLocalBox — 2.4절 렌더 데이터 규칙 7, Z 넓힘은 넣지 않는다).
    ROCKS_PROPERTY()
    Box<double> cachedLocalBox{};

    // LOD 오차 테이블이다(UE MipToMipMaxDeltas — 2.4절 렌더 데이터 규칙 8).
    ROCKS_PROPERTY()
    Array<double> mipToMipMaxDeltas;

    // grass map의 이름마다 놓을 grass 종류다(6.8.2절 — UE GrassTypes). map과 함께 저장되고
    // StoreGrassMap과 SetGrassTypes가 바꾼다. 직접 고치지 않는다: GrassTypes()의 테이블이 이 값에서
    // 나온다.
    ROCKS_PROPERTY()
    Array<TerrainNamedGrassType> grassTypes;

    // 강제 LOD다(UE ForcedLOD — −1은 강제하지 않음).
    ROCKS_PROPERTY(Edit, Category = "Terrain Component", DisplayName = "Forced LOD",
                   Help = "Forced LOD level to use when rendering (-1 means not forced).")
    int32 forcedLod = -1;

    // 이 component만 쓰는 머티리얼이다(UE OverrideMaterial — 비면 proxy 머티리얼).
    ROCKS_PROPERTY(Edit, Category = "Terrain Component", DisplayName = "Override Material",
                   Help = "Material used by this component instead of the terrain material.")
    SoftObjectRef<MaterialBase> overrideMaterial;

    // 구멍을 칠했을 때 이 component만 쓰는 머티리얼이다(UE OverrideHoleMaterial — 비면 proxy의
    // terrainHoleMaterial).
    ROCKS_PROPERTY(Edit, Category = "Terrain Component", Advanced,
                   DisplayName = "Override Hole Material",
                   Help = "Material used by this component instead of the terrain hole material "
                          "when it has holes.")
    SoftObjectRef<MaterialBase> overrideHoleMaterial;

    // 이 component의 LOD별 머티리얼이다(UE PerLODOverrideMaterials — 위 overrideMaterial보다 먼저
    // 본다).
    ROCKS_PROPERTY(
        Edit, Category = "Terrain Component", Advanced, DisplayName = "Per LOD Override Materials",
        Help = "Materials that replace this component's material at specific LOD levels.")
    Array<TerrainPerLodMaterial> perLodOverrideMaterials;

    // LOD 치우침이다(UE LODBias). render::TerrainRenderDesc::lodBias(스트리밍으로 빠진 heightmap
    // mip 수)와 다른 값이고 렌더로 보내지 않는다.
    ROCKS_PROPERTY(Edit, Category = "Terrain Component", DisplayName = "LOD Bias",
                   Help = "LOD level bias to use when rendering.")
    int32 lodBias = 0;

    // bounds의 Z 넓힘(cm)이다(UE Negative·PositiveZBoundsExtension — component 덮어쓰기).
    ROCKS_PROPERTY(Edit, Category = "Terrain Component", Units = "Centimeters",
                   Help = "Extends this component's bounds downward.")
    float negativeZBoundsExtension = 0.0f;

    ROCKS_PROPERTY(Edit, Category = "Terrain Component", Units = "Centimeters",
                   Help = "Extends this component's bounds upward.")
    float positiveZBoundsExtension = 0.0f;

#if ROCKS_WITH_EDITOR_DATA
    // 칠 제한이 Component Allow List일 때 이 component에 칠할 수 있는 칠 layer다(UE LayerAllowList
    // — Docs/Design/Terrain 8.10.2절). 비어 있어도 병합 결과에 이미 보이는 칠 layer는 칠할 수 있다.
    // 편집 도구만 읽고 화면에는 듣지 않는다. 코드에서는 ChangeTerrainLayerAllowList로 바꾼다.
    ROCKS_PROPERTY(EditorOnly, Edit, Category = "Terrain Component", Advanced,
                   DisplayName = "Layer Allow List",
                   Help = "Paint layers that may be painted on this component when the paint "
                          "tool's Painting Restriction is Component Allow List.")
    Array<SoftObjectRef<TerrainLayerInfo>> layerAllowList;
#endif

    // 주인 proxy 원점에서 이 component의 상대 위치(quad 단위 — 주인 scale 전)다: (sectionBase −
    // proxySectionBase, 0).
    // 예: TerrainComponent::ExpectedRelativeLocation({63, 0}, {0, 0}) == Vec3d(63, 0, 0).
    static Vec3d ExpectedRelativeLocation(IntVec2 sectionBase, IntVec2 proxySectionBase) noexcept;

    // 렌더 자료 자리다(heightmap이 null이면 자료가 없다).
    const TerrainHeightmapSlot& HeightmapSlot() const noexcept {
        return heightmapSlot_;
    }

    // slot을 이 component에 넣을 수 있는지다. 오류 InvalidArgument: mip 수가 subsection 크기와 다름
    // (log2(subsectionSizeQuads + 1) + 1), 영역이 텍스처 밖, LOD 오차 수나 높이 묶음 수가 다름.
    // 자료를 비우는 slot(heightmap null)은 늘 성공이다.
    Result<void> ValidateHeightmapSlot(const TerrainHeightmapSlot& slot) const noexcept;

    // 렌더 자료 자리를 바꾸고 다시 보낸다. 옛 heightmap은 렌더 장면이 새 값을 받은 뒤 놓인다. 여러
    // component를 함께 바꿀 때는 TerrainProxy::SetRenderData를 쓴다. 오류(아무것도 바뀌지 않는다):
    // ValidateHeightmapSlot의 오류.
    Result<void> SetHeightmapSlot(TerrainHeightmapSlot&& slot) noexcept;

    // 그리는 weightmap 묶음이다(null이면 칠 layer 없이 그린다 — 14.7.2절).
    const SharedPtr<const TerrainWeightmaps>& Weightmaps() const noexcept {
        return weightmaps_;
    }

    // weightmaps를 이 component에 넣을 수 있는지다. 오류 InvalidArgument: 텍스처의 크기나 mip 수가
    // component의 영역과 다름. null은 늘 성공이다.
    Result<void> ValidateWeightmaps(const TerrainWeightmaps* weightmaps) const noexcept;

    // weightmap 묶음을 바꾸고 다시 보낸다. 새 조합 머티리얼이 준비될 때까지 옛 묶음으로 그린다.
    // 여러 component를 함께 바꿀 때는 TerrainProxy::SetWeightmaps를 쓴다. 오류(아무것도 바뀌지
    // 않는다): ValidateWeightmaps의 오류.
    Result<void> SetWeightmaps(SharedPtr<const TerrainWeightmaps> weightmaps) noexcept;

    // heightmap 자리와 weightmap 묶음을 함께 바꾸고 한 번만 다시 보낸다. 오류(아무것도 바뀌지
    // 않는다): 위 두 검사의 오류.
    Result<void> SetRenderData(TerrainHeightmapSlot&& slot,
                               SharedPtr<const TerrainWeightmaps> weightmaps) noexcept;

    // grass를 놓을 weight와 높이다(6.8.2절 — UE GrassData). 없으면 null이고 grass가 없다. 에디터
    // 데이터가 있으면 거기 저장된 것이고, 아니면 SetGrassMap으로 넣은 것이다.
    const SharedPtr<const TerrainGrassMap>& GrassMap() const noexcept {
#if ROCKS_WITH_EDITOR_DATA
        if (editData_) {
            return editData_->grass.map;
        }
#endif

        return grassMap_;
    }

    // 에디터 데이터가 없는 component(쿠킹한 레벨)의 grass map을 바꾼다. null은 grass를 없앤다. 다음
    // Tick부터 새 map으로 놓고, 다 놓일 때까지 앞의 grass를 보인다. 오류(바뀌지 않는다): 크기가 이
    // component와 다름 InvalidArgument.
    Result<void> SetGrassMap(SharedPtr<const TerrainGrassMap> map) noexcept;

#if ROCKS_WITH_EDITOR_DATA
    // 새로 만든 grass map과 생성 키, 그 map의 이름마다 놓을 grass 종류를 한 번에 넣는다(6.8.2절).
    // 저장하면 함께 저장된다. 빈 값 둘을 주면 grass를 없앤다. 오류(바뀌지 않는다): 편집 소스가 없음
    // NotFound, map이나 collision의 크기가 다름과 map 없는 collision은 InvalidArgument,
    // SetGrassTypes의 오류.
    //
    // 사용 예:
    //   auto stored = component.StoreGrassMap({key, placement, map}, Move(types));
    Result<void> StoreGrassMap(TerrainStoredGrassMap&& stored,
                               Array<TerrainNamedGrassType>&& types) noexcept;
#endif

    // grassTypes 필드에서 만든 이름 → 종류 테이블이다(6.8.4절). 등록할 때와 값을 넣을 때 만든다.
    // null이면 grass를 놓지 않는다.
    const SharedPtr<const TerrainGrassTypeTable>& GrassTypes() const noexcept {
        return grassTypes_;
    }

    // grassTypes 필드를 바꾼다. 이름은 이 component의 Registry가 쓰는 pool의 것이다. World 밖
    // component는 값만 들고 있다가 등록할 때 테이블을 만든다. 오류(바뀌지 않는다): 빈 이름
    // InvalidArgument, 겹치는 이름 AlreadyExists, 이름 pool이 없는 World NotReady, 할당 실패.
    Result<void> SetGrassTypes(Array<TerrainNamedGrassType>&& types) noexcept;

    // 이 component 영역의 높이만 바꾼다(편집 붓 — 3.10.3절 부분 갱신). mips는 영역의 mip
    // 사슬(BGRA8, 꽉 찬 행)이고 localBox·mipToMipMaxDeltas·heightBlocks는 그 높이에서 나온 값이다.
    //
    // 오류: 자료 자리가 없음 NotFound, 사슬 byte 수·LOD 오차 수·높이 묶음 수가 다름
    // InvalidArgument(둘 다 아무것도 바뀌지 않는다). 렌더 텍스처 올리기 실패는 그 오류다 — 값은 새
    // 값이고 렌더 텍스처는 섞인 상태이므로 부른 쪽이 같은 갱신을 다시 예약한다.
    //
    // 사용 예:
    //   auto updated = component.UpdateHeightmap(mips.View(), box, deltas.View(),
    //                                            blocks.View());
    Result<void> UpdateHeightmap(Span<const uint8> mips, const Box<double>& localBox,
                                 Span<const float> mipToMipMaxDeltas,
                                 Span<const Vec2> heightBlocks) noexcept;

    // 지금 값(필드·주인 proxy 값·transform·콘솔 변수·렌더 자료)을 렌더 장면에 다시 보낸다. 보낸
    // component는 그 자리에서 값을 바꾸고, 보내지 않은 component는 다음 PreRender에 Render 상태를
    // 다시 만든다. 등록 전이면 bounds만 버린다.
    void ResendRenderValues() noexcept;

    // 렌더 장면에 보낸 상태인지다(숨음·자료 없음·실패면 거짓). 렌더 연결이 떨어지면 다음 보내기나
    // Render 상태 다시 만들기까지 참으로 남는다.
    bool IsRenderSent() const noexcept {
        return renderState_.IsSent();
    }

    // 지금 렌더 연결에 보낸 이 component의 handle이다(RenderTerrainScene::AddComponent가 준 것).
    // 보내지 않았거나 연결이 바뀌었으면 null이다. 다음 보내기나 Render 상태 다시 만들기까지 쓴다.
    //
    // 사용 예(지형 에디터의 grass map):
    //   auto request = scene->RequestGrassMap(component.RenderSceneComponent(), wanted);
    SlotHandle RenderSceneComponent() const noexcept;

    // 높이 자료가 있으면 장면에 보낼 것이 있다. 보내기에 실패한 것은 기다려도 오지 않는다.
    SceneRowRef SceneRow() const noexcept override;

    // 그리는 런타임 머티리얼이다(UE GetMaterialInstanceDynamic). index는 원본 머티리얼 목록
    // (TerrainCombinations::sources)의 번호이고, LOD 머티리얼을 따로 두지 않았으면 0 하나다. 주인의
    // useDynamicMaterialInstance가 꺼졌거나 그리지 않거나 번호가 밖이면 null이다. 이 번호에 직접
    // 넣은 값은 instance를 새로 만들면 사라진다(조합·텍스처 변경, 숨기기, 마커 끄기, proxy 값
    // 지우기, 값을 넣지 못한 뒤의 복구). 남아야 할 값은
    // TerrainProxy::SetTerrainMaterialScalarParameterValue 등으로 준다.
    RuntimeMaterialId RuntimeMaterial(int32 index) const noexcept;

    // 그리는 머티리얼의 수와 그 하나다. RuntimeMaterial과 달리 useDynamicMaterialInstance를 보지
    // 않는다. 값을 바꾸지 않고 무엇으로 그리는지 물을 때 쓴다(에디터의 상태 행 —
    // Docs/Design/VirtualTexture 9.1.3절). 그리지 않으면 0개다. 엔진 기본 머티리얼로 그리거나
    // 번호가 밖이면 null이다.
    usize RenderMaterialCount() const noexcept {
        return renderState_.materials.Size();
    }

    RuntimeMaterialId RenderMaterial(usize index) const noexcept {
        return index < renderState_.materials.Size() ? renderState_.materials[index].material
                                                     : RuntimeMaterialId{};
    }

    // 이 component가 든 묶음을 Polyte로 그릴 메시 component를 정한다(Docs/Design/Terrain 16.7절 —
    // RenderTerrainScene::SetPolyteMesh). null이면 heightmap으로만 그린다. TerrainPolyteSystem만
    // 부른다. component가 값을 기억해 두었다가 렌더 장면에 새로 들어갈 때 다시 보낸다. 저장하지
    // 않고, 등록이 풀리면 잊는다. 오류(앞 메시 그대로): 할당 실패.
    Result<void> SetPolyteMesh(ObjectHandle mesh) noexcept;

    ObjectHandle PolyteMesh() const noexcept {
        return polyteMesh_;
    }

#if ROCKS_WITH_EDITOR_DATA
    // 에디터 viewport에만 보이는 표시를 바꾼다(Docs/Design/Renderer 45.2.14절 — 붓, 선택 영역, 보기
    // 모드). 값의 뜻은 RenderTerrainScene::SetEditorDisplay와 같다. component가 값을 기억해
    // 두었다가 렌더 장면에 새로 들어갈 때(보이기, 연결 바뀜) 다시 보낸다. 저장하지 않고 undo에도
    // 들어가지 않는다. 런타임 머티리얼은 표시를 바꾸거나 component가 사라질 때까지 부르는 쪽이
    // 잡는다.
    //
    // 오류(앞 표시 그대로): null 머티리얼 InvalidArgument, 이 World가 모르는 런타임 머티리얼
    // NotFound(그리고 있을 때), 할당 실패. 다시 보내기가 실패하면 Error를 남기고 표시 없이 그린다.
    //
    // 사용 예:
    //   const SceneTerrainOverlay brush[] = {{SceneMaterialRef(brushMaterial)}};
    //   component.SetEditorDisplay({}, brush);
    //   component.SetEditorDisplay({}, {});
    Result<void> SetEditorDisplay(Span<const SceneMaterialRef> baseMaterials,
                                  Span<const SceneTerrainOverlay> overlays) noexcept;

    // 기억하는 편집 표시다.
    const TerrainEditorDisplayState& EditorDisplay() const noexcept {
        return editorDisplay_;
    }
#endif

    // 바뀐 proxy 값 하나를 그리고 있는 머티리얼에 넣는다(TerrainProxy가 부른다). previousRevision은
    // 바뀌기 전의 번호다. 그 번호까지 넣은 상태가 아니거나 넣지 못하면 모두 다시 보낸다.
    void ApplyMaterialParameter(const TerrainMaterialParameterValue& value, uint64 previousRevision,
                                uint64 revision) noexcept;

    // 그리고 있는 머티리얼이 proxy 값의 revision번까지 넣은 상태가 아니면 다시
    // 보낸다(TerrainProxy가 부른다). 보내야 하는데 앞서 실패한 component도 다시 보낸다.
    void SyncMaterialParameters(uint64 revision) noexcept;

    // UE ULandscapeComponent::CalcBounds다: 로컬 상자를 옮긴 뒤 world Z를 component 값과 proxy 값의
    // 합만큼 넓힌다. 렌더 자료가 있으면 그 상자, 없으면 cachedLocalBox다.
    ComponentBounds CalcBounds(const Transform& world) const noexcept override;

#if ROCKS_WITH_EDITOR_DATA
    // 편집 소스이다(없으면 null — 만들기·열기가 SetEditData로 넣는다). 포인터는 다음 SetEditData·
    // ResetEditData·component 해제까지 유효하다.
    TerrainComponentEditData* EditData() noexcept {
        return editData_.Get();
    }

    const TerrainComponentEditData* EditData() const noexcept {
        return editData_.Get();
    }

    // 편집 소스를 넘겨받는다(있던 것은 해제). 오류: 소스의 componentSizeQuads가 이 component와
    // 다르면 InvalidArgument, 할당 실패 OutOfMemory(둘 다 넘긴 값은 바뀌지 않는다). 지형 색인에
    // 든 component면 그 지형의 World 질의 묶음을 버린다(2.7절 TN2c2b — 다음 질의가 새 소스로
    // 다시 만든다).
    // 예: (void)component.SetEditData(Move(created.Value()));
    Result<void> SetEditData(TerrainComponentEditData&& data) noexcept;

    // 편집 소스를 해제한다(World 질의 묶음은 SetEditData와 같이 버린다).
    void ResetEditData() noexcept;

    // 구조 스냅샷·복제의 편집 소스 hook 짝이다(Docs/Design/Terrain 2.3절 "구조 스냅샷·복제" —
    // TNR15, <Object/NativeEditData.h>). 리플렉션 밖 편집 소스를 삭제 undo 스냅샷·Tryout World
    // 복제·복제 명령이 싣게 한다(UE ULandscapeComponent::Serialize 대응). 직접 부르지 않는다 —
    // AppendNativeEditData·ApplyNativeEditData가 부른다.
    //
    // 쓰기: 편집 소스를 TerrainEditDataFormat byte 그대로 붙인다. 앞부분의 주인은 이 component의
    // 지형 GUID와 sectionBase다. 용도(Undo·Tryout·Duplicate)와
    // 관계없이 같은 byte이고, 편집 소스가 없으면 아무것도 붙이지 않는다. 오류(아무것도 붙이지
    // 않는다): TryWrite의 오류(Validate 실패 InvalidArgument, uint32를 넘는 항목 수 Overflow,
    // 할당 OutOfMemory)와 writer의 할당 실패.
    Result<void> WriteNativeEditData(NativeEditDataWriter& out) const noexcept;

    // 읽기: 0 byte면 편집 소스를 비우고 성공이다. 아니면 TryRead한 값을 SetEditData로 넣는다.
    // 오류(편집 소스를 비운다 — 형이 정한 빈 상태): TryRead의 오류(손상 CorruptData, 새 판
    // Unsupported, 할당 OutOfMemory)와 SetEditData의 오류(크기가 이 component와 다름
    // InvalidArgument, 할당 OutOfMemory). 로그는 부르는 쪽이 남긴다. byte는 읽는 동안만 쓴다.
    Result<void> ReadNativeEditData(NativeEditDataReader& in) noexcept;
#endif

    // 쿠킹한 레벨이 이 component의 렌더 데이터를 넣는 hook이다(<Object/CookedLevelData.h> — 레벨
    // 로드가 World에 넣기 전에 부른다. Docs/Design/Terrain 9.7.3절). TerrainTools의 쿠커가 쓴
    // TerrainCookedComponentData byte를 읽어 SetRenderData로 넣는다. 직접 부르지 않는다.
    //
    // 오류(렌더 데이터는 빈 상태다. 로그는 부르는 쪽이 남긴다): TryRead의 오류, 크기나 텍스처나
    // 배치가 component의 필드와 맞지 않음 CorruptData, 할당 실패 OutOfMemory.
    Result<void> ReadCookedLevelData(CookedLevelDataReader& in) noexcept;

protected:
    // 등록 규칙(위)을 지난 뒤 기반 등록을 하고, 주인 proxy가 World 지형 색인에 들어 있으면 칸
    // 테이블에 넣는다(Docs/Design/Terrain 2.7절 TN2c1 — UE RegisterActorComponent).
    Result<void> OnRegister() noexcept override;

    // 지형 색인 칸 테이블에서 빼고 기반 해제를 한다(UE UnregisterActorComponent).
    void OnUnregister() noexcept override;

    // Render 상태는 늘 원하고 만들기는 늘 성공한다(보내기 실패를 등록 실패로 만들지 않는다 —
    // 3.10.2절 "실패 규칙").
    bool WantsSystemState(SystemStateKind kind) const noexcept override;
    Result<void> CreateSystemState(SystemStateKind kind) noexcept override;
    void DestroySystemState(SystemStateKind kind) noexcept override;

    void OnTransformUpdated() noexcept override;
    void OnCustomPrimitiveDataChanged() noexcept override;

private:
    // types에서 만든 테이블이다. 비었거나 World 밖이면 null이다. 오류는 SetGrassTypes와 같다.
    Result<SharedPtr<const TerrainGrassTypeTable>>
    MakeGrassTypeTable(Span<const TerrainNamedGrassType> types) noexcept;

    // grass 입력이 바뀌었음을 지형 subsystem에 알린다(World 밖 객체는 할 일이 없다).
    void NotifyGrassChanged() noexcept;

    // 연결 번호가 connectionSerial일 때 보낼 조건인지다(연결, heightmap, 가시성).
    bool WantsRenderValues(uint64 connectionSerial) const noexcept;
    // ResendRenderValues와 같지만 이미 알린 오류를 기억한 채 다시 보낸다.
    void RequestRenderResend() noexcept;
    // 지금 값을 보낸다(보내지 않을 조건이면 뺀다). 실패하면 빼고, 이미 알린 오류가 아니면 Error를
    // 남긴다.
    void SendRenderValues() noexcept;
    // 추가하거나 값을 바꾼다. 실패하면 새로 잡은 것만 되돌린다(보낸 상태는 부른 쪽이 뺀다).
    Result<void> TrySendRenderValues(RenderTerrainScene& scene, uint64 serial) noexcept;
    // 렌더 장면에서 빼고 머티리얼 instance, 텍스처, LOD 그룹을 놓는다.
    void RemoveRenderValues() noexcept;
    // 새로 넣은 component를 기억한 메시에 다시 잇는다.
    void ResendPolyteMesh(RenderTerrainScene& scene) noexcept;
    // Render 상태가 생기거나 사라졌음을(보이기, 그림자 같은 값의 setter) 지형 subsystem에 알린다.
    void NoteRenderStateChanged() noexcept;

#if ROCKS_WITH_EDITOR_DATA
    // 편집(취소 포함)·undo 뒤 값을 다시 보낸다.
    void AfterEdit(const EditChange& change) noexcept;
    void AfterUndo(const UndoEvent& event) noexcept;

    // 새로 넣은 component에 기억한 편집 표시를 보낸다.
    void ResendEditorDisplay(RenderTerrainScene& scene) noexcept;

    // 편집 소스가 바뀌었음을 지형 subsystem에 알린다(World 밖 객체는 할 일이 없다).
    void NotifyEditDataReplaced() noexcept;
#endif

    // 리플렉션 선언은 조건 블록에 둘 수 없으므로(RMC2501) 자리는 모든 빌드에 있다. 넣고 읽는 API가
    // 에디터 데이터 빌드에만 있어 다른 빌드에서는 늘 null이다.
    ROCKS_NATIVE() UniquePtr<TerrainComponentEditData> editData_;

    // 렌더 자료 자리와 렌더 장면에 보낸 상태다(저장하지 않는다).
    ROCKS_NATIVE() TerrainHeightmapSlot heightmapSlot_;
    ROCKS_NATIVE() SharedPtr<const TerrainWeightmaps> weightmaps_;
    // grass의 입력이다(저장하지 않는다 — 쿠킹 데이터와 grassTypes 필드에서 온다).
    ROCKS_NATIVE() SharedPtr<const TerrainGrassMap> grassMap_;
    ROCKS_NATIVE() SharedPtr<const TerrainGrassTypeTable> grassTypes_;
    ROCKS_NATIVE() TerrainRenderState renderState_;
    // 알린 보내기 오류와 그때의 렌더 연결 번호다. 머티리얼 값 말고 다른 까닭으로 다시 보내면
    // None으로 되돌려 또 알린다.
    ROCKS_NATIVE() ErrorCode sendError_ = ErrorCode::None;
    ROCKS_NATIVE() uint64 sendErrorSerial_ = 0;
    // 이 component를 대신 그리는 메시 component다(저장하지 않는다).
    ROCKS_NATIVE() ObjectHandle polyteMesh_;
    // 편집 표시다. 자리는 모든 빌드에 있고 에디터 데이터 빌드에서만 채워진다(editData_와 같다).
    ROCKS_NATIVE() TerrainEditorDisplayState editorDisplay_;
};

} // namespace rocks
