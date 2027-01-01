#pragma once

#include <Animation/AnimationGraphBase.h>
#include <Animation/BoneHierarchy.h>
#include <Animation/Skeleton.h>
#include <AssetRuntime/PerPlatformInt32.h>
#include <Base/Compiler.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Vector3.h>
#include <Mesh/Common/MeshAssembly.h>
#include <Mesh/Common/MeshMaterialSlot.h>
#include <Mesh/Common/MeshPolyte.h>
#include <Mesh/Common/MeshSectionInfoEntry.h>
#include <Mesh/Common/VirtualGeometrySettings.h>
#include <Mesh/SkeletalMesh/Clothing/ClothingData.h>
#include <Mesh/SkeletalMesh/SkeletalMeshContentSources.h>
#include <Mesh/SkeletalMesh/SkeletalMeshLodSettings.h>
#include <Mesh/SkeletalMesh/SkeletalMeshRenderData.h>
#include <Mesh/SkeletalMesh/SkeletalMeshSamplingRegion.h>
#include <Mesh/SkeletalMesh/SkeletalMeshSourceLod.h>
#include <Mesh/SkeletalMesh/SkinWeightProfileInfo.h>
#include <Mesh/SkeletalMesh/SkinnedAsset.h>
#include <Object/EditChange.h>
#include <Object/ObjectRefs.h>
#include <Object/StructRefArray.h>
#include <PhysicsAssets/PhysicsAsset/PhysicsAsset.h>

// 스킨 메시 에셋이다(Docs/Design/MeshAnimationAssets 6.3절·6.7.1절 3, UE USkeletalMesh).
namespace rocks {

// 스킨 메시 원본 LOD 수 상한이다(Rocks 결정 — StaticMeshMaxLods와 같은 8, UE에는 상수가 없다).
inline constexpr uint32 SkeletalMeshMaxLods = 8;

// 머티리얼 슬롯 수 상한이다(섹션 materialIndex가 16비트 — UE FSkelMeshRenderSection::MaterialIndex
// uint16, 정적 메시와 같다).
inline constexpr uint32 SkeletalMeshMaxMaterialSlots = 65535;

// 스킨 메시다. 에디터 패키지는 원본 LOD·설정을 갖고 renderData가 비어 있다. 쿠킹 패키지는
// EditorOnly 필드가 빠지고 renderData를 쿠킹 처리기가 채운다(MA5b2). bones는 메시 자체 본
// 계층이다(스켈레톤의 부분집합, 순서가 달라도 된다 — 메시 본 ↔ 스켈레톤 본 대응은 로드 때 이름으로
// 만든다, 6.3절). 쿠킹 데이터는 소비자가 쓰기 전에 ValidateSkeletalMesh로
// 검사한다(Mesh/SkeletalMesh/SkeletalMeshValidation.h).
//
// 사용 예:
//   const SkeletalMesh& mesh = *borrowed.Value().Get().Value();
//   for (const SkinnedRenderLod& lod : mesh.renderData.lods) { ... }   // 쿠킹 LOD
//
// 스레드: 에셋 객체 Registry의 소유 스레드 전용이다.
ROCKS_CLASS()
class ROCKS_MESH_API SkeletalMesh final : public SkinnedAsset {
    ROCKS_GENERATED_BODY()

public:
    explicit SkeletalMesh(Allocator& allocator) noexcept
        : bones(allocator), clothing(allocator),
#if ROCKS_WITH_EDITOR_DATA
          contentSources(allocator), sourceLods(allocator), sectionInfo(allocator),
          assembly(allocator),
#endif
          materialSlots(allocator), sockets(allocator), curves(allocator),
          skinWeightProfiles(allocator), minLod(allocator), samplingRegions(allocator),
          renderData(allocator), polyte(allocator) {
    }

#if ROCKS_WITH_EDITOR_DATA
    // 편집 전 hook이다(ChangeNotification CN-D17). 편집의 첫 항목에서 첫 천의 공유 설정을 편집 전
    // 공통값으로 둔다(Docs/Design/ClothSimulation 15.3절 CX9b). 실패하지 않는다.
    Result<void> BeforeEdit(const EditChange& change) noexcept;

    // 편집 뒤 hook이다(CN-D17). clothing을 쓴 편집이면 공유 설정을 모든 천에 맞춘다(UE
    // PropagateSharedConfigs): 원소 추가·삭제·이동은 편집 전 공통값을, 값 편집은 멤버마다 공통값과
    // 다른 천의 값(경로의 천 먼저)을 쓴다. 취소·쓰지 않은 편집은 건드리지 않는다. 같은 최상위
    // 필드라 Transaction이 함께 되돌린다.
    void AfterEdit(const EditChange& change) noexcept;
#endif

