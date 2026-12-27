#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <MeshTools/SkinnedMeshBuilder.h>

// 스킨 빌드 결과의 영향을 바꾸는 단계(LOD 축소, 본 제거)가 함께 쓰는
// 부분이다(Docs/Design/MeshAnimationAssets 6.8절).
namespace rocks::skin_influences {

// base의 영향 배열(기본·프로필)·bone map·morph가 서로 맞는지다.
bool ValidSkin(const SkinnedMeshBuildResult& base) noexcept;

// out의 영향을 base에서 다시 만든다. out 정점 v의 영향은 base 정점 sources[v]의 것이다.
//
// - boneRemap은 메시 본 번호 → 새 본 번호다. 비어 있으면 그대로다. 같은 본이 되면 가중치를 더한다.
// - 정점당 limit(1–MeshCookedInfluencesHigh)개까지 남기고 합을 다시 맞춘다.
// - bone map은 남은 영향이 쓰는 본만이고, 정점당 칸 수는 가장 많은 정점에 맞춘다. 가중치 합은
// base와
//   같다.
//
// out의 influencesPerVertex·weightTotal·influences·profiles·boneMap을 쓴다(배열은 비어 있어야
// 한다).
Result<void> RebuildInfluences(const SkinnedMeshBuildResult& base, Span<const uint32> sources,
                               Span<const uint16> boneRemap, uint32 limit, Allocator& scratch,
                               SkinnedMeshBuildResult& out) noexcept;

} // namespace rocks::skin_influences
