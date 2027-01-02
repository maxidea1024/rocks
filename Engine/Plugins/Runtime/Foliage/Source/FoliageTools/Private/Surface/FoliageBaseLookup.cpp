#include <FoliageTools/Surface/FoliageBaseLookup.h>

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Containers/Array.h>
#include <Core/Move.h>
#include <Foliage/Cells/FoliageCellComponent.generated.h>
#include <Foliage/Cells/FoliageCellComponent.h>
#include <Foliage/FoliageAllocator.h>
#include <World/EntityRef.h>
#include <World/World.h>

namespace rocks {

FoliageBaseLookup::FoliageBaseLookup(World& world) noexcept
    : world_(&world), known_(FoliageAllocator()) {
}

Result<ObjectHandle> FoliageBaseLookup::Find(const FoliageInstanceKey& key) noexcept {
    using Out = Result<ObjectHandle>;
    EntityRef entity(FoliageAllocator());
    ObjectHandle level;
    BaseKey known{key.cell, FoliageInstance::NoBase};
    bool isKnown = false;
    ObjectHandle resolved;
    auto read = world_->With<FoliageCellComponent>(
        key.cell, [&](const FoliageCellComponent& cell) noexcept -> Result<void> {
            using Read = Result<void>;
            if (key.block >= cell.Blocks().Size()) {
                return Read::Success();
            }

            const FoliageEditBlock& block = cell.Blocks()[key.block];
            const usize at = block.Find(key.id);
            if (at == block.instances.Size() || block.instances[at].base >= cell.Bases().Size()) {
                return Read::Success();
            }

            known.base = block.instances[at].base;
            if (const ObjectHandle* found = known_.Find(known)) {
                isKnown = true;
                resolved = *found;
                return Read::Success();
            }

            auto ref = cell.Bases()[known.base].component.ToRef(FoliageAllocator());
            if (!ref) {
                return Read::Failure(ref.Error());
            }

            auto owner = world_->GetActorLevel(cell.GetOwner());
            if (!owner) {
                return Read::Failure(owner.Error());
            }

            entity = Move(ref.Value());
            level = owner.Value();
            return Read::Success();
        });
    if (!read) {
        return Out::Failure(read.Error());
    }

    if (isKnown || known.base == FoliageInstance::NoBase) {
        return Out::Success(resolved);
    }

    resolved = world_->Resolve(entity, level);
    if (auto added = known_.Insert(known, resolved); !added) {
        return Out::Failure(added.Error());
    }

    return Out::Success(resolved);
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
