#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "FoliageStrokeEdits.h"

#include <Core/Algorithms.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/Matrix4.h>
#include <Core/Move.h>
#include <Foliage/Cells/FoliageCellComponent.generated.h>
#include <Foliage/Cells/FoliageCellComponent.h>
#include <FoliageTools/Search/FoliageInstanceSearch.h>
#include <World/World.h>

namespace rocks {

namespace {

constexpr LogCategory LogFoliageStroke{"FoliageStroke"};

void SortFoliageById(Array<FoliageInstance>& instances) noexcept {
    algo::Sort(instances.View(),
               [](const FoliageInstance& left, const FoliageInstance& right) noexcept {
                   return left.id < right.id;
               });
}

// 둘 다에 같은 값으로 있는 식생을 뺀다. 둘 다 식생 번호 순이다.
void DropUnchangedFoliage(Array<FoliageInstance>& before, Array<FoliageInstance>& after) noexcept {
    usize keptBefore = 0;
    usize keptAfter = 0;
    usize next = 0;
    for (usize index = 0; index < before.Size(); ++index) {
        while (next < after.Size() && after[next].id < before[index].id) {
            after[keptAfter++] = after[next++];
        }

        if (next < after.Size() && after[next] == before[index]) {
            ++next;
            continue;
        }

        before[keptBefore++] = before[index];
    }

    while (next < after.Size()) {
        after[keptAfter++] = after[next++];
    }

    // 줄이는 것이라 실패하지 않는다.
    (void)before.TryResize(keptBefore);
    (void)after.TryResize(keptAfter);
}

} // namespace

FoliageStrokeEdits::FoliageStrokeEdits(World& world, FoliageInstanceSearch& search) noexcept
    : world_(&world), search_(&search) {
}

FoliageStrokeEdits::Edit* FoliageStrokeEdits::FindKnown(ObjectHandle cell,
                                                        uint32 block) const noexcept {
    for (const UniquePtr<Edit>& edit : edits_) {
        if (edit->cell == cell && edit->block == block) {
            return edit.Get();
        }
    }

    return nullptr;
}

Result<FoliageStrokeEdits::Edit*> FoliageStrokeEdits::FindEdit(ObjectHandle cell,
                                                               uint32 block) noexcept {
    using Out = Result<Edit*>;
    if (Edit* known = FindKnown(cell, block)) {
        return Out::Success(known);
    }

    auto made = UniquePtr<Edit>::TryMake(FoliageAllocator());
    if (!made) {
        return Out::Failure(made.Error());
    }

    Edit* edit = made.Value().Get();
    edit->cell = cell;
    edit->block = block;
    if (auto pushed = edits_.TryPushBack(Move(made.Value())); !pushed) {
        return Out::Failure(pushed.Error());
    }

    return Out::Success(edit);
}

Result<void> FoliageStrokeEdits::Add(ObjectHandle cell, uint32 block,
                                     Span<FoliageInstance> instances) noexcept {
    auto edit = FindEdit(cell, block);
    if (!edit) {
        return Result<void>::Failure(edit.Error());
    }

    // 자리를 먼저 잡아, 칸을 고친 뒤에는 실패하지 않게 한다.
    HashSet<uint32>& added = edit.Value()->added;
    if (auto reserved = added.Reserve(added.Count() + instances.Size()); !reserved) {
        return reserved;
    }

    Array<uint32> ids(FoliageAllocator());
    uint64 before = 0;
    uint64 after = 0;
    auto changed = world_->With<FoliageCellComponent>(
        cell, [&](FoliageCellComponent& component) noexcept -> Result<void> {
            before = component.BlockRevision(block);
            auto result = component.AddInstances(block, instances, ids);
            after = component.BlockRevision(block);
            return result;
        });
    if (!changed) {
        return changed;
    }

    for (usize index = 0; index < ids.Size(); ++index) {
        instances[index].id = ids[index];
        (void)added.Add(ids[index]);
    }

    search_->NoteChange(cell, block, before, after, {}, instances);
    return Result<void>::Success();
}

Result<void> FoliageStrokeEdits::Remove(ObjectHandle cell, uint32 block,
                                        Span<const uint32> ids) noexcept {
    auto edit = FindEdit(cell, block);
    if (!edit) {
        return Result<void>::Failure(edit.Error());
    }

    Edit& changes = *edit.Value();
    if (auto reserved = changes.originals.Reserve(changes.originals.Count() + ids.Size());
        !reserved) {
        return reserved;
    }

    Array<FoliageInstance> removed(FoliageAllocator());
    if (auto reserved = removed.TryReserve(ids.Size()); !reserved) {
        return reserved;
    }

    uint64 before = 0;
    uint64 after = 0;
    auto changed = world_->With<FoliageCellComponent>(
        cell, [&](FoliageCellComponent& component) noexcept -> Result<void> {
            if (block >= component.Blocks().Size()) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            const FoliageEditBlock& current = component.Blocks()[block];
            for (const uint32 id : ids) {
                const usize at = current.Find(id);
                if (at < current.instances.Size()) {
                    (void)removed.TryPushBack(current.instances[at]);
                }
            }

            before = current.revision;
            auto result = component.RemoveInstances(block, ids);
            after = component.BlockRevision(block);
            return result;
        });
    if (!changed) {
        return changed;
    }

    for (const FoliageInstance& instance : removed) {
        // 획이 더한 것이면 처음 값이 없다. 이미 고친 것이면 처음 값이 남아 있다.
        if (!changes.added.Erase(instance.id)) {
            (void)changes.originals.Insert(instance.id, instance);
        }
    }

    search_->NoteChange(cell, block, before, after, removed.View(), {});
    return Result<void>::Success();
}

Result<void> FoliageStrokeEdits::Set(ObjectHandle cell, uint32 block,
                                     const FoliageInstance& instance) noexcept {
    auto edit = FindEdit(cell, block);
    if (!edit) {
        return Result<void>::Failure(edit.Error());
    }

    Edit& changes = *edit.Value();
    if (auto reserved = changes.originals.Reserve(changes.originals.Count() + 1); !reserved) {
        return reserved;
    }

    const Span<const FoliageInstance> one(&instance, 1);
    FoliageInstance old;
    uint64 before = 0;
    uint64 after = 0;
    auto changed = world_->With<FoliageCellComponent>(
        cell, [&](FoliageCellComponent& component) noexcept -> Result<void> {
            if (block >= component.Blocks().Size()) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            const FoliageEditBlock& current = component.Blocks()[block];
            const usize at = current.Find(instance.id);
            if (at == current.instances.Size()) {
                return Result<void>::Failure(ErrorCode::NotFound);
            }

            old = current.instances[at];
            before = current.revision;
            auto result = component.SetInstances(block, one);
            after = component.BlockRevision(block);
            return result;
        });
    if (!changed) {
        return changed;
    }

    if (!changes.added.Contains(instance.id)) {
        // 이미 고친 것이면 처음 값이 남아 있다.
        (void)changes.originals.Insert(instance.id, old);
    }

    search_->NoteChange(cell, block, before, after, Span<const FoliageInstance>(&old, 1), one);
    return Result<void>::Success();
}

bool FoliageStrokeEdits::IsAdded(const FoliageInstanceKey& key) const noexcept {
    const Edit* edit = FindKnown(key.cell, key.block);
    return edit != nullptr && edit->added.Contains(key.id);
}

usize FoliageStrokeEdits::CountAtStart(const SoftObjectRef<FoliageType>& type, const Vec3d& center,
                                       double radius,
                                       Span<const FoliageFoundInstance> now) const noexcept {
    usize count = 0;
    for (const FoliageFoundInstance& found : now) {
        const Edit* edit = FindKnown(found.key.cell, found.key.block);
        const bool isUntouched = edit == nullptr || (!edit->added.Contains(found.key.id) &&
                                                     !edit->originals.Contains(found.key.id));
        count += isUntouched ? 1 : 0;
    }

    for (const UniquePtr<Edit>& edit : edits_) {
        (void)world_->With<FoliageCellComponent>(
            edit->cell, [&](const FoliageCellComponent& component) noexcept {
                if (edit->block >= component.Types().Size() ||
                    component.Types()[edit->block] != type) {
                    return;
                }

                const Mat4d toWorld = component.WorldMatrix();
                edit->originals.ForEach([&](uint32, const FoliageInstance& value) noexcept {
                    const Vec3d at = toWorld.TransformPoint(Vec3d(value.position));
                    count += (at - center).LengthSquared() <= radius * radius ? 1 : 0;
                });
            });
    }

    return count;
}

Result<void> FoliageStrokeEdits::BuildChange(const Edit& edit,
                                             FoliageBlockChange& out) const noexcept {
    out.cell = edit.cell;
    out.block = edit.block;
    const usize most = edit.originals.Count() + edit.added.Count();
    if (auto reserved = out.before.TryReserve(edit.originals.Count()); !reserved) {
        return reserved;
    }

    if (auto reserved = out.after.TryReserve(most); !reserved) {
        return reserved;
    }

    const bool isAlive =
        world_
            ->With<FoliageCellComponent>(
                edit.cell,
                [&](const FoliageCellComponent& component) noexcept {
                    if (edit.block >= component.Blocks().Size()) {
                        return;
                    }

                    const FoliageEditBlock& current = component.Blocks()[edit.block];
                    const auto keep = [&](uint32 id) noexcept {
                        const usize at = current.Find(id);
                        if (at < current.instances.Size()) {
                            (void)out.after.TryPushBack(current.instances[at]);
                        }
                    };
                    edit.originals.ForEach([&](uint32 id, const FoliageInstance& value) noexcept {
                        (void)out.before.TryPushBack(value);
                        keep(id);
                    });
                    edit.added.ForEach([&](uint32 id) noexcept { keep(id); });
                })
            .IsOk();
    if (!isAlive) {
        return Result<void>::Success();
    }

    SortFoliageById(out.before);
    SortFoliageById(out.after);
    DropUnchangedFoliage(out.before, out.after);
    return Result<void>::Success();
}

Result<void> FoliageStrokeEdits::BuildChanges(Array<FoliageBlockChange>& out) const noexcept {
    for (const UniquePtr<Edit>& edit : edits_) {
        FoliageBlockChange change;
        if (auto built = BuildChange(*edit, change); !built) {
            return built;
        }

        if (change.before.IsEmpty() && change.after.IsEmpty()) {
            continue;
        }

        if (auto pushed = out.TryPushBack(Move(change)); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

void FoliageStrokeEdits::Revert() noexcept {
    for (const UniquePtr<Edit>& edit : edits_) {
        FoliageBlockChange change;
        auto reverted = BuildChange(*edit, change);
        if (reverted && (!change.before.IsEmpty() || !change.after.IsEmpty())) {
            reverted = ApplyFoliageChange(*world_, change, true);
        }

        if (!reverted) {
            Log::Error(LogFoliageStroke,
                       "Could not put back the foliage changed by a cancelled brush stroke: "
                       "{Error}",
                       reverted.Error());
        }
    }

    edits_.Clear();
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
