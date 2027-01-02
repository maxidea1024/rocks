#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Hash/ContentHash.h>

// 번역 값의 표 번호 → Material 필드 번호다(Docs/Design/MaterialSystem 12.8절 MS3d2·MS3d3 —
// MakeMaterialArtifact가 artifact를 순수 값으로 만들 때 쓴다). 처리기가 파라미터 표·
// referencedTextures·parameterCollections·subsurfaceProfiles에서 찾아 채운다.
namespace rocks {

struct MaterialArtifactLinks {
    // 값 파라미터 표(IR 순)마다 Material::parameters 번호다.
    Span<const uint32> parameters{};
    // 값 텍스처 slot마다 Material::referencedTextures 번호다.
    Span<const uint32> textures{};
    // 값 텍스처 slot마다 Material::parameters 번호다(참조 텍스처는 NoMaterialReference).
    Span<const uint32> textureParameters{};
    // 값 컬렉션(모듈 순)마다 Material::parameterCollections 번호다.
    Span<const uint32> collections{};
    // collections와 순서가 같은 layout 서명이다(MaterialCollectionSignature — 9.9절).
    Span<const ContentHash> collectionLayouts{};
    // 값 SubsurfaceProfile 단계(단계 순)마다 artifact 주인의 profile 번호(루트 subsurfaceProfiles
    // ++ 사슬 layerSubsurfaceProfiles)다. 머티리얼에 profile이 없으면
    // DefaultSubsurfaceProfileReference다(Renderer 32.6.5절).
    Span<const uint32> subsurfaceProfiles{};
    // 값 ToonProfile 단계(단계 순)마다 artifact 주인의 toon profile 번호(루트 toonProfiles ++ 사슬
    // layerToonProfiles)다. 노드에 profile이 없으면
    // DefaultToonProfileReference다(ToonShading 4.2절).
    Span<const uint32> toonProfiles{};
    // 값 SpecularProfile 단계(단계 순)마다 artifact 주인의 specular profile 번호(루트
    // specularProfiles ++ 사슬 layerSpecularProfiles)다. 노드에 profile이 없으면
    // DefaultSpecularProfileReference다(LayeredSurface 12.3절).
    Span<const uint32> specularProfiles{};
    // 물리 재질 출력(출력 번호 순)마다 artifact 주인의 물리 재질 번호(루트
    // referencedPhysicalMaterials ++ 사슬 layerPhysicalMaterials)다(21.5절).
    Span<const uint32> physicalMaterialOutputs{};
};

} // namespace rocks
