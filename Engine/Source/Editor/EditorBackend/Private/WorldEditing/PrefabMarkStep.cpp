#include "PrefabMarkStep.h"
#include "PrefabMarkStore.h"
#include "RemapHandles.h"

#include <EditorBackend/Transactions/StepClaim.h>

namespace rocks::editor::detail {

namespace {

usize NodeBytes(const PrefabExplicitNode& node) noexcept {
    usize bytes = node.units.IdCount() * sizeof(Guid);
    for (const PrefabExplicitKey& key : node.keys) {
        bytes += sizeof(PrefabExplicitKey) + key.key.Size();
    }

    return bytes;
}

void VisitNodeFields(ObjectHandle object, const PrefabExplicitNode& node,
                     StepClaimVisitor& visitor) noexcept {
    for (usize index = 0; index < node.units.Count(); ++index) {
        visitor.Visit(StepClaim{object, node.units.At(index)[0], StepClaimKind::Write});
    }

    for (const PrefabExplicitKey& key : node.keys) {
        visitor.Visit(StepClaim{object, key.field, StepClaimKind::Write});
    }
}

} // namespace

PrefabMarkStep::PrefabMarkStep(Allocator& allocator, PrefabMarkStore& store) noexcept
    : store_(store), entries_(allocator) {
}

Result<void> PrefabMarkStep::CheckApply() const noexcept {
    return Result<void>::Success();
}

Result<void> PrefabMarkStep::Apply(bool toRedoSide) noexcept {
    changed_ = 0;
    Result<void> first = Result<void>::Success();
    for (PrefabMarkEntry& entry : entries_) {
        if (entry.redoSide == toRedoSide) {
            continue;
        }

        if (PrefabExplicitOverrides* marks = store_.Find(entry.instance, entry.level);
            marks != nullptr) {
            const PrefabExplicitNode& add = toRedoSide ? entry.change.removed : entry.change.added;
            const PrefabExplicitNode& remove =
                toRedoSide ? entry.change.added : entry.change.removed;
            if (auto moved = marks->ChangeNode(entry.address, add, remove); !moved) {
                first = first ? Result<void>::Failure(moved.Error()) : Move(first);
                continue;
            }

            ++changed_;
        }

        entry.redoSide = toRedoSide;
    }

    return first;
}

usize PrefabMarkStep::AppendChanged(Array<ObjectHandle>& revived,
                                    Array<ObjectHandle>& removed) const noexcept {
    (void)revived;
    (void)removed;
    return changed_;
}

bool PrefabMarkStep::Covers(ObjectHandle handle) const noexcept {
    (void)handle;
    return false;
}

void PrefabMarkStep::VisitPackageAnchors(PackageAnchorVisitor& visitor) const noexcept {
    for (const PrefabMarkEntry& entry : entries_) {
        if (!entry.level.IsNull()) {
            visitor.Visit(entry.level);
        }
    }
}

Result<void> PrefabMarkStep::VisitClaims(StepClaimVisitor& visitor) const noexcept {
    for (const PrefabMarkEntry& entry : entries_) {
        if (!entry.object.IsNull()) {
            VisitNodeFields(entry.object, entry.change.added, visitor);
            VisitNodeFields(entry.object, entry.change.removed, visitor);
        }
    }

    return Result<void>::Success();
}

Result<bool> PrefabMarkStep::RemapObjects(const ObjectRemapTable& table) noexcept {
    bool changed = false;
    for (PrefabMarkEntry& entry : entries_) {
        changed = MapHandle(entry.object, table) || changed;
        changed = MapHandle(entry.level, table) || changed;
    }

    return Result<bool>::Success(changed);
}

usize PrefabMarkStep::BoxCount() const noexcept {
    return entries_.Size();
}

usize PrefabMarkStep::SnapshotBytes() const noexcept {
    usize bytes = entries_.Size() * sizeof(PrefabMarkEntry);
    for (const PrefabMarkEntry& entry : entries_) {
        bytes += entry.address.instancePath.Size() * sizeof(Guid) + NodeBytes(entry.change.added) +
                 NodeBytes(entry.change.removed);
    }

    return bytes;
}

} // namespace rocks::editor::detail
