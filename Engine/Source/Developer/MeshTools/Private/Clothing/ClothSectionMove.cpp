#include "ClothSectionMove.h"

#include <Mesh/SkeletalMesh/SkeletalMesh.h>
#include <Mesh/SkeletalMesh/SkeletalMeshSourceLod.h>

// 천 바인딩 옮기기다(Docs/Design/MeshEditor 10.14절 3·19.2절).
namespace rocks {

Result<void> cloth_section_move::DetachCloth(SkeletalMesh& mesh, uint32 lod,
                                             Array<SkeletalMeshClothBinding>& out) noexcept {
    const usize first = out.Size();
    if (auto copied = out.TryAppend(mesh.sourceLods[lod].clothBindings.View()); !copied) {
        return copied;
    }

    for (usize index = first; index < out.Size(); ++index) {
        if (auto unbound = UnbindCloth(mesh, ClothEditContext{}, lod, out[index].section);
            !unbound) {
            return Result<void>::Failure(unbound.Error());
        }
    }

    return Result<void>::Success();
}

Result<void> cloth_section_move::AttachCloth(SkeletalMesh& mesh, uint32 lod,
                                             Span<const SkeletalMeshClothBinding> bindings,
                                             Span<const uint32> previousOf,
                                             Array<LostClothBinding>& lost) noexcept {
    for (const SkeletalMeshClothBinding& binding : bindings) {
        usize section = 0;
        while (section < previousOf.Size() && previousOf[section] != binding.section) {
            ++section;
        }

        Result<void> bound = Result<void>::Failure(ErrorCode::NotFound);
        if (section < previousOf.Size()) {
            bound = BindCloth(mesh, ClothEditContext{}, lod, static_cast<uint32>(section),
                              binding.dataIndex, binding.clothLod);
        }

        if (bound) {
            continue;
        }

        if (bound.Error() == ErrorCode::OutOfMemory) {
            return bound;
        }

        if (auto added = lost.TryPushBack(LostClothBinding{lod, binding.dataIndex}); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
