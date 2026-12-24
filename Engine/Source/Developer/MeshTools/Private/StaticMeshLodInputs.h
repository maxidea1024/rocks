#pragma once

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Mesh/MeshBuildSettings.h>
#include <Mesh/StaticMesh/StaticMesh.h>
#include <Mesh/StaticMesh/StaticMeshSourceLod.h>
#include <MeshTools/MeshCookWarning.h>

// 정적 메시 쿠킹 LOD 입력 선택이다(Docs/Design/MeshAnimationAssets 5.5.2절 5). 쿠킹 처리기와 굽기
// LOD 빌드(BuildStaticMeshBakeLods — Docs/Design/Ignis 14.8.4절)가 같은 선택을 써서 쿠킹 LOD 번호가
// 같다.
namespace rocks::mesh_cook {

// 원본 LOD 하나에서 쿠킹이 읽는 것이다. None인 LOD는 쿠킹에서 빠져 뒤 LOD의 번호가 당겨진다.
enum class LodSource : uint8 {
    None,
    Source,
    Baked,
};

// 생성 LOD(축소 설정이 원본을 줄이거나 원본이 없음)는 baked가 있으면 그것을, 아니면 원본을 읽는다.
LodSource LodSourceOf(const StaticMeshSourceLod& lod) noexcept;

// 쿠킹 LOD 하나의 입력이다(원본 LOD 번호, baked를 쓰는지, 유효 빌드 설정).
struct LodInput {
    uint32 sourceLod = 0;
    bool baked = false;
    MeshBuildSettings build;
    float screenSize = 0.0f;
};

// 입력이 읽는 원본 자료다(baked면 bakedSource).
inline const MeshSourceData& InputData(const StaticMesh& mesh, const LodInput& input) noexcept {
    const StaticMeshSourceLod& lod = mesh.sourceLods[input.sourceLod];
    return input.baked ? lod.bakedSource : lod.source;
}

// 쿠킹 LOD 입력을 고른다(5.5.2절 5 — 생성 LOD이고 baked 원본이 있으면 그것, 원본 없는 LOD는 뺀다).
// selection이 있으면 입력 선택 경고를 쿠킹 LOD 번호로 더한다(뺀 LOD는 다음 쿠킹 LOD, 마지막 LOD를
// 뺐으면 마지막 쿠킹 LOD). 입력이 비면 호출자가 InvalidSource로 다룬다. 오류: 할당 실패.
Result<void> SelectLodInputs(const StaticMesh& mesh, Name profileName, Array<LodInput>& inputs,
                             Array<MeshCookWarning>* selection) noexcept;

} // namespace rocks::mesh_cook
