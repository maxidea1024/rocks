#pragma once

#include "DynamicMeshDrawLayout.h"

#include <Core/Memory/SharedPtr.h>
#include <WorldIntegration/Meshes/SceneMesh.h>

namespace rocks::detail {

// Refresh가 한 일이다.
enum class DynamicMeshDrawChange : uint8 {
    // 같은 장면 메시의 정점 값만 바꾸었다. 장면이 스스로 알아챈다.
    VerticesUpdated,
    // 장면 메시를 새로 만들었거나 없앴다. 렌더 상태를 다시 만들어야 한다.
    MeshReplaced
};

// 편집 메시를 그리는 장면 메시 하나를 갖고, 메시가 바뀔 때 되도록 적게
// 고친다(Docs/Design/DynamicMesh 6.4절). 무엇이 바뀌었는지 묻지 않고 배치를 견주어 안다.
//
// 사용 예:
//   auto refreshed = drawing_.Refresh(mesh_, options_);
//   if (!refreshed) { ... 그리지 않는다 ... }
//   if (refreshed.Value() == DynamicMeshDrawChange::MeshReplaced) {
//   MarkRenderStateDirtyIfPresent(); }
class ROCKS_DYNAMICMESHFRAMEWORK_API DynamicMeshDrawing {
public:
    explicit DynamicMeshDrawing(Allocator& allocator) noexcept : layout_(allocator) {
    }

    // mesh의 지금 모양을 그리게 한다. 실패하면 장면 메시를 놓는다(옛 모양을 그리지 않는다). 오류:
    // float에 담을 수 없는 위치면 Overflow, 정점이 너무 많으면 CapacityExceeded, 그 밖은 allocator
    // 오류다.
    Result<DynamicMeshDrawChange> Refresh(const DynamicMesh& mesh,
                                          const DynamicMeshDrawOptions& options) noexcept;

    // 배치가 그대로면 정점 값만 바꾸고 참이다. 메시를 새로 만들어야 하면 아무것도 하지 않고
    // 거짓이다. 그러면 앞 모양이 남으므로, 다음에 장면을 맞출 때 Refresh를 부른다. 한 프레임에 여러
    // 번 고쳐도 한 번만 만든다. 오류: Refresh와 같다(장면 메시를 놓는다).
    Result<bool> TryUpdate(const DynamicMesh& mesh, const DynamicMeshDrawOptions& options) noexcept;

    // 그릴 삼각형이 없으면 null이다.
    const SharedPtr<SceneMesh>& Mesh() const noexcept {
        return mesh_;
    }

    // 장면 메시의 section과 차례가 같다.
    Span<const DynamicMeshDrawSection> Sections() const noexcept {
        return layout_.Sections();
    }

    // 장면 메시를 놓는다. 다음 Refresh가 새로 만든다.
    void Release() noexcept;

private:
    Result<DynamicMeshDrawChange> Apply(const DynamicMesh& mesh,
                                        const DynamicMeshDrawOptions& options) noexcept;
    // next가 지금 배치와 같으면 정점 값을 바꾸고 참이다.
    Result<bool> ApplyVertices(const DynamicMeshDrawLayout& next, const DynamicMesh& mesh,
                               const DynamicMeshDrawOptions& options) noexcept;
    Result<void> Create(const DynamicMeshDrawLayout& layout, const DynamicMesh& mesh,
                        const DynamicMeshDrawOptions& options) noexcept;
    Result<void> UpdateVertices(const DynamicMesh& mesh,
                                const DynamicMeshDrawOptions& options) noexcept;

    DynamicMeshDrawLayout layout_;
    SharedPtr<SceneMesh> mesh_;
};

} // namespace rocks::detail