    // 스켈레톤이다(Hard — 쿠킹 폐포에 들어간다. 쿠킹 결과는 메시 본만 쓰므로 Build 의존은 없다 —
    // 6.7.2절 3).
    ROCKS_PROPERTY(DisplayOnly, Category = "Mesh") ObjectRef<Skeleton> skeleton;
    // 메시 본 계층이다(UE RefSkeleton).
    ROCKS_PROPERTY() BoneHierarchy bones;
    // 뼈 body·constraint 에셋이다(UE PhysicsAsset — Hard, PhysicsModule 9.3절). 비면 컴포넌트가
    // 뼈 물리 상태를 만들지 않는다. 컴포넌트 override가 있으면 그것이 앞선다.
    ROCKS_PROPERTY(Edit, Category = "Physics") ObjectRef<PhysicsAsset> physicsAsset;
    // 이 메시를 쓰는 모든 컴포넌트에서 재생이 끝난 pose를 고치는 애니메이션 그래프다(UE
    // PostProcessAnimBlueprint — Hard, Docs/Design/AnimationGraph 19.9절). 입력 pose 노드가 하나
    // 있어야 한다. 컴포넌트에 넣은 것이 있으면 그것이 앞선다.
    ROCKS_PROPERTY(Edit, Category = "Animation",
                   Help = "Animation graph that adjusts the final pose of every component that "
                          "uses this mesh. It needs exactly one Input Pose node.")
    ObjectRef<AnimationGraphBase> postProcessGraph;
    // 후처리 그래프가 도는 마지막 LOD다(UE PostProcessAnimGraphLODThreshold). −1이면 늘 돈다.
    // 컴포넌트에 넣은 그래프에도 걸린다.
    ROCKS_PROPERTY(Edit, Category = "Animation", DisplayName = "Post Process Maximum LOD", Min = -1,
                   Help = "Last LOD at which the post process graph runs. -1 runs it at every LOD.")
    int32 postProcessMaxLod = -1;
    // per-poly 충돌 소스를 둘지다(UE bEnablePerPolyCollision — ContainsPhysicsTriMeshData). 참이면
    // 로드 사본이 LOD 0 삼각형·영향을 읽고, per-poly 컴포넌트가 그것으로 물리 상태를 만든다
    // (PhysicsModule 9.9.1절).
    ROCKS_PROPERTY(Edit, Category = "Physics") bool enablePerPolyCollision = false;
    // 천 데이터다(UE MeshClothingAssets — Docs/Design/ClothSimulation 2.2절·7.3절). 참조 struct라
    // StructRefArray다(천마다 physicsAsset). 이름은 메시 안에서 유일하고 공유 설정은 모두 같다
    // (ValidateSkeletalMeshClothing). 편집 명령이 쓰므로 노출한다(LOD를 바꾸면 lodMap이 바뀐다).
    ROCKS_PROPERTY(Edit, Category = "Clothing", FixedSize) StructRefArray<ClothingData> clothing;

    // ---- 에디터 데이터 ----
#if ROCKS_WITH_EDITOR_DATA
    // 형상과 스킨 가중치를 따로 읽은 파일이다(Docs/Design/MeshEditor 11장 — 쿠킹 키에 넣지 않는다).
    ROCKS_PROPERTY(EditorOnly) SkeletalMeshContentSources contentSources;
    // 메시 편집기가 그리는 본의 크기(cm)다(UE BoneDrawSize — Docs/Design/MeshEditor 17.5절 5). 쿠킹
    // 키에 넣지 않는다.
    ROCKS_PROPERTY(EditorOnly) float boneDrawSize = 1.0f;
    // LOD 값을 정하는 에셋이다(UE LODSettings — Docs/Design/MeshAnimationAssets 6.9절, Build 의존).
    // sourceLods 앞쪽의 값과 minLod는 이 에셋의 것을 옮겨 둔 것이고, 쿠킹이 다시 옮긴다. 지정과
    // 적용은 메시 편집기가 함께 한다.
    ROCKS_PROPERTY(EditorOnly, Edit, Category = "LOD Settings", DisplayName = "LOD Settings",
                   Help = "Asset that sets the LOD values of every mesh that uses it.")
    ObjectRef<SkeletalMeshLodSettings> lodSettings;
    // 원본 LOD다(UE SourceModels·LODInfo는 쿠킹에 남지만 Rocks는 런타임 값을 쿠킹 LOD로 굽는다
    // — 6.7.1절 3).
    ROCKS_PROPERTY(EditorOnly, Edit, Category = "LOD Settings", DisplayName = "LODs", FixedSize)
    Array<SkeletalMeshSourceLod> sourceLods;
    // 섹션 정보 테이블이다((lod, section) 엄격 증가 — UE FSkeletalMeshLODModel::UserSectionsData,
    // 정적 메시와 같은 대체 규칙).
    ROCKS_PROPERTY(EditorOnly, Edit, Category = "LOD Settings", DisplayName = "Sections", FixedSize,
                   ElementTitle = "LOD {lod} Section {section}")
    Array<MeshSectionInfoEntry> sectionInfo;
    // 가상 기하 설정이다(UE NaniteSettings). 대체 메시 설정은 assembly의 부품에만 쓴다: LOD 0은
    // 원본 그대로 두고 부품만 줄인다(Docs/Design/Polyte 8.1절·11.6.2절).
    ROCKS_PROPERTY(EditorOnly, Edit, Category = "Polyte Settings", FlattenStruct)
    VirtualGeometrySettings virtualGeometry;
    // 이 메시에 더 붙이는 부품이다(UE NaniteSettings.NaniteAssemblyData — Build 의존,
    // Docs/Design/Polyte 11.6절). 붙임마다 따라갈 본이 있다. 원본은 비어도 된다. 붙임은 수천 개일
    // 수 있어 속성 창에 펼치지 않는다.
    ROCKS_PROPERTY(EditorOnly) MeshAssembly assembly;
#endif

