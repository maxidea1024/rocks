#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <MaterialSchema/MaterialArtifact.h>
#include <MaterialSchema/MaterialFormatArtifact.h>
#include <MaterialSchema/MaterialParameterInfo.h>

// 쿠킹 artifact의 구조 검증이다(Docs/Design/MaterialSystem 12.8절 MS3d2 — 리플렉션 해석은 필드
// 사이 번호를 대조하지 않으므로 로드가 쓰기 전에 한 번 부른다). 손상이면 CorruptData다(조용히
// 대체하지 않는다 — 머티리얼 로드가 실패로 보고한다).
//
// 사용 예:
//   const MaterialArtifactTables tables{material.parameters.Size(),
//                                       material.referencedTextures.Size(),
//                                       material.parameterCollections.Size(),
//                                       material.subsurfaceProfiles.Size(),
//                                       material.referencedSparseVolumeTextures.Size(),
//                                       material.toonProfiles.Size(),
//                                       material.specularProfiles.Size(),
//                                       material.referencedVirtualTextures.Size()};
//   if (auto valid = ValidateMaterialArtifact(artifact, tables); !valid) { return valid; }
namespace rocks::material {

// artifact가 가리키는 Material 표의 크기다.
struct MaterialArtifactTables {
    usize parameters = 0;
    usize textures = 0;
    usize collections = 0;
    // artifact 주인의 subsurface profile 표 크기다(Renderer 32.6.5절).
    usize subsurfaceProfiles = 0;
    // Material::referencedSparseVolumeTextures 크기다(SparseVolumeTexture slot의 texture 번호 —
    // Renderer 48.10절 2).
    usize sparseVolumeTextures = 0;
    // artifact 주인의 toon profile 표 크기다(ToonShading 4.2절).
    usize toonProfiles = 0;
    // artifact 주인의 specular profile 표 크기다(LayeredSurface 12.3절).
    usize specularProfiles = 0;
    // Material::referencedVirtualTextures 크기다(RuntimeVirtualTexture slot의 texture 번호 —
    // Docs/Design/VirtualTexture 7.6절).
    usize virtualTextures = 0;
};

// artifact를 검증한다: 명령의 피연산자 수·번호(앞 명령)·연산·형, Parameter·Texture 즉시값 번호,
// TextureSize의 피연산자(Texture 명령), SubsurfaceProfile 번호(profile 표 크기 안 또는
// DefaultSubsurfaceProfileReference — Float 성분 1, ToonProfile·SpecularProfile도 같다), 칸의 명령
// 번호·float4 번호·성분 범위·형(Double 명령은 DoubleTile·DoubleOffset), 파라미터·텍스처·컬렉션
// 번호(표 크기 안 — 텍스처 slot의 parameter는 파라미터 slot일 때만, SparseVolumeTexture slot의
// texture는 sparseVolumeTextures 안, RuntimeVirtualTexture slot은 virtualTextures 안), slot의 가상
// 텍스처 배치(열거 범위), 텍스처 slot마다 읽는 배율(ValidateMaterialTextureSamples,
// SparseVolumeTexture slot과 RuntimeVirtualTexture slot은 NotSampled), 물리 재질 출력 수
// (MaxPhysicalMaterialOutputs 이하). 물리 재질 번호의 범위는 보지 않는다: 렌더러와 UI는 그 번호를
// 읽지 않고 표도 들고 있지 않다. 번호를 푸는 쪽(MaterialRenderCache)이 본다(21.5절). 오류: 위반
// CorruptData.
ROCKS_MATERIALSCHEMA_API Result<void>
ValidateMaterialArtifact(const MaterialArtifact& artifact,
                         const MaterialArtifactTables& tables) noexcept;

// 쿠킹 파라미터 표(Material::parameters)가 CompareParameterKeys 순으로 정렬되고 키가 유일한지
// 본다(12.8절 MS3d3 — 조회가 이진 탐색이고 artifact가 번호로 가리킨다). Font 종류의 항목이나,
// Texture가 아닌데 isFont인 항목도 위반이다(6.15절 5항). 오류: 위반 CorruptData.
ROCKS_MATERIALSCHEMA_API Result<void>
ValidateMaterialParameterTable(Span<const MaterialParameterInfo> parameters) noexcept;

// 쿠킹 머티리얼 하나의 쿠킹 데이터 전체를 한 번 검증한다(11.3절 EC4c — 쿠킹 데이터를 처음 쓰는 쪽,
// 렌더러의 머티리얼 렌더 데이터 만들기가 부른다. 실패면 그 머티리얼은 자원 Failed로 기본 머티리얼
// 대체 — Renderer 23.6절): 파라미터 표(ValidateMaterialParameterTable), artifact마다
// ValidateMaterialArtifact(tables.parameters는 parameters 크기), (형식, 품질) 표의 artifact 번호가
// artifacts 안. 오류: 위반 CorruptData.
//
// 사용 예:
//   if (!ValidateCookedMaterial(material.parameters.View(), material.artifacts.View(),
//                               material.formatArtifacts.View(),
//                               material.referencedTextures.Size(),
//                               material.parameterCollections.Size(),
//                               material.subsurfaceProfiles.Size(),
//                               material.referencedSparseVolumeTextures.Size(),
//                               material.toonProfiles.Size(),
//                               material.specularProfiles.Size(),
//                               material.referencedVirtualTextures.Size())) { /* 기본 */ }
// sparseVolumeTextures는 SparseVolumeTexture slot의 번호 공간 크기다(Renderer 48.10절 2).
// virtualTextures는 RuntimeVirtualTexture slot의 것이다(VirtualTexture 7.6절).
ROCKS_MATERIALSCHEMA_API Result<void> ValidateCookedMaterial(
    Span<const MaterialParameterInfo> parameters, Span<const MaterialArtifact> artifacts,
    Span<const MaterialFormatArtifact> formatArtifacts, usize textures, usize collections,
    usize subsurfaceProfiles, usize sparseVolumeTextures = 0, usize toonProfiles = 0,
    usize specularProfiles = 0, usize virtualTextures = 0) noexcept;

} // namespace rocks::material
