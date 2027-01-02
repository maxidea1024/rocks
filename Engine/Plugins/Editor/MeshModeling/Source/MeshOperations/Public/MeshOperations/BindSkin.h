#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <DynamicMesh/MeshBoneWeights.h>
#include <MeshOperations/MeshBindBone.h>
#include <MeshOperations/MeshBindType.h>

namespace rocks {

class DynamicMesh;
class MeshOperationStop;

// BindSkin의 설정이다. 기본값은 UE와 같다.
struct MeshBindSettings {
    static constexpr uint32 MaxVoxelResolution = 1024;

    MeshBindType type = MeshBindType::DirectDistance;
    // 0–1이다. 작으면 먼 본도 더 듣는다.
    double stiffness = 0.2;
    // 정점 하나가 따를 본의 상한이다(1–MeshBoneWeights::MaxCount). 1이면 자식이 없는 본은 쓰지
    // 않는다.
    uint32 maxInfluences = 5;
    // 메시 상자의 가장 긴 변을 나누는 칸의 수다(1–MaxVoxelResolution). GeodesicVoxel에서만 쓴다.
    uint32 voxelResolution = 128;

    friend bool operator==(const MeshBindSettings&, const MeshBindSettings&) noexcept = default;
};

// 본의 자리만 보고 메시의 기본 스킨 가중치를 새로 만든다(UE CreateSkinWeights —
// Docs/Design/MeshModeling 5.3절). 본마다 자식 본까지의 선분에 가까운 정점일수록 크게 따른다. 기본
// 층이 없으면 켠다. 프로필 층과 다른 값은 그대로다.
//
// 사용 예:
//   if (auto bound = BindSkin(mesh, bones.View(), {.maxInfluences = 4}, stop); !bound) {
//       return bound;
//   }
//
// stop이 참이 되면 성공으로 돌아오고 mesh는 그대로다. 오류(mesh의 가중치는 그대로다): 본이 없거나
// 너무 많거나, 부모가 제 번호보다 작지 않거나, 자리가 유한하지 않거나, 설정이 범위를 벗어나면
// InvalidArgument, 격자의 칸이 너무 많으면 CapacityExceeded, allocator 오류.
ROCKS_MESHOPERATIONS_API Result<void> BindSkin(DynamicMesh& mesh, Span<const MeshBindBone> bones,
                                               const MeshBindSettings& settings,
                                               const MeshOperationStop& stop) noexcept;

} // namespace rocks
