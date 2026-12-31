#pragma once

#include <Base/Compiler.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Material/MaskPhysicalMaterials.h>
#include <Material/MaterialBase.h>
#include <Material/MaterialLayerEntry.h>
#include <Material/MaterialLightBakeOverrides.h>
#include <Material/MaterialPreviewSettings.h>
#include <Material/MaterialStaticPermutation.h>
#include <Material/ParameterCollection.h>
#include <Material/RuntimeVirtualTextureParameterOverride.h>
#include <Material/SparseVolumeTextureParameterOverride.h>
#include <Material/TextureParameterOverride.h>
#include <Material/UserSceneTextureOverride.h>
#include <MaterialSchema/AssetParameterOverride.h>
#include <MaterialSchema/DoubleVectorParameterOverride.h>
#include <MaterialSchema/DynamicBoolParameterOverride.h>
#include <MaterialSchema/FontParameterOverride.h>
#include <MaterialSchema/MaterialTraitOverrides.h>
#include <MaterialSchema/ScalarParameterOverride.h>
#include <MaterialSchema/StaticComponentMaskOverride.h>
#include <MaterialSchema/StaticEnumOverride.h>
#include <MaterialSchema/StaticLayerWeightOverride.h>
#include <MaterialSchema/StaticSwitchOverride.h>
#include <MaterialSchema/VectorParameterOverride.h>
#include <Object/ObjectRefs.h>
#include <Object/SoftObjectRef.h>
#include <Object/StructRefArray.h>
#include <PhysicsAssets/PhysicalMaterial.h>
#include <PhysicsAssets/PhysicalMaterialMask.h>

// 머티리얼 인스턴스 에셋이다(Docs/Design/MaterialSystem 4.2·4.6·4.6.1·19.11절, UE
// UMaterialInstanceConstant).
namespace rocks {

// 부모 머티리얼의 파라미터 값과 기본 속성을 덮는다. 값 override는 9.2절 키로 저장한다. static
// 값·기본 속성·레이어 스택을 덮으면 자기 static 변형을 쿠킹한다(4.2절). Optional override는 값이
// 없으면 부모 값을 쓰고, null 참조 값이면 "없음으로 덮기"다(4.6.1절).
//
// 사용 예:
//   material::ScalarParameterOverride roughness(allocator);
//   roughness.key = key;
//   roughness.value = 0.4f;
//   instance->scalarOverrides.TryPushBack(Move(roughness));
//
// 스레드: 에셋 객체 Registry의 소유 스레드 전용이다.
ROCKS_CLASS()
class ROCKS_MATERIAL_API MaterialInstance final : public MaterialBase {
    ROCKS_GENERATED_BODY()

public:
    explicit MaterialInstance(Allocator& allocator) noexcept
        : MaterialBase(allocator), scalarOverrides(allocator), vectorOverrides(allocator),
          doubleVectorOverrides(allocator), textureOverrides(allocator),
          dynamicBoolOverrides(allocator), collectionOverrides(allocator),
          textureCollectionOverrides(allocator), virtualTextureOverrides(allocator),
          sparseVolumeTextureOverrides(allocator), fontOverrides(allocator),
          userSceneTextureOverrides(allocator), staticSwitchOverrides(allocator),
          staticComponentMaskOverrides(allocator), staticEnumOverrides(allocator),
          staticLayerWeights(allocator), traitOverrides(allocator), layerTextures(allocator),
          layerCollections(allocator), layerSubsurfaceProfiles(allocator),
          layerSparseVolumeTextures(allocator), layerVirtualTextures(allocator),
          layerToonProfiles(allocator), layerSpecularProfiles(allocator),
          layerPhysicalMaterials(allocator), staticPermutation(allocator)
#if ROCKS_WITH_EDITOR_DATA
          ,
          layers(allocator), deletedParentLayerIds(allocator)
#endif
          ,
          virtualizedGeometryOverride(allocator) {
    }

