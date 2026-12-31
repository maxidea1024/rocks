#include <Renderer/SceneInstanceLods.h>

#include <Core/Move.h>

namespace rocks::render {

SceneInstanceLods::SceneInstanceLods(Allocator& allocator) noexcept
    : allocator_(&allocator), entries_(allocator) {
}

Result<void> SceneInstanceLods::Reserve(const SceneChangeList& changes, usize rowCount) noexcept {
    for (const RenderInstanceLods& update : changes.instanceLods) {
        const uint32 row = update.id.slot.index;
        if (update.lods.IsEmpty() || update.id.IsNull() || row >= rowCount) {
            continue;
        }

        if (row >= entries_.Size()) {
            if (auto grown = entries_.TryResize(rowCount); !grown) {
                return grown;
            }
        }

        if (!entries_[row]) {
            auto created = UniquePtr<Entry>::TryMake(*allocator_, *allocator_);
            if (!created) {
                return Result<void>::Failure(created.Error());
            }

            entries_[row] = Move(created.Value());
        }

        usize materials = 0;
        for (const RenderInstanceLod& lod : update.lods) {
            materials += lod.sectionMaterials.Size();
        }

        Entry& entry = *entries_[row];
        if (auto grown = entry.lods.TryEnsureCapacity(update.lods.Size()); !grown) {
            return grown;
        }

        if (auto grown = entry.materials.TryEnsureCapacity(materials); !grown) {
            return grown;
        }
    }

    return Result<void>::Success();
}

void SceneInstanceLods::Set(uint32 row, Span<const RenderInstanceLod> lods) noexcept {
    if (row >= entries_.Size() || !entries_[row]) {
        return;
    }

    Entry& entry = *entries_[row];
    entry.lods.Clear();
    entry.materials.Clear();
    // 자리는 Reserve가 잡았다.
    for (const RenderInstanceLod& lod : lods) {
        (void)entry.lods.TryPushBack(
            SceneInstanceLod{lod.lod, lod.mesh, static_cast<uint32>(entry.materials.Size()),
                             static_cast<uint32>(lod.sectionMaterials.Size()), lod.screenSize});
        (void)entry.materials.TryAppend(lod.sectionMaterials);
    }
}

Span<const SceneInstanceLod> SceneInstanceLods::Lods(uint32 row) const noexcept {
    return row < entries_.Size() && entries_[row] ? entries_[row]->lods.View()
                                                  : Span<const SceneInstanceLod>();
}

Span<const RenderMaterialId>
SceneInstanceLods::Materials(uint32 row, const SceneInstanceLod& lod) const noexcept {
    return entries_[row]->materials.View().Slice(lod.firstMaterial, lod.materialCount);
}

} // namespace rocks::render