    // ---- 저장(쿠킹에도 남음) ----
    // 머티리얼 슬롯이다(UE FSkeletalMaterial과 같은 필드).
    ROCKS_PROPERTY(Edit, Category = "Material Slots", ElementTitle = "slotName")
    StructRefArray<MeshMaterialSlot> materialSlots;
    // 메시 전용 소켓이다(스켈레톤 소켓과 합쳐 쓴다 — UE USkeletalMesh::Sockets).
    ROCKS_PROPERTY() Array<BoneSocket> sockets;
    // 메시의 커브 정보다(UE는 메시의 UAnimCurveMetaData). 런타임은 morph 표시를 스켈레톤의 것과
    // 합친다. 메시 편집기의 Anim Curves 탭이 고친다(Docs/Design/MeshEditor 17.11절).
    ROCKS_PROPERTY() Array<SkeletonCurveInfo> curves;
    ROCKS_PROPERTY(Edit, Category = "Skin Weights", FixedSize, NoReset)
    Array<SkinWeightProfileInfo> skinWeightProfiles;
    // bounds 확장이다(cm — 확장 bounds는 SkeletalMeshExtendedBounds가 계산한다).
    ROCKS_PROPERTY(Edit, Category = "Mesh") Vec3d positiveBoundsExtension {};
    ROCKS_PROPERTY(Edit, Category = "Mesh") Vec3d negativeBoundsExtension {};
    // 최소 LOD다(쿠킹은 대상 프로파일 값 — UE MinLod).
    ROCKS_PROPERTY(Edit, Category = "LOD Settings", DisplayName = "Minimum LOD")
    PerPlatformInt32 minLod;
    // 이름 붙은 표본 영역이다(UE SamplingInfo.Regions — Docs/Design/Plume/09-DataPorts/
    // 09.21.7-Pu8g4Foundation.ko.md). 이름·LOD·flag는 쿠킹에 남고 필터는 EditorOnly다. 쿠킹이
    // renderData.samplingRegions에 같은 차례로 결과를 둔다.
    ROCKS_PROPERTY(Edit, Category = "Sampling", DisplayName = "Regions",
                   Help = "Info defining sampling of named regions on this mesh.")
    Array<SkeletalMeshSamplingRegion> samplingRegions;

    // ---- 쿠킹 데이터(쿠킹 처리기가 채운다 — MA5b2) ----
    ROCKS_PROPERTY() SkeletalMeshRenderData renderData;
    // 작은 삼각형 묶음의 계층이다(LOD 0에서 만든다 — Docs/Design/Polyte 8장). 본 번호는 LOD 0
    // boneMap 안의 자리다. 이것이 있어도 renderData의 LOD는 그대로이고 다른 경로가 그린다.
    ROCKS_PROPERTY() MeshPolyte polyte;

private:
    // 편집 전 공통값이다(편집 빌드의 BeforeEdit가 두고 AfterEdit가 읽는다 — 저장하지 않는다.
    // native 멤버는 조건부 블록에 둘 수 없어 모든 빌드에 있다 — BuildTargets 3.4절).
    [[maybe_unused]] ROCKS_NATIVE() ClothSharedConfig editSharedBaseline_ {};
    [[maybe_unused]] ROCKS_NATIVE() bool hasEditSharedBaseline_ = false;
};

} // namespace rocks
