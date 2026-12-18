#pragma once

#include <Mesh/MeshBuildSettings.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.h>
#include <MeshSource/MeshSourceData.h>

// 스킨 메시 원본 LOD 하나의 빌드 입력 고르기다(Docs/Design/MeshEditor 5.2절 — 쿠킹
// SkeletalMeshCook.cpp와 천 편집 ClothingEditing.cpp가 같이 쓴다). 모듈 안 헤더다.
namespace rocks {

// 원본 LOD 하나의 빌드 입력이다.
struct SkeletalLodBuildChoice {
    // 빌드할 원본이 있는지다(hasSource 거짓이면 쿠킹은 이 LOD를 뺀다).
    bool hasInput = false;
    // bakedSource를 쓰는지다(생성 LOD에 baked가 있음).
    bool baked = false;
    // 생성 LOD인데 baked가 없어 축소 없이 원본을 빌드하는지다(쿠킹 UnsupportedSetting 경고).
    bool unreducedGenerated = false;
    // 고른 원본(source 또는 bakedSource)이다. hasInput이 거짓이면 null이다. mesh가 살아 있고 그
    // LOD가 바뀌지 않는 동안 유효하다.
    const MeshSourceData* data = nullptr;
    // 유효 빌드 설정이다(baked면 buildScale 1·법선·tangent 다시 계산 안 함 — 교환 경로의 baked는
    // 법선·tangent가 이미 들어 있다, MeshAnimationAssets 5.5.2절 5).
    SkinnedMeshBuildSettings settings;
};

// mesh의 lod번 원본 LOD 빌드 입력을 고른다. 규칙(쿠킹과 같다): 생성
// LOD(IsSkeletalMeshLodGenerated)에 baked가 있으면 baked, 원본이 없으면 입력 없음, 생성 LOD에
// baked가 없으면 원본을 축소 없이 쓴다.
//
// 사용 예:
//   const SkeletalLodBuildChoice choice = ChooseSkeletalLodBuild(mesh, lod);
//   if (!choice.hasInput) { ... }   // 원본 없음
//   source.Load(*choice.data, package, names, &failure);
//
// 계약: lod < mesh.sourceLods.Size().
SkeletalLodBuildChoice ChooseSkeletalLodBuild(const SkeletalMesh& mesh, uint32 lod) noexcept;

} // namespace rocks