    // 부모(Hard + Build — 4.4절)다. 인스턴스 사슬 순환은 V3 오류다.
    ROCKS_PROPERTY(Edit, Category = "General") ObjectRef<MaterialBase> parent;

    ROCKS_PROPERTY(Edit, Category = "Material Instance", FixedSize)
    Array<material::ScalarParameterOverride> scalarOverrides;
    ROCKS_PROPERTY(Edit, Category = "Material Instance", FixedSize)
    Array<material::VectorParameterOverride> vectorOverrides;
    ROCKS_PROPERTY(Edit, Category = "Material Instance", FixedSize)
    Array<material::DoubleVectorParameterOverride> doubleVectorOverrides;
    ROCKS_PROPERTY(Edit, Category = "Material Instance", FixedSize)
    StructRefArray<TextureParameterOverride> textureOverrides;
    ROCKS_PROPERTY(Edit, Category = "Material Instance", FixedSize)
    Array<material::DynamicBoolParameterOverride> dynamicBoolOverrides;
    // 파라미터 컬렉션 교체다(UE ParameterCollectionParameterValues).
    ROCKS_PROPERTY(Edit, Category = "Material Instance", FixedSize)
    Array<material::AssetParameterOverride> collectionOverrides;
    // TODO(MPQ-TextureCollection): 텍스처 컬렉션 에셋이 생기면 대상 클래스를 검사한다.
    ROCKS_PROPERTY(Edit, Category = "Material Instance", FixedSize)
    Array<material::AssetParameterOverride> textureCollectionOverrides;
    // 런타임 가상 텍스처 교체다(UE RuntimeVirtualTextureParameterValues).
    ROCKS_PROPERTY(Edit, Category = "Material Instance", FixedSize)
    StructRefArray<RuntimeVirtualTextureParameterOverride> virtualTextureOverrides;
    // sparse volume texture 교체다(UE SparseVolumeTextureParameterValues — 6.14절 3항).
    ROCKS_PROPERTY(Edit, Category = "Material Instance", FixedSize)
    StructRefArray<SparseVolumeTextureParameterOverride> sparseVolumeTextureOverrides;
    ROCKS_PROPERTY(Edit, Category = "Material Instance", FixedSize)
    Array<material::FontParameterOverride> fontOverrides;
    ROCKS_PROPERTY(Edit, Category = "Material Instance", FixedSize)
    Array<UserSceneTextureOverride> userSceneTextureOverrides;

