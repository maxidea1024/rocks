#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Material/MaterialRootSubstitute.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>

namespace rocks {

struct ObjectAccessContext;
class ObjectRegistry;

// artifact 주인의 참조 번호 공간이다(ResolveMaterialReferenceTables). 표마다 번호 = 위치다.
struct MaterialReferenceTables {
    explicit MaterialReferenceTables(Allocator& allocator) noexcept
        : textures(allocator), collections(allocator), subsurfaceProfiles(allocator),
          sparseVolumeTextures(allocator), virtualTextures(allocator), toonProfiles(allocator),
          specularProfiles(allocator), physicalMaterials(allocator) {
    }

    // 텍스처(artifact 텍스처 번호·파라미터 표 기본 텍스처 번호).
    Array<ObjectHandle> textures;
    // 파라미터 컬렉션(artifact 컬렉션 번호).
    Array<ObjectHandle> collections;
    // subsurface profile(artifact profile 상수 번호 — Renderer 32.6.5절).
    Array<ObjectHandle> subsurfaceProfiles;
    // sparse volume texture(SVT slot texture 번호·SVT 파라미터 기본 번호 — MaterialSystem 6.14절
    // 1항).
    Array<ObjectHandle> sparseVolumeTextures;
    // 런타임 가상 텍스처(slot texture 번호·파라미터 기본 번호 — Docs/Design/VirtualTexture 7.5절).
    Array<ObjectHandle> virtualTextures;
    // toon profile(artifact toon profile 상수 번호 — ToonShading 4.2절).
    Array<ObjectHandle> toonProfiles;
    // specular profile(artifact specular profile 상수 번호 — LayeredSurface 12.3절).
    Array<ObjectHandle> specularProfiles;
    // 물리 재질(MaterialArtifact::physicalMaterialOutputs 번호 — MaterialSystem 21.5절).
    Array<ObjectHandle> physicalMaterials;
};

// artifact 주인(Material 또는 static 변형 MaterialInstance)의 참조 번호 공간을 푼다
// (Docs/Design/MaterialSystem 12.10절 MS7a 5항, Renderer 32.6.5절): 루트 Material의
// referencedTextures·parameterCollections·subsurfaceProfiles·referencedSparseVolumeTextures·
// referencedVirtualTextures·toonProfiles·specularProfiles·referencedPhysicalMaterials 뒤에
// 사슬(루트 쪽 → 주인)의
// MaterialInstance::layerTextures·layerCollections·layerSubsurfaceProfiles·
// layerSparseVolumeTextures·layerVirtualTextures·layerToonProfiles·layerSpecularProfiles·
// layerPhysicalMaterials를 차례로 이은 테이블이다. artifact와 파라미터 테이블의 번호가 이 테이블을
// 본다. 에셋 Registry 접근 범위 안에서 부른다.
//
// 사용 예(렌더 — ResolveMaterialInstanceParameters의 artifactOwner로):
//   MaterialReferenceTables tables(allocator);
//   if (auto resolved = ResolveMaterialReferenceTables(registry, access, owner, tables);
//       !resolved) { /* 기본 머티리얼 */ }
//
// 오류: owner가 null이면 InvalidArgument, Material·MaterialInstance가 아니면 TypeMismatch, 부모가
// 없으면 NotFound, 사슬이 MaxMaterialInstanceChain을 넘으면 CorruptData(Error Log), 할당 실패.
// 실패하면 out 내용은 정해지지 않는다.
ROCKS_MATERIAL_API Result<void>
ResolveMaterialReferenceTables(ObjectRegistry& registry, const ObjectAccessContext& access,
                               ObjectHandle owner, MaterialReferenceTables& out) noexcept;

// 머티리얼의 subsurface profile override다(Renderer 32.6.5절, UE UMaterialInstance 사슬 —
// MaterialInstance.cpp:5357–5366). material이 Material이면 null(override 없음). 인스턴스면 자기부터
// 부모 쪽으로 처음 overrideSubsurfaceProfile이 켜진 인스턴스의
// subsurfaceProfileOverride이고(null이면 override 없음 — 사슬을 끊는다), 켜진 것이 없으면 null이다.
// 에셋 Registry 접근 범위 안에서 부른다.
//
// 사용 예(렌더 머티리얼 desc):
//   const ObjectHandle material = slot.material.Handle();
//   auto profile = ResolveMaterialSubsurfaceProfileOverride(registry, access, material);
//   if (profile && !profile.Value().IsNull()) {
//       // 모든 profile 칸 = 이 profile
//   }
//
// 오류: material이 null이면 InvalidArgument, Material·MaterialInstance가 아니면 TypeMismatch,
// 부모가 없으면 NotFound, 사슬이 MaxMaterialInstanceChain을 넘으면 CorruptData(Error Log), 객체를
// 열지 못함(Resolve의 오류).
ROCKS_MATERIAL_API Result<ObjectHandle> ResolveMaterialSubsurfaceProfileOverride(
    ObjectRegistry& registry, const ObjectAccessContext& access, ObjectHandle material) noexcept;

// 머티리얼의 toon profile override다(ToonShading 4.2절). 규칙과 오류는
// ResolveMaterialSubsurfaceProfileOverride와 같고 overrideToonProfile·toonProfileOverride를 본다.
ROCKS_MATERIAL_API Result<ObjectHandle>
ResolveMaterialToonProfileOverride(ObjectRegistry& registry, const ObjectAccessContext& access,
                                   ObjectHandle material) noexcept;

// 머티리얼의 specular profile override다(LayeredSurface 12.3절). 규칙과 오류는
// ResolveMaterialToonProfileOverride와 같고 overrideSpecularProfile·specularProfileOverride를 본다.
ROCKS_MATERIAL_API Result<ObjectHandle>
ResolveMaterialSpecularProfileOverride(ObjectRegistry& registry, const ObjectAccessContext& access,
                                       ObjectHandle material) noexcept;

// 머티리얼을 Polyte로 그릴 때 대신 쓸 머티리얼의 에셋 id다(Docs/Design/Polyte 12.1절, UE
// GetNaniteOverride). 인스턴스면 자기부터 부모 쪽으로 처음 overrideVirtualizedGeometry가 켜진
// 인스턴스의 virtualizedGeometryOverride이고(null이면 대체 없음 — 부모의 대체도 끊는다), 켜진 것이
// 없으면 루트 Material의 값이다. null id면 대체가 없다.
//
// 대체는 한 번만 따라간다. 돌려받은 머티리얼의 대체를 다시 찾지 않는다. 자기 자신을 가리키는 값도
// 그대로 준다 — 부르는 쪽이 material의 에셋 id와 견주어 대체 없음으로 본다.
//
// 사용 예:
//   auto id = ResolveMaterialPolyteOverride(registry, access, material);
//   if (id && !id.Value().IsNull() && id.Value() != own) { /* id를 로드한다 */ }
//
// substitute는 편집 중인 루트를 적용한 사본으로 바꿔 볼 때만 준다.
//
// 오류: ResolveMaterialSubsurfaceProfileOverride와 같다.
ROCKS_MATERIAL_API Result<AssetId>
ResolveMaterialPolyteOverride(ObjectRegistry& registry, const ObjectAccessContext& access,
                              ObjectHandle material,
                              const MaterialRootSubstitute& substitute = {}) noexcept;

} // namespace rocks
