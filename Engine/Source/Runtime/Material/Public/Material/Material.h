#pragma once

#include <Base/Compiler.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/String.h>
#include <Material/MaskPhysicalMaterials.h>
#include <Material/MaterialBase.h>
#include <Material/MaterialPreviewSettings.h>
#include <Material/ParameterCollection.h>
#include <MaterialSchema/MaterialArtifact.h>
#include <MaterialSchema/MaterialFormatArtifact.h>
#include <MaterialSchema/MaterialParameterInfo.h>
#include <MaterialSchema/MaterialTraitsDesc.h>
#include <MaterialSchema/VertexInputUsage.h>
#include <NodeGraph/GraphDocument.h>
#include <Object/ObjectRefs.h>
#include <Object/SoftObjectRef.h>
#include <PhysicsAssets/PhysicalMaterial.h>
#include <PhysicsAssets/PhysicalMaterialMask.h>
#include <Texture/SparseVolumeTexture.h>
#include <Texture/Texture.h>
#include <VirtualTextureTypes/RuntimeVirtualTexture.h>

// 그래프를 가진 머티리얼 에셋이다(Docs/Design/MaterialSystem 4.2·4.6·19.9절, UE UMaterial).
namespace rocks {

// 그래프(EditorOnly)와 기본 속성·사용 대상·물리 재질 필드, 쿠킹 데이터(파라미터 표·artifact —
// 쿠킹 처리기가 쓰기 동안만 채운다, 12.8절 MS3d2)를 가진다.
//
// 사용 예:
//   auto material = package.NewAsset<Material>(...);
//   material->traits.blendMode = BlendMode::Masked;
//
// 스레드: 에셋 객체 Registry의 소유 스레드 전용이다.
//
// Details 분류 순서는 UE 머티리얼 Details와 같다(Docs/Design/MaterialEditor 5.8절 ME1c 세부 12 —
// UE는 파생 클래스부터 모으고 Blueprint에 보이는 분류를 앞에 둔다. Rocks Inspector는 기반부터
// 모으므로 순서를 여기 적는다).
ROCKS_CLASS(PrioritizeCategories = "Material;Layered Surface;Usage;Mobile;Forward Shading;"
                                   "Post Process Material;World Position Offset;"
                                   "Physical Material;Physical Material Mask;Virtualized Geometry;"
                                   "Translucency;Light Function Material;Virtual Texture;"
                                   "Refraction;Pixel Depth Offset;Light Bake;Group Sorting;"
                                   "Previewing")
class ROCKS_MATERIAL_API Material final : public MaterialBase {
    ROCKS_GENERATED_BODY()

public:
    explicit Material(Allocator& allocator) noexcept
        : MaterialBase(allocator),
#if ROCKS_WITH_EDITOR_DATA
          graph(allocator), layout(allocator), parameterGroups(allocator),
#endif
          usage(allocator), parameterCollections(allocator), referencedTextures(allocator),
          referencedSparseVolumeTextures(allocator), referencedVirtualTextures(allocator),
          referencedPhysicalMaterials(allocator), virtualizedGeometryOverride(allocator),
          parameters(allocator), artifacts(allocator), formatArtifacts(allocator) {
    }

    // ---- 에디터 데이터 ----
#if ROCKS_WITH_EDITOR_DATA
    // 머티리얼 그래프다(도메인 "Material", 5절). 쿠킹 데이터에는 번역 결과만 간다.
    ROCKS_PROPERTY(EditorOnly) nodegraph::GraphDocument graph;
    // 그래프 배치(노드 위치·주석 상자)다. semantic hash 밖이다(5.5절).
    ROCKS_PROPERTY(EditorOnly) nodegraph::GraphDocumentLayout layout;
    // 파라미터 묶음의 차례다(UE ParameterGroupData, Docs/Design/MaterialEditor MED115). 앞에 적은
    // 묶음이 머티리얼 창과 인스턴스 창에서 앞에 선다. 없는 묶음은 이름 순으로 그 뒤다. 노드가 쓰지
    // 않는 이름은 아무 일도 하지 않는다. semantic hash 밖이다.
    ROCKS_PROPERTY(EditorOnly, Edit, Category = "Group Sorting")
    Array<String> parameterGroups;
    ROCKS_PROPERTY(EditorOnly, Edit, Category = "Previewing", FlattenStruct)
    MaterialPreviewSettings preview;
#endif