    // static 값(static 변형 — 9.5절)이다.
    ROCKS_PROPERTY(Edit, Category = "Material Instance", FixedSize)
    Array<material::StaticSwitchOverride> staticSwitchOverrides;
    ROCKS_PROPERTY(Edit, Category = "Material Instance", FixedSize)
    Array<material::StaticComponentMaskOverride> staticComponentMaskOverrides;
    ROCKS_PROPERTY(Edit, Category = "Material Instance", FixedSize)
    Array<material::StaticEnumOverride> staticEnumOverrides;
    // 칠 layer weight다(Docs/Design/Terrain 14.6.2절). layer 이름마다 weight가 든 weightmap
    // 번호이고, 목록에 없는 layer는 이 변형에 없다. 비지 않으면 부모의 목록을 통째로
    // 대신한다(이름마다 합치지 않는다). 비면 부모의 목록을 쓴다.
    ROCKS_PROPERTY() Array<material::StaticLayerWeightOverride> staticLayerWeights;
    ROCKS_PROPERTY(Edit, Category = "General|Material Property Overrides", FlattenStruct)
    material::MaterialTraitOverrides traitOverrides;
    ROCKS_PROPERTY(Edit, Category = "General|Light Bake Settings", FlattenStruct)
    MaterialLightBakeOverrides lightBakeOverrides;
    // 레이어 스택 override나 칠 layer weight로만 닿는 텍스처·컬렉션이다(12.10절 MS7a 5항 — Hard,
    // 레이어 함수는 Build 의존이라 쿠킹 대상·실행 참조가 되려면 인스턴스가 쥔다). layer weight가
    // 쓰는 것은 빈 weightmap 텍스처 하나다. overridesLayerStack이거나 staticLayerWeights가 있는
    // 인스턴스만 채운다: 자기 유효 값으로 모은 참조 가운데 루트
    // referencedTextures·parameterCollections와 조상의 레이어 테이블에 없는
    // 것(SyncMaterialInstanceReferences). 변형 artifact의 번호 공간은 루트 테이블 뒤에 사슬(루트 쪽
    // → 주인)의 이 테이블을 차례로 이은 것이다(ResolveMaterialReferenceTables).
    ROCKS_PROPERTY() ObjectRefArray<Texture> layerTextures;
    ROCKS_PROPERTY() ObjectRefArray<ParameterCollection> layerCollections;
    // 같은 규칙의 subsurface profile 테이블이다(Renderer 32.6.5절 — 루트 subsurfaceProfiles와
    // 조상의 레이어 테이블에 없는 것). UE는 이 경우 profile 이름이 맞지 않아 기본값이 되는데
    // Rocks는 번호를 준다.
    ROCKS_PROPERTY() ObjectRefArray<SubsurfaceProfile> layerSubsurfaceProfiles;
    // 같은 규칙의 sparse volume texture 테이블이다(6.14절 1항 — 루트
    // referencedSparseVolumeTextures와 조상의 레이어 테이블에 없는 것).
    ROCKS_PROPERTY() ObjectRefArray<SparseVolumeTexture> layerSparseVolumeTextures;
    // 같은 규칙의 런타임 가상 텍스처 테이블이다(Docs/Design/VirtualTexture 7.5절).
    ROCKS_PROPERTY() ObjectRefArray<RuntimeVirtualTexture> layerVirtualTextures;
    // 같은 규칙의 toon profile 표다(ToonShading 4.2절).
    ROCKS_PROPERTY() ObjectRefArray<ToonProfile> layerToonProfiles;
    // 같은 규칙의 specular profile 표다(LayeredSurface 12.3절).
    ROCKS_PROPERTY() ObjectRefArray<SpecularProfile> layerSpecularProfiles;
    // 같은 규칙의 물리 재질 테이블이다(21.5절 — 루트 referencedPhysicalMaterials와 조상의 레이어
    // 테이블에 없는 것).
    ROCKS_PROPERTY() ObjectRefArray<PhysicalMaterial> layerPhysicalMaterials;

    // static 변형의 쿠킹 데이터다(12.9절 MS6b2 — 에디터 패키지에서는 빈다, 변형이 아니면 쿠킹
    // 패키지에서도 빈다).
    ROCKS_PROPERTY() MaterialStaticPermutation staticPermutation;

#if ROCKS_WITH_EDITOR_DATA
    // 레이어 스택을 덮는가와 그 값이다(static 변형 번역의 입력 — 4.6.1절). 레이어는 아래(0)부터 위
    // 순서다. 함수 참조는 Build 의존이다. 강한 참조를 담은 배열은 최상위 필드여야 undo가 기록한다.
    ROCKS_PROPERTY(EditorOnly) bool overridesLayerStack = false;
    ROCKS_PROPERTY(EditorOnly) StructRefArray<MaterialLayerEntry> layers;
    // 부모에서 왔다가 이 인스턴스에서 지운 레이어의 id다(UE DeletedParentLayerGuids).
    ROCKS_PROPERTY(EditorOnly) Array<Guid> deletedParentLayerIds;

    // 미리보기 메시다(UE PreviewMesh). 비면 부모 사슬에서 처음 만난 것을 쓴다.
    ROCKS_PROPERTY(EditorOnly, Edit, Category = "Previewing", FlattenStruct)
    MaterialPreviewSettings preview;
#endif

