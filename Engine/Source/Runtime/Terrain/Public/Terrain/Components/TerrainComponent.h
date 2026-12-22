#pragma once

#include <Base/Compiler.h>
#include <Core/Containers/Array.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Shapes.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Material/MaterialBase.h>
#include <Meta/Annotations.h>
#include <Object/SoftObjectRef.h>
#include <Terrain/Components/TerrainWeightmapAllocation.h>
#include <Terrain/Edit/TerrainComponentEditData.h>
#include <Terrain/Render/TerrainPerLodMaterial.h>
#include <Terrain/TerrainSizing.h>
#include <World/Primitives/PrimitiveComponent.h>

namespace rocks {

class NativeEditDataReader;
class NativeEditDataWriter;

// 지형 component 하나다(Docs/Design/Terrain 2.3절 테이블·2.2절 TN2b 세부 — UE ULandscapeComponent,
// L/Classes/LandscapeComponent.h). TerrainProxy(주인 Terrain 또는 TerrainRegion)의 root 아래
// (sectionBase − proxy sectionBase) quad 자리에 놓인다. 렌더 표현은 TN4가 더한다.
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
ROCKS_CLASS()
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

    // 강제 LOD다(UE ForcedLOD — −1은 강제하지 않음).
    ROCKS_PROPERTY(Edit, Category = "Terrain Component", DisplayName = "Forced LOD",
                   Help = "Forced LOD level to use when rendering (-1 means not forced).")
    int32 forcedLod = -1;

    // 이 component만 쓰는 머티리얼이다(UE OverrideMaterial — 비면 proxy 머티리얼).
    ROCKS_PROPERTY(Edit, Category = "Terrain Component", DisplayName = "Override Material",
                   Help = "Material used by this component instead of the terrain material.")
    SoftObjectRef<MaterialBase> overrideMaterial;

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

    // 주인 proxy 원점에서 이 component의 상대 위치(quad 단위 — 주인 scale 전)다: (sectionBase −
    // proxySectionBase, 0).
    // 예: TerrainComponent::ExpectedRelativeLocation({63, 0}, {0, 0}) == Vec3d(63, 0, 0).
    static Vec3d ExpectedRelativeLocation(IntVec2 sectionBase, IntVec2 proxySectionBase) noexcept;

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
    // 쓰기: 편집 소스를 TerrainEditDataFormat byte 그대로 붙인다. 용도(Undo·Tryout·Duplicate)와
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

protected:
    // 등록 규칙(위)을 지난 뒤 기반 등록을 하고, 주인 proxy가 World 지형 색인에 들어 있으면 칸
    // 테이블에 넣는다(Docs/Design/Terrain 2.7절 TN2c1 — UE RegisterActorComponent).
    Result<void> OnRegister() noexcept override;

    // 지형 색인 칸 테이블에서 빼고 기반 해제를 한다(UE UnregisterActorComponent).
    void OnUnregister() noexcept override;

private:
#if ROCKS_WITH_EDITOR_DATA
    // 편집 소스가 바뀌었음을 지형 subsystem에 알린다(World 밖 객체는 할 일이 없다).
    void NotifyEditDataReplaced() noexcept;
#endif

    // 리플렉션 선언은 조건 블록에 둘 수 없으므로(RMC2501) 자리는 모든 빌드에 있다. 넣고 읽는 API가
    // 에디터 데이터 빌드에만 있어 다른 빌드에서는 늘 null이다.
    ROCKS_NATIVE() UniquePtr<TerrainComponentEditData> editData_;
};

} // namespace rocks
