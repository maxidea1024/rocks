#pragma once

#include <Core/Delegate.h>
#include <DynamicMesh/MeshChange.h>
#include <MeshModelingTools/MeshToolChange.h>

namespace rocks {

class DynamicMesh;

} // namespace rocks

namespace rocks::editor {

// 도구가 고치는 메시의 변경이다(Docs/Design/MeshModeling 2.4절 — UE FMeshVertexChange와
// FMeshReplacementChange).
//
// 사용 예(붓질 하나가 끝났다):
//   MeshChange change(allocator);
//   if (auto captured = change.Capture(before, mesh_); !captured) { return captured; }
//   auto made = UniquePtr<MeshToolMeshChange>::TryMake(allocator, mesh_, Move(change),
//       Delegate<void()>::CreateRaw(this, &SculptTool::ShowMesh));
class ROCKS_MESHMODELINGTOOLS_API MeshToolMeshChange final : public MeshToolChange {
public:
    // mesh는 도구가 끝날 때까지 산다. changed는 되돌리거나 다시 한 뒤 불린다.
    MeshToolMeshChange(DynamicMesh& mesh, MeshChange&& change, Delegate<void()>&& changed) noexcept;

    Result<void> Apply() noexcept override;
    Result<void> Revert() noexcept override;
    usize ByteSize() const noexcept override;

private:
    DynamicMesh& mesh_;
    MeshChange change_;
    Delegate<void()> changed_;
};

} // namespace rocks::editor