    // 기본 속성(19.9절)이다.
    ROCKS_PROPERTY(Edit, Category = "Material", FlattenStruct) material::MaterialTraitsDesc traits;
    // 사용 대상 선언이다(8.4·19.10절).
    ROCKS_PROPERTY(Edit, Category = "Usage", FlattenStruct) material::VertexInputUsage usage;
    // 그래프의 컬렉션 노드가 쓰는 파라미터 컬렉션(Hard — 실행 때 layout·기본값을 함께
    // 로드, 4.4·4.6.1절) 이다. 번역이 그래프에서 채운다.
    ROCKS_PROPERTY() ObjectRefArray<ParameterCollection> parameterCollections;
    // 그래프와 그 함수·레이어 닫힘이 참조하는 텍스처(Hard — UE FMaterialCachedExpressionData::
    // ReferencedTextures)다. 참조 동기화(MaterialCook SyncMaterialReferences — 12.8절 MS3c)가
    // 채우고 쿠킹이 번역 결과의 텍스처가 이 안에 있는지 대조한다. 그래프 텍스처가 쿠킹 대상과
    // cookKey에 드는 길이다.
    ROCKS_PROPERTY() ObjectRefArray<Texture> referencedTextures;
    // 같은 규칙의 sparse volume texture 표다(Hard — UE ReferencedTextures의 SVT 몫, 6.14절 1항).
    // UE는 한 배열이지만 artifact slot의 texture 번호 공간이 종류마다 따로라 표를 나눈다(Renderer
    // 48.10절 2). SparseVolumeTexture 역할 참조와 함수 인스턴스 SVT override 대상을 AssetId 순으로
    // 담는다.
    ROCKS_PROPERTY() ObjectRefArray<SparseVolumeTexture> referencedSparseVolumeTextures;
    // 같은 규칙의 런타임 가상 텍스처 테이블이다(Docs/Design/VirtualTexture 7.5절).
    ROCKS_PROPERTY() ObjectRefArray<RuntimeVirtualTexture> referencedVirtualTextures;
    // 물리 재질이다(UE PhysMaterial — hard 참조라 머티리얼과 함께 로드, null이면 엔진 기본 물리
    // 재질, PhysicsModule 7.1.32절 PH7b1a). 셰이더 번역·셰이더 job 키에는 들어가지 않는다(번역 키
    // 입력에 머티리얼 객체가 없다). Hard 의존이라 물리 재질을 바꾸면 이 머티리얼(과 그것을 쓰는
    // 인스턴스·메시)의 cookKey가 바뀌어 다시 쿠킹된다 — 셰이더는 캐시에서 다시 쓴다.
    ROCKS_PROPERTY(Edit, Category = "Physical Material", DisplayName = "Phys Material")
    ObjectRef<PhysicalMaterial> physicalMaterial;
    // 표면을 그림의 색으로 나눠 색마다 다른 물리 재질을 주는 마스크다(UE PhysMaterialMask —
    // PhysicsModule 14장). 질의의 hit 재질에만 쓴다. physicalMaterial과 같은 까닭으로 hard 참조이고
    // 셰이더 키에 들어가지 않는다.
    ROCKS_PROPERTY(Edit, Category = "Physical Material", DisplayName = "Phys Material Mask")
    ObjectRef<PhysicalMaterialMask> physicalMaterialMask;
    // 그래프와 그 함수·레이어 닫힘이 참조하는 물리 재질 테이블이다(UE
    // RenderTracePhysicalMaterialOutputs의 재질 — 21.5절). referencedTextures와 같은 규칙으로 참조
    // 동기화가 채운다. 출력 번호 순서는 MaterialArtifact::physicalMaterialOutputs에 있다.
    ROCKS_PROPERTY() ObjectRefArray<PhysicalMaterial> referencedPhysicalMaterials;
    // 마스크의 색마다 주는 물리 재질이다(UE PhysicalMaterialMap[8]).
    ROCKS_PROPERTY(Edit, Category = "Physical Material Mask")
    MaskPhysicalMaterials physicalMaterialMap;
    // Polyte로 그릴 때 대신 쓸 머티리얼이다(UE NaniteOverrideMaterial — Docs/Design/Polyte 12장).
    // null이면 이 머티리얼로 그린다. Soft 참조라 Polyte로 그리는 물체가 있을 때만 로드한다. 대체
    // 머티리얼의 대체는 보지 않는다. 읽을 때는 ResolveMaterialPolyteOverride를 쓴다.
    ROCKS_PROPERTY(Edit, Category = "Polyte", DisplayName = "Polyte Override Material")
    SoftObjectRef<MaterialBase> virtualizedGeometryOverride;

    // ---- 쿠킹 데이터(12.4절, 12.8절 MS3d2) — 에디터 패키지에서는 빈다, 쿠킹 처리기가 쓰기 동안만
    // 채운다 ----
    // 머티리얼 파라미터 표다(ParameterKey 순 — 모든 artifact의 파라미터 합집합, UE cached
    // expression data의 파라미터 목록).
    ROCKS_PROPERTY() Array<material::MaterialParameterInfo> parameters;
    // 번역 결과마다 하나(정규 byte가 같은 결과는 하나)다.
    ROCKS_PROPERTY() Array<material::MaterialArtifact> artifacts;
    // (셰이더 형식, 품질) → artifact 번호다(대상 순).
    ROCKS_PROPERTY() Array<material::MaterialFormatArtifact> formatArtifacts;
};

} // namespace rocks
