#include "PlacedPrefabListingRecord.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "RemapHandles.h"

#include <EditorBackend/Transactions/StepClaim.h>
#include <Object/InstancedStruct.h>
#include <Prefab/PrefabInstance.h>
#include <Prefab/PrefabLevelPlacements.h>
#include <Prefab/PrefabPlacement.generated.h>
#include <Prefab/PrefabSpawn.h>
#include <World/World.h>

namespace rocks::editor::detail {

Result<void> ReadPlacedListing(const World& world, const PlacedPrefabServices& services,
                               const PlacedPrefabTarget& target,
                               PlacedPrefabListing& out) noexcept {
    const PrefabInstanceRecord* record =
        services.prefabs->FindInstance(services.prefabs->FindInstanceByGuid(target.key));
    if (record != nullptr) {
        out.folder = record->folderId;
        return out.label.TryAssign(record->label.View());
    }

    if (!world.HasLevel(target.level)) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    Array<InstancedStruct<>> kept(out.label.GetAllocator());
    if (auto listed = services.placements->CollectFailed(target.level, kept); !listed) {
        return listed;
    }

    for (const InstancedStruct<>& element : kept) {
        const PrefabPlacement* placement = element.Get<PrefabPlacement>();
        if (placement != nullptr && placement->instanceGuid == target.instanceGuid) {
            out.folder = placement->folderId;
            return out.label.TryAssign(placement->label.View());
        }
    }

    return Result<void>::Failure(ErrorCode::NotFound);
}

PlacedPrefabListingRecord::PlacedPrefabListingRecord(Allocator& allocator, World& world,
                                                     const PlacedPrefabServices& services) noexcept
    : world_(world), services_(services), entries_(allocator) {
}

Result<void> PlacedPrefabListingRecord::Add(const PlacedPrefabTarget& target,
                                            const StringView* label, const Guid* folder) noexcept {
    PlacedPrefabListingEntry entry(entries_.GetAllocator());
    entry.target = target;
    if (auto read = ReadPlacedListing(world_, services_, target, entry.before); !read) {
        return read;
    }

    entry.after.folder = folder != nullptr ? *folder : entry.before.folder;
    const StringView wanted = label != nullptr ? *label : entry.before.label.View();
    if (wanted == entry.before.label.View() && entry.after.folder == entry.before.folder) {
        return Result<void>::Success();
    }

    if (auto named = entry.after.label.TryAssign(wanted); !named) {
        return named;
    }

    return entries_.TryPushBack(Move(entry));
}

Result<void> PlacedPrefabListingRecord::CheckApply() const noexcept {
    return world_.CheckSettle();
}

Result<void> PlacedPrefabListingRecord::Apply(bool toRedoSide) noexcept {
    changed_ = 0;
    Result<void> first = Result<void>::Success();
    for (PlacedPrefabListingEntry& entry : entries_) {
        if (entry.atBefore == toRedoSide) {
            continue;
        }

        auto written = Write(entry.target, toRedoSide ? entry.before : entry.after);
        if (!written && written.Error() != ErrorCode::NotFound) {
            first = first ? Move(written) : Move(first);
            continue;
        }

        changed_ += written ? 1 : 0;
        entry.atBefore = toRedoSide;
    }

    return first;
}

Result<void> PlacedPrefabListingRecord::Write(const PlacedPrefabTarget& target,
                                              const PlacedPrefabListing& listing) noexcept {
    const PrefabInstanceId id = services_.prefabs->FindInstanceByGuid(target.key);
    if (services_.prefabs->FindInstance(id) != nullptr) {
        return SetPrefabInstanceListing(*services_.prefabs, id, listing.label.View(),
                                        listing.folder);
    }

    if (!world_.HasLevel(target.level)) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    InstancedStruct<> element;
    if (auto taken = services_.placements->TakeKept(target.level, target.instanceGuid, element);
        !taken) {
        return taken;
    }

    Result<void> written = Result<void>::Success();
    if (PrefabPlacement* placement = element.Get<PrefabPlacement>(); placement != nullptr) {
        written = placement->label.TryAssign(listing.label.View());
        if (written) {
            placement->folderId = listing.folder;
        }
    }

    // 꺼낸 자리가 비어 있어 돌려놓기는 할당하지 않는다.
    auto returned = services_.placements->ReturnKept(target.level, element);
    return written ? Move(returned) : Move(written);
}

usize PlacedPrefabListingRecord::AppendChanged(Array<ObjectHandle>& revived,
                                               Array<ObjectHandle>& removed) const noexcept {
    (void)revived;
    (void)removed;
    return changed_;
}

bool PlacedPrefabListingRecord::Covers(ObjectHandle handle) const noexcept {
    (void)handle;
    return false;
}

void PlacedPrefabListingRecord::VisitPackageAnchors(PackageAnchorVisitor& visitor) const noexcept {
    for (const PlacedPrefabListingEntry& entry : entries_) {
        if (!entry.target.level.IsNull()) {
            visitor.Visit(entry.target.level);
        }
    }
}

Result<void> PlacedPrefabListingRecord::VisitClaims(StepClaimVisitor& visitor) const noexcept {
    for (const PlacedPrefabListingEntry& entry : entries_) {
        visitor.Visit(StepClaim{entry.target.level, entry.target.key, StepClaimKind::Write});
        visitor.Visit(StepClaim{entry.target.level, {}, StepClaimKind::Use});
    }

    return Result<void>::Success();
}

Result<bool> PlacedPrefabListingRecord::RemapObjects(const ObjectRemapTable& table) noexcept {
    bool changed = false;
    for (PlacedPrefabListingEntry& entry : entries_) {
        changed = MapHandle(entry.target.level, table) || changed;
    }

    return Result<bool>::Success(changed);
}

usize PlacedPrefabListingRecord::BoxCount() const noexcept {
    return entries_.Size();
}

} // namespace rocks::editor::detail

#endif // ROCKS_WITH_EDITOR_DATA
