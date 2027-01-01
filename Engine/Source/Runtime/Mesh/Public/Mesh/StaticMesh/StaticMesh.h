#pragma once

#include <Base/Compiler.h>
#include <AssetRuntime/PerPlatformInt32.h>
#include <AssetRuntime/StreamableRenderAsset.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Vector3.h>
#include <Collision/BodyCollisionDefaults.h>
#include <Core/Text/Name.h>
#include <Mesh/Common/MeshAssembly.h>
#include <Mesh/Common/MeshMaterialSlot.h>
#include <Mesh/Common/MeshSectionInfoEntry.h>
#include <Mesh/Common/MeshSocket.h>
#include <Mesh/Common/VirtualGeometrySettings.h>
#include <PhysicsAssets/SimpleCollision.h>
#include <Mesh/StaticMesh/MeshDisplacementMap.h>
#include <Mesh/StaticMesh/StaticMeshCookedCollision.h>
#include <Mesh/StaticMesh/StaticMeshCards.h>
#include <Mesh/StaticMesh/StaticMeshDistanceField.h>
#include <Mesh/Common/MeshPolyte.h>
#include <Mesh/StaticMesh/StaticMeshRenderData.h>
#include <Mesh/StaticMesh/StaticMeshSourceLod.h>
#include <Object/ObjectRefs.h>
#include <Object/StructRefArray.h>
#include <PhysicsAssets/PhysicalMaterial.h>

// 정적 메시 에셋 클래스다(Docs/Design/MeshAnimationAssets 5.1절·5.5.1절 3, UE UStaticMesh). 필드
// 이름은 Rocks 규칙(camelCase, bool에 b 접두 없음)이고 기본값은 UE 생성자 값이다. EditorOnly 구분은
// UE WITH_EDITORONLY_DATA 구간과 같다.
namespace rocks {

// 한 메시의 최대 LOD 수다(UE MAX_STATIC_MESH_LODS).
inline constexpr uint32 StaticMeshMaxLods = 8;

// 머티리얼 슬롯 수 상한이다(섹션 슬롯 번호를 16비트 안에 — MeshMaxPolygonGroups와 같은 값).
inline constexpr uint32 StaticMeshMaxMaterialSlots = 65535;

// UE 생성자의 lightmap 해상도 기본값이다(SetLightMapResolution(4)).
inline constexpr int32 StaticMeshDefaultLightMapResolution = 4;

// numStreamedLods의 "LOD 그룹 기본값" 표지다(UE NumStreamedLODs.Default = -1).
inline constexpr int32 StaticMeshGroupStreamedLods = -1;

// 정적 메시다. 에디터 패키지는 원본 LOD·설정을 갖고 renderData가 비어 있다. 쿠킹 패키지는
// EditorOnly 필드가 빠지고 renderData를 쿠킹 처리기가 채운다(MA2b2). 쿠킹 데이터는 소비자가 쓰기
// 전에 ValidateStaticMesh로 검사한다(Mesh/StaticMesh/StaticMeshValidation.h).
//
// 사용 예:
//   const StaticMesh& mesh = *borrowed.Value().Get().Value();
//   for (const StaticMeshRenderLod& lod : mesh.renderData.lods) { ... }   // 쿠킹 LOD
//
// 스레드: 에셋 객체 Registry의 소유 스레드 전용이다.
ROCKS_CLASS()
class ROCKS_MESH_API StaticMesh final : public StreamableRenderAsset {
    ROCKS_GENERATED_BODY()

public:
    explicit StaticMesh(Allocator& allocator) noexcept
        :
#if ROCKS_WITH_EDITOR_DATA
          sourceLods(allocator), sectionInfo(allocator), displacementMaps(allocator),
          assembly(allocator),
#endif
          materialSlots(allocator), sockets(allocator), simpleCollision(allocator),
          defaultCollision(allocator), minLod(allocator), numStreamedLods(allocator),
          renderData(allocator), cookedCollision(allocator), distanceField(allocator),
          cards(allocator), polyte(allocator) {
        numStreamedLods.defaultValue = StaticMeshGroupStreamedLods;
    }

