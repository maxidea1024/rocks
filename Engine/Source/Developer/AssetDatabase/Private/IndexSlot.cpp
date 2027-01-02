#include "IndexSlot.h"

#include <Base/Guid.h>
#include <Core/Algorithms.h>
#include <Core/Assert.h>

namespace rocks::asset_index_detail {

IndexSlot::IndexSlot(Allocator& allocator, AssetIndexEntry&& entry) noexcept
    : AssetIndexEntry(Move(entry)), references(allocator) {
}

Result<IndexSlot*> IndexSlot::TryMake(Allocator& allocator, AssetIndexEntry&& entry) noexcept {
    auto storage = allocator.Allocate(sizeof(IndexSlot), alignof(IndexSlot));
    if (!storage) {
        return Result<IndexSlot*>::Failure(storage.Error());
    }

    auto* slot = InitializeAt<IndexSlot>(storage.Value(), allocator, Move(entry));
    Array<IndexReference>& references = slot->references;
    if (auto reserved = references.TryReserve(slot->dependencies.Size()); !reserved) {
        Destroy(allocator, slot);
        return Result<IndexSlot*>::Failure(reserved.Error());
    }

    for (const PackageDependencyEntry& dependency : slot->dependencies) {
        IndexReference reference;
        reference.target = dependency.asset;
        reference.kinds = DependencyKindBit(dependency.kind);
        reference.from = slot;
        (void)references.TryPushBack(reference);
    }

    // 한 에셋을 여러 종류로 가리키면 하나로 모은다.
    algo::Sort(references.View(),
               [](const IndexReference& left, const IndexReference& right) noexcept {
                   return GuidLess(left.target.value, right.target.value);
               });
    usize kept = 0;
    for (usize at = 0; at < references.Size(); ++at) {
        if (kept != 0 && references[kept - 1].target == references[at].target) {
            references[kept - 1].kinds |= references[at].kinds;
            continue;
        }

        references[kept] = references[at];
        ++kept;
    }

    while (references.Size() > kept) {
        (void)references.TryPopBack();
    }

    return Result<IndexSlot*>::Success(slot);
}

void IndexSlot::Destroy(Allocator& allocator, AssetIndexEntry* entry) noexcept {
    auto* slot = static_cast<IndexSlot*>(entry);
    DestroyAt(slot);
    const bool released = allocator.Deallocate(slot).IsOk();
    ROCKS_ASSERT(released);
    (void)released;
}

} // namespace rocks::asset_index_detail