    // 물리 재질 override다(UE bOverridePhysMaterial·PhysMaterial — PhysicsModule 7.1.32절 PH7b1a).
    // overridePhysicalMaterial이 참이면 physicalMaterial(null이면 엔진 기본 물리 재질), 거짓이면
    // 부모 값이다. physicalMaterial은 hard 참조라 인스턴스와 함께 로드된다.
    ROCKS_PROPERTY(Edit, Category = "General", InlineToggle) bool overridePhysicalMaterial = false;
    ROCKS_PROPERTY(Edit, Category = "General", EnableIf = "overridePhysicalMaterial",
                   DisplayName = "Phys Material")
    ObjectRef<PhysicalMaterial> physicalMaterial;
    // 물리 재질 마스크와 색마다의 물리 재질이다(PhysicsModule 14.7절). UE처럼 인스턴스 자기 값만
    // 쓰고 부모로 내려가지 않는다(UE UMaterialInstanceConstant::GetPhysicalMaterialMask·
    // UMaterialInstance::GetPhysicalMaterialFromMap — ResolveMaterialPhysicalMask). UE처럼 인스턴스
    // 창에는 없다.
    ROCKS_PROPERTY() ObjectRef<PhysicalMaterialMask> physicalMaterialMask;
    ROCKS_PROPERTY() MaskPhysicalMaterials physicalMaterialMap;
    // Polyte 대체 머티리얼 override다(UE FMaterialOverrideNanite — Docs/Design/Polyte 12.1절).
    // overrideVirtualizedGeometry가 참이면 virtualizedGeometryOverride(null이면 대체 없음 — 부모의
    // 대체도 끊는다), 거짓이면 부모 값이다(ResolveMaterialPolyteOverride). Soft 참조다.
    ROCKS_PROPERTY(Edit, Category = "General|Material Property Overrides", InlineToggle)
    bool overrideVirtualizedGeometry = false;
    ROCKS_PROPERTY(Edit, Category = "General|Material Property Overrides",
                   EnableIf = "overrideVirtualizedGeometry",
                   DisplayName = "Polyte Override Material")
    SoftObjectRef<MaterialBase> virtualizedGeometryOverride;
    // subsurface profile override다(UE bOverrideSubsurfaceProfile·SubsurfaceProfile — Renderer
    // 32.6.5절). overrideSubsurfaceProfile이 참이면 subsurfaceProfileOverride(null이면 override
    // 없음 — 부모의 override도 끊는다), 거짓이면 부모
    // 값이다(ResolveMaterialSubsurfaceProfileOverride). override가 있으면 머티리얼의 모든 profile
    // 칸과 기본 칸이 그 profile이다(UE MaterialInstance.cpp:301–337).
    ROCKS_PROPERTY(Edit, Category = "General|Material Property Overrides", InlineToggle)
    bool overrideSubsurfaceProfile = false;
    ROCKS_PROPERTY(Edit, Category = "General|Material Property Overrides",
                   EnableIf = "overrideSubsurfaceProfile", DisplayName = "Subsurface Profile")
    ObjectRef<SubsurfaceProfile> subsurfaceProfileOverride;
    // specular profile override다(UE bOverrideSpecularProfile·SpecularProfileOverride —
    // LayeredSurface 12.3절). 규칙은 toon profile override와 같다.
    ROCKS_PROPERTY(Edit, Category = "General|Material Property Overrides", InlineToggle)
    bool overrideSpecularProfile = false;
    ROCKS_PROPERTY(Edit, Category = "General|Material Property Overrides",
                   EnableIf = "overrideSpecularProfile", DisplayName = "Specular Profile")
    ObjectRef<SpecularProfile> specularProfileOverride;
    // toon profile override다(UE bOverrideToonProfile·ToonProfileOverride — ToonShading 4.2절).
    // 규칙은 subsurface profile override와 같다. profile이 없는 노드에는 걸리지 않는다(UE와 같다).
    ROCKS_PROPERTY(Edit, Category = "General|Material Property Overrides", InlineToggle)
    bool overrideToonProfile = false;
    ROCKS_PROPERTY(Edit, Category = "General|Material Property Overrides",
                   EnableIf = "overrideToonProfile", DisplayName = "Toon Profile")
    ObjectRef<ToonProfile> toonProfileOverride;
};

} // namespace rocks
