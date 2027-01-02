#include "PlacedPrefabMoveRecord.h"
#include "RemapHandles.h"

#include <EditorBackend/Transactions/StepClaim.h>
#include <Object/InstancedStruct.h>
#include <Prefab/PrefabInstance.h>
#include <Prefab/PrefabLevelPlacements.h>
#include <Prefab/PrefabPlacement.generated.h>
#include <Prefab/PrefabSpawn.h>
#include <World/LevelTransform.h>
#include <World/World.h>

namespace rocks::editor::detail {

namespace {

bool SamePlace(const Transform& left, const Transform& right) noexcept {
    return left.translation == right.translation && left.rotation == right.rotation &&
           left.scale == right.scale;
}

} // namespace

PlacedPrefabMoveRecord::PlacedPrefabMoveRecord(Allocator& allocator, World& world,
                                               const PlacedPrefabServices& services) noexcept
    : world_(world), services_(services), entries_(allocator) {
}

Result<void> PlacedPrefabMoveRecord::Add(const PlacedPrefabTarget& target) noexcept {
    PlacedPrefabMoveEntry entry;
    entry.target = target;
    const PrefabInstanceRecord* record =
        services_.prefabs->FindInstance(services_.prefabs->FindInstanceByGuid(target.key));
    if (record != nullptr) {
        entry.before = record->transform;
        entry.after = entry.before;
        return entries_.TryPushBack(entry);
    }

    auto levelTransform = world_.GetLevelTransform(target.level);
    if (!levelTransform) {
        return Result<void>::Failure(levelTransform.Error());
    }

    Array<KeptPlacedPrefab> kept(entries_.GetAllocator());
    if (auto listed = AppendKeptPlacements(world_, *services_.placements, target.level, kept);
        !listed) {
        return listed;
    }

    for (const KeptPlacedPrefab& placement : kept) {
        if (placement.target.key == target.key) {
            entry.before = IsIdentityLevelTransform(levelTransform.Value())
                               ? placement.transform
                               : ApplyLevelTransformTo(levelTransform.Value(), placement.transform,
                                                       LevelTransformParts::All());
            entry.after = entry.before;
            return entries_.TryPushBack(entry);
        }
    }

    return Result<void>::Failure(ErrorCode::NotFound);
}

Result<void> PlacedPrefabMoveRecord::MoveTo(Span<const Transform> transforms) noexcept {
    if (transforms.Size() != entries_.Size()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (usize index = 0; index < entries_.Size(); ++index) {
        if (SamePlace(entries_[index].after, transforms[index])) {
            continue;
        }

        auto moved = MovePlacement(entries_[index].target, transforms[index]);
        if (moved) {
            continue;
        }

        for (usize undone = index; undone-- > 0;) {
            if (!SamePlace(entries_[undone].after, transforms[undone])) {
                (void)MovePlacement(entries_[undone].target, entries_[undone].after);
            }
        }

        return moved;
    }

    for (usize index = 0; index < entries_.Size(); ++index) {
        entries_[index].after = transforms[index];
        entries_[index].atBefore = false;
    }

    return Result<void>::Success();
}

void PlacedPrefabMoveRecord::DropUnmoved() noexcept {
    for (usize index = entries_.Size(); index-- > 0;) {
        if (SamePlace(entries_[index].before, entries_[index].after)) {
            (void)entries_.TryRemoveAt(index);
        }
    }
}

Result<void> PlacedPrefabMoveRecord::CheckApply() const noexcept {
    return world_.CheckSettle();
}

Result<void> PlacedPrefabMoveRecord::Apply(bool toRedoSide) noexcept {
    changed_ = 0;
    Result<void> first = Result<void>::Success();
    for (PlacedPrefabMoveEntry& entry : entries_) {
        if (entry.atBefore == toRedoSide) {
            continue;
        }

        auto moved = MovePlacement(entry.target, toRedoSide ? entry.before : entry.after);
        if (!moved && moved.Error() != ErrorCode::NotFound) {
            first = first ? Move(moved) : Move(first);
            continue;
        }

        changed_ += moved ? 1 : 0;
        entry.atBefore = toRedoSide;
    }

    return first;
}

Result<void> PlacedPrefabMoveRecord::MovePlacement(const PlacedPrefabTarget& target,
                                                   const Transform& to) noexcept {
    const PrefabInstanceId id = services_.prefabs->FindInstanceByGuid(target.key);
    if (services_.prefabs->FindInstance(id) != nullptr) {
        return SetPrefabInstanceTransform(*services_.prefabs, id, to);
    }

    return world_.HasLevel(target.level) ? MoveKept(target, to)
                                         : Result<void>::Failure(ErrorCode::NotFound);
}

Result<void> PlacedPrefabMoveRecord::MoveKept(const PlacedPrefabTarget& target,
                                              const Transform& to) noexcept {
    auto levelTransform = world_.GetLevelTransform(target.level);
    if (!levelTransform) {
        return Result<void>::Failure(levelTransform.Error());
    }

    InstancedStruct<> element;
    if (auto taken = services_.placements->TakeKept(target.level, target.instanceGuid, element);
        !taken) {
        return taken;
    }

    // 꺼낸 자리가 비어 있어 돌려놓기는 할당하지 않는다.
    if (PrefabPlacement* placement = element.Get<PrefabPlacement>(); placement != nullptr) {
        placement->transform =
            IsIdentityLevelTransform(levelTransform.Value())
                ? to
                : RemoveLevelTransformFrom(levelTransform.Value(), to, LevelTransformParts::All());
    }

    return services_.placements->ReturnKept(target.level, element);
}

usize PlacedPrefabMoveRecord::AppendChanged(Array<ObjectHandle>& revived,
                                            Array<ObjectHandle>& removed) const noexcept {
    (void)revived;
    (void)removed;
    return changed_;
}

bool PlacedPrefabMoveRecord::Covers(ObjectHandle handle) const noexcept {
    (void)handle;
    return false;
}

void PlacedPrefabMoveRecord::VisitPackageAnchors(PackageAnchorVisitor& visitor) const noexcept {
    for (const PlacedPrefabMoveEntry& entry : entries_) {
        if (!entry.target.level.IsNull()) {
            visitor.Visit(entry.target.level);
        }
    }
}

Result<void> PlacedPrefabMoveRecord::VisitClaims(StepClaimVisitor& visitor) const noexcept {
    for (const PlacedPrefabMoveEntry& entry : entries_) {
        visitor.Visit(StepClaim{entry.target.level, entry.target.key, StepClaimKind::Write});
        visitor.Visit(StepClaim{entry.target.level, {}, StepClaimKind::Use});
    }

    return Result<void>::Success();
}

Result<bool> PlacedPrefabMoveRecord::RemapObjects(const ObjectRemapTable& table) noexcept {
    bool changed = false;
    for (PlacedPrefabMoveEntry& entry : entries_) {
        changed = MapHandle(entry.target.level, table) || changed;
    }

    return Result<bool>::Success(changed);
}

usize PlacedPrefabMoveRecord::BoxCount() const noexcept {
    return entries_.Size();
}

} // namespace rocks::editor::detail