    // ---- 에디터 데이터(UE WITH_EDITORONLY_DATA) ----
#if ROCKS_WITH_EDITOR_DATA
    ROCKS_PROPERTY(EditorOnly, Edit, Category = "LOD Settings", DisplayName = "LODs", FixedSize)
    Array<StaticMeshSourceLod> sourceLods;
    // 섹션 정보 표다((lod, section) 엄격 증가 — UE SectionInfoMap).
    ROCKS_PROPERTY(EditorOnly, Edit, Category = "LOD Settings", DisplayName = "Sections", FixedSize,
                   ElementTitle = "LOD {lod} Section {section}")
    Array<MeshSectionInfoEntry> sectionInfo;
    ROCKS_PROPERTY(EditorOnly, Edit, Category = "LOD Settings",
                   DisplayName = "Auto Compute LOD Distances")
    bool autoComputeLodScreenSize = true;
    // 메시 LOD 그룹 이름이다(None = 그룹 없음). 표는 TargetProfile::meshLodGroups이고,
    // 고를 때 기본값을 메시에 복사하는 것은 MeshTools SetStaticMeshLodGroup이다.
    ROCKS_PROPERTY(EditorOnly, Edit, Category = "LOD Settings", DisplayName = "LOD Group")
    Name lodGroup;
    // 가상 기하 설정이다(UE NaniteSettings — 보존).
    ROCKS_PROPERTY(EditorOnly, Edit, Category = "Polyte Settings", FlattenStruct)
    VirtualGeometrySettings virtualGeometry;
    // 슬롯 번호마다 LOD 0을 나누고 미는 높이 그림이다(UE NaniteSettings.DisplacementMaps — Build
    // 의존, Docs/Design/Polyte 9.8절). virtualGeometry가 켜져 있고 trimRelativeError가 0보다 커야
    // 쓴다. 슬롯보다 짧아도 된다.
    ROCKS_PROPERTY(EditorOnly, Edit, Category = "Polyte Settings")
    StructRefArray<MeshDisplacementMap> displacementMaps;
    // 이 메시에 더 붙이는 부품이다(UE NaniteSettings.NaniteAssemblyData — Build 의존,
    // Docs/Design/Polyte 11장). 이 메시의 원본은 비어도 된다. 붙임은 수천 개일 수 있어 속성 창에
    // 펼치지 않는다.
    ROCKS_PROPERTY(EditorOnly) MeshAssembly assembly;
    // 복잡 충돌에 쓸 다른 메시다(UE ComplexCollisionMesh — 보존, 물리 쿠킹 단계에서 Build 의존).
    ROCKS_PROPERTY(EditorOnly, Edit, Category = "Collision")
    ObjectRef<StaticMesh> complexCollisionMesh;
    // 거리장을 만들 다른 메시다(UE DistanceFieldReplacementMesh — Build 의존, Docs/Design/Renderer
    // 37.5a절). 섹션 값은 이 메시의 같은 번호 섹션을 쓴다. null이면 이 메시로 만든다.
    ROCKS_PROPERTY(EditorOnly, Edit, Category = "Build Settings")
    ObjectRef<StaticMesh> distanceFieldReplacementMesh;
    // 대상 프로파일이 거리장을 끄더라도 이 메시는 만든다(UE bGenerateMeshDistanceField).
    ROCKS_PROPERTY(EditorOnly, Edit, Category = "General Settings")
    bool generateMeshDistanceField = false;
#endif

