#include <Core/Move.h>
#include <MeshModelingTools/MeshToolMeshChange.h>

namespace rocks::editor {

MeshToolMeshChange::MeshToolMeshChange(DynamicMesh& mesh, MeshChange&& change,
                                       Delegate<void()>&& changed) noexcept
    : mesh_(mesh), change_(Move(change)), changed_(Move(changed)) {
}

Result<void> MeshToolMeshChange::Apply() noexcept {
    auto applied = change_.Apply(mesh_);
    if (applied) {
        (void)changed_.ExecuteIfBound();
    }

    return applied;
}

Result<void> MeshToolMeshChange::Revert() noexcept {
    auto reverted = change_.Revert(mesh_);
    if (reverted) {
        (void)changed_.ExecuteIfBound();
    }

    return reverted;
}

usize MeshToolMeshChange::ByteSize() const noexcept {
    return sizeof(*this) + change_.ByteSize();
}

} // namespace rocks::editor
