#pragma once

#include <Core/Containers/Array.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <MeshOperations/MeshElementKind.h>
#include <MeshOperations/MeshPickRay.h>
#include <MeshOperations/MeshPickVolume.h>

namespace rocks {

class DynamicMesh;
class MeshBrushSurface;

// 화면에서 가리킨 정점, 모서리, 면을 찾는다(Docs/Design/MeshModeling 7.2절 — UE
// FMeshTopologySelector). 자리는 surface의 것을 쓰므로 자세를 입힌 모양에서 집을 수 있다.
//
// 사용 예:
//   MeshElementPicker picker(allocator);
//   Array<uint32> hits(allocator);
//   if (auto picked = picker.Pick(mesh, surface, MeshElementKind::Edge, ray, hits); picked) {
//       Highlight(hits.View());
//   }
//
// surface는 mesh로 지은 것이어야 한다. 한 번에 한 스레드만 쓴다.
class ROCKS_MESHOPERATIONS_API MeshElementPicker {
public:
    explicit MeshElementPicker(Allocator& allocator) noexcept;

    // ray에 닿고 면에 가리지 않은 요소의 번호를 out에 채운다. 여럿이면 포인터와 눈에 가까운 것,
    // 면은 가장 가까운 것이다. 직교(ray.slope가 0)면 맞은 것이 처음이고, 그 뒤에 겹쳐 보이는 것이
    // 이어진다. 없으면 out이 빈다. 오류: 할당 실패.
    Result<void> Pick(const DynamicMesh& mesh, const MeshBrushSurface& surface,
                      MeshElementKind kind, const MeshPickRay& ray, Array<uint32>& out) noexcept;
    // volume에 조금이라도 걸친 요소를 번호 차례로 out에 채운다. 가려진 것도 든다. 오류: 할당 실패.
    Result<void> PickInside(const DynamicMesh& mesh, const MeshBrushSurface& surface,
                            MeshElementKind kind, const MeshPickVolume& volume,
                            Array<uint32>& out) const noexcept;

private:
    struct Candidate {
        uint32 id = 0;
        // 광선과 눈에서 먼 정도다. 작을수록 좋다.
        double score = 0.0;
        double depth = 0.0;
        // 광선에 가장 가까운 자리다.
        Vec3d at{};
    };

    // 정점이나 모서리 가운데 보이는 가장 좋은 것이다. 닿은 것은 모두 candidates_에 남는다.
    Result<Optional<Candidate>> FindNearest(const DynamicMesh& mesh,
                                            const MeshBrushSurface& surface, MeshElementKind kind,
                                            const MeshPickRay& ray) noexcept;
    // 직교에서 겹쳐 보이는 것을 찾는다. 옆으로 선 요소가 없으면 out이 빈다.
    Result<void> AddAlignedVertices(const MeshPickRay& ray, const Candidate& nearest,
                                    Array<uint32>& out) const noexcept;
    Result<void> AddAlignedEdges(const DynamicMesh& mesh, Span<const Vec3d> positions,
                                 const MeshPickRay& ray, const Candidate& nearest,
                                 Array<uint32>& out) const noexcept;
    Result<void> AddEdgesAlongView(const DynamicMesh& mesh, Span<const Vec3d> positions,
                                   const MeshPickRay& ray, const Candidate& nearest,
                                   Array<uint32>& out) const noexcept;
    Result<void> AddFacesAlongView(const DynamicMesh& mesh, Span<const Vec3d> positions,
                                   const MeshPickRay& ray, const Candidate& nearest,
                                   Array<uint32>& out) const noexcept;

    Array<uint32> triangles_;
    Array<Candidate> candidates_;
};

} // namespace rocks