    // ---- 저장(쿠킹에도 남음) ----
    ROCKS_PROPERTY(Edit, Category = "Material Slots", ElementTitle = "slotName")
    StructRefArray<MeshMaterialSlot> materialSlots;
    // 메시 편집기는 이 필드를 숨기고 Socket Manager 탭이 고친다(Docs/Design/MeshEditor 16.5절).
    ROCKS_PROPERTY(Edit, Category = "Sockets") Array<MeshSocket> sockets;
    // 형상은 메시 편집기의 Collision 메뉴가 더하고 뺀다(같은 문서 16.4절).
    ROCKS_PROPERTY(Edit, Category = "Collision", DisplayName = "Primitives", NoReset)
    SimpleCollision simpleCollision;
    ROCKS_PROPERTY(Edit, Category = "Collision", DisplayName = "Collision Complexity")
    CollisionComplexity complexity = CollisionComplexity::Default;
    // 메시 기본 충돌 값이다(UE BodySetup DefaultInstance의 profile·충돌 켬·object type·응답 —
    // useDefaultCollision 컴포넌트가 쓴다, PhysicsModule 7.1.28절).
    ROCKS_PROPERTY(Edit, Category = "Collision", FlattenStruct)
    BodyCollisionDefaults defaultCollision;
    // 충돌에 쓸 LOD 번호다(쓰는 쪽이 [0, LOD 수 − 1]로 자른다 — UE와 같다).
    ROCKS_PROPERTY(Edit, Category = "General Settings", DisplayName = "LOD For Collision")
    int32 lodForCollision = 0;
    // 충돌을 양면으로 다룬다(UE BodySetup bDoubleSidedGeometry).
    ROCKS_PROPERTY(Edit, Category = "Collision") bool doubleSidedGeometry = false;
    // 메시 body 물리 재질이다(UE BodySetup PhysMaterial — hard 참조라 메시와 함께 로드, 없으면
    // null). body override 다음 우선순위다(PhysicsModule 7.1.31절 PH7a2).
    ROCKS_PROPERTY(Edit, Category = "Collision", DisplayName = "Simple Collision Physical Material")
    ObjectRef<PhysicalMaterial> physicalMaterial;
    // lightmap 설정이다(보존 — 라이트맵 단계).
    ROCKS_PROPERTY(Edit, Category = "General Settings", Max = 4096)
    int32 lightMapResolution = StaticMeshDefaultLightMapResolution;
    ROCKS_PROPERTY(Edit, Category = "General Settings", Advanced, SliderMin = 0, SliderMax = 3)
    int32 lightMapCoordinateIndex = 0;
    // 복잡 충돌의 삼각형마다 UV를 둔다(UE bSupportPhysicalMaterialMasks — PhysicsModule 14.6절).
    // 켜야 이 메시에서 머티리얼의 물리 재질 마스크를 쓴다. 충돌 데이터가 커진다.
    ROCKS_PROPERTY(Edit, Category = "General Settings", Advanced,
                   DisplayName = "Support Physical Material Masks",
                   Help = "Stores UVs with the complex collision so that physical material masks "
                          "work on this mesh. Increases collision memory.")
    bool supportPhysicalMaterialMasks = false;
    // bounds 확장이다(cm — 확장 bounds는 StaticMeshExtendedBounds가 계산한다).
    ROCKS_PROPERTY(Edit, Category = "General Settings", Advanced) Vec3d positiveBoundsExtension {};
    ROCKS_PROPERTY(Edit, Category = "General Settings", Advanced) Vec3d negativeBoundsExtension {};
    // 이 거리(cm) 안의 자기 표면은 거리장 그림자를 드리우지 않는다(UE DistanceFieldSelfShadowBias).
    // 정점을 움직이는 머티리얼의 표면이 움직이지 않는 거리장에 가려질 때 올린다.
    ROCKS_PROPERTY(Edit, Category = "General Settings", Advanced, Min = 0, Units = "Centimeters")
    float distanceFieldSelfShadowBias = 0.0f;
    // 쿠킹이 렌더 LOD마다 면적 가중 표본 표를 만든다(UE bSupportUniformlyDistributedSampling —
    // Docs/Design/Plume 9.20.8절). 입자를 표면에 고르게 뿌리는 Plume 메시 포트가 쓴다.
    ROCKS_PROPERTY(Edit, Category = "General Settings", Advanced,
                   Help = "Mesh supports uniformly distributed sampling in constant time. Memory "
                          "cost is 8 bytes per triangle. Example usage is uniform spawning of "
                          "particles.")
    bool supportUniformlyDistributedSampling = false;
    // 최소 LOD·스트리밍 LOD 수다(쿠킹은 대상 프로파일 값 — 5.5.2절 9).
    ROCKS_PROPERTY(Edit, Category = "LOD Settings", DisplayName = "Minimum LOD")
    PerPlatformInt32 minLod;
    ROCKS_PROPERTY(Edit, Category = "LOD Settings", DisplayName = "Num Streamed LODs")
    PerPlatformInt32 numStreamedLods;

    // ---- 쿠킹 데이터(쿠킹 처리기가 채운다 — MA2b2) ----
    ROCKS_PROPERTY() StaticMeshRenderData renderData;
    // 쿠킹 물리 형상이다(쿠킹 처리기가 채운다 — PhysicsModule 7.1.30절 PH6e3b).
    ROCKS_PROPERTY() StaticMeshCookedCollision cookedCollision;
    // 표면까지의 부호 있는 거리다(쿠킹 처리기가 채운다 — Docs/Design/Renderer 37.5a절). 만들지
    // 않았으면 비어 있다.
    ROCKS_PROPERTY() StaticMeshDistanceField distanceField;
    // 동적 간접광이 표면을 그려 두는 상자들이다(쿠킹 처리기가 채운다 — Docs/Design/Renderer
    // 37.5e절). 거리장이 없으면 비어 있다.
    ROCKS_PROPERTY() StaticMeshCards cards;
    // 작은 삼각형 묶음의 계층이다(쿠킹 처리기가 채운다 — Docs/Design/Polyte 3장). 있으면
    // renderData의 LOD 0이 대체 메시다.
    ROCKS_PROPERTY() MeshPolyte polyte;
};

// Mesh 모듈 리플렉션 타입 등록은 RegisterMeshTypes(Mesh/MeshBuildSettings.h)다.

} // namespace rocks
