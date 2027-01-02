#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector3.h>
#include <Core/Result.h>
#include <MeshOperations/EditedBoneWeights.h>
#include <MeshOperations/MeshMirrorBone.h>
#include <MeshOperations/MeshMirrorPlane.h>

namespace rocks {

class DynamicMesh;

// 가중치를 거울 면 건너편으로 옮긴다(Docs/Design/MeshModeling 7.5절 — UE FSkinMirrorData와
// USkinWeightsPaintTool::MirrorWeights).
//
// 사용 예:
//   MeshWeightMirror mirror(allocator);
//   if (auto built = mirror.Build(mesh, positions, bones, {.axis = 0}); !built) { return built; }
//   if (auto made = mirror.Mirror(vertices, weights, targets, mirrored); !made) { return made; }
//   // targets[i]의 새 가중치가 mirrored[i]다. mirror.MissingCount()개는 짝이 없었다.
//
// 메시나 기준 자세가 바뀌면 다시 짓는다. 한 번에 한 스레드만 쓴다.
class ROCKS_MESHOPERATIONS_API MeshWeightMirror {
public:
    explicit MeshWeightMirror(Allocator& allocator) noexcept;

    // 본과 정점의 짝을 찾는다. positions는 기준 자세의 자리이고 정점 번호로 찾는다. 오류:
    // positions의 길이가 VertexIdLimit이 아니면 InvalidArgument, 할당 실패.
    Result<void> Build(const DynamicMesh& mesh, Span<const Vec3d> positions,
                       Span<const MeshMirrorBone> bones, const MeshMirrorPlane& plane) noexcept;

    // vertices 가운데 받는 쪽의 정점과, 주는 쪽의 정점을 짝으로 갖는 정점이 대상이다. 짝이 있는
    // 대상을 번호 차례로 targets에, 그 새 가중치를 mirrored에 쓴다. weights는 정점 번호로 찾는다.
    // 오류: 할당 실패.
    Result<void> Mirror(Span<const uint32> vertices, Span<const EditedBoneWeights> weights,
                        Array<uint32>& targets, Array<EditedBoneWeights>& mirrored) noexcept;
    // 마지막 Mirror에서 짝이 없던 대상의 수다.
    uint32 MissingCount() const noexcept {
        return missing_;
    }

    // 본 번호로 찾는 거울 본이다.
    Span<const uint32> Bones() const noexcept {
        return bones_.View();
    }

private:
    Array<uint32> bones_;
    // 정점 번호로 찾는 주는 쪽의 짝이다. 받는 쪽이 아니거나 짝이 없으면 InvalidMeshId다.
    Array<uint32> sources_;
    Array<bool> isTarget_;
    uint32 missing_ = 0;
};

// bones[bone]의 거울 본이다(UE UMirrorDataTable::FindBestMirroredBone). 이름의 왼쪽, 오른쪽 표시를
// 바꾼 본이 있으면 그것이다. 없으면 건너편 자리에서 2cm 안의 본 가운데 이름이 가장 비슷한 것,
// 그것도 없으면 가장 가까운 것이다. bone은 bones의 번호다.
ROCKS_MESHOPERATIONS_API uint32 FindMirroredBone(Span<const MeshMirrorBone> bones, uint32 bone,
                                                 const MeshMirrorPlane& plane) noexcept;

} // namespace rocks
