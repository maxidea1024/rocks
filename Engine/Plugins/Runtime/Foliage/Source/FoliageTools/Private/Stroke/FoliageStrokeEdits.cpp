#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Actors/FoliageActorPlace.h"
#include "FoliageCommit.h"
#include "FoliageStrokeEdits.h"

#include <Core/Algorithms.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Guid.h>
#include <Core/Math/Matrix4.h>
#include <Core/Move.h>
#include <Foliage/Cells/FoliageCellComponent.generated.h>
#include <Foliage/Cells/FoliageCellComponent.h>
#include <FoliageTools/Search/FoliageInstanceSearch.h>
#include <World/World.h>

namespace rocks {

namespace {

constexpr LogCategory LogFoliageStroke{"FoliageStroke"};

template <class Value>
void SortFoliageById(Array<Value>& values) noexcept {
    algo::Sort(values.View(),
               [](const Value& left, const Value& right) noexcept { return left.id < right.id; });
}

Result<void> CopyFoliageVolume(const SoftEntityId& from, SoftEntityId& to) noexcept {
    if (auto copied = to.subPath.TryAssign(from.subPath.View()); !copied) {
        return copied;
    }

    to.entity = from.entity;
    return Result<void>::Success();
}

// 묶음에서 지울 식생의 Actor를 known에 적고 actors에 담는다.
Result<void> NoteRemovedActors(const FoliageCellComponent& component, uint32 block,
                               Span<const uint32> ids, HashMap<uint32, Guid>& known,
                               Array<Guid>& actors) noexcept {
    if (component.Actors().IsEmpty()) {
        return Result<void>::Success();
    }

    for (const uint32 id : ids) {
        const Guid actor = component.FindActor(block, id);
        if (actor == Guid{}) {
            continue;
        }

        if (auto pushed = actors.TryPushBack(actor); !pushed) {
            return pushed;
        }

        if (auto added = known.Insert(id, actor); !added) {
            return Result<void>::Failure(added.Error());
        }
    }

    return Result<void>::Success();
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
    : world_(&world), search_(&search), actors_(world) {
}

FoliageStrokeEdits::Edit* FoliageStrokeEdits::FindKnown(ObjectHandle cell,
                                                        uint32 block) const noexcept {
    Edit* const* known = known_.Find(FoliageRowKey{cell, block});
    return known != nullptr ? *known : nullptr;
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

    if (auto added = known_.Insert(FoliageRowKey{cell, block}, edit); !added) {
        (void)edits_.TryRemoveAt(edits_.Size() - 1);
        return Out::Failure(added.Error());
    }

    return Out::Success(edit);
}

Result<void> FoliageStrokeEdits::Add(ObjectHandle cell, uint32 block,
                                     Span<FoliageInstance> instances, TypeId actorClass) noexcept {
    auto edit = AddInstances(cell, block, instances);
    if (!edit) {
        return Result<void>::Failure(edit.Error());
    }

    if (actorClass == TypeId{}) {
        return Result<void>::Success();
    }

    edit.Value()->actorClass = actorClass;
    return actors_.Show(cell, block, actorClass, instances);
}

Result<FoliageStrokeEdits::Edit*>
FoliageStrokeEdits::AddInstances(ObjectHandle cell, uint32 block,
                                 Span<FoliageInstance> instances) noexcept {
    using Out = Result<Edit*>;
    auto edit = FindEdit(cell, block);
    if (!edit) {
        return edit;
    }

    // 자리를 먼저 잡아, 칸을 고친 뒤에는 실패하지 않게 한다.
    HashSet<uint32>& added = edit.Value()->added;
    if (auto reserved = added.Reserve(added.Count() + instances.Size()); !reserved) {
        return Out::Failure(reserved.Error());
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
        return Out::Failure(changed.Error());
    }

    for (usize index = 0; index < ids.Size(); ++index) {
        instances[index].id = ids[index];
        (void)added.Add(ids[index]);
    }

    search_->NoteChange(cell, block, before, after, {}, instances);
    return edit;
}

Result<void> FoliageStrokeEdits::Remove(ObjectHandle cell, uint32 block,
                                        Span<const uint32> ids) noexcept {
    Array<Guid> actors(FoliageAllocator());
    if (auto removed = RemoveInstances(cell, block, ids, actors); !removed) {
        return removed;
    }

    for (const Guid& entity : actors) {
        const ObjectHandle actor = ResolveFoliageActor(*world_, cell, entity);
        if (actor.IsNull()) {
            continue;
        }

        if (auto hidden = actors_.Hide(actor); !hidden) {
            return hidden;
        }
    }

    return Result<void>::Success();
}

Result<void> FoliageStrokeEdits::RemoveInstances(ObjectHandle cell, uint32 block,
                                                 Span<const uint32> ids,
                                                 Array<Guid>& actors) noexcept {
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

            if (auto noted =
                    NoteRemovedActors(component, block, ids, changes.removedActors, actors);
                !noted) {
                return noted;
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
        if (changes.added.Erase(instance.id)) {
            actors_.Drop(FoliageInstanceKey{cell, block, instance.id});
        } else {
            (void)changes.originals.Insert(instance.id, instance);
        }
    }

    search_->NoteChange(cell, block, before, after, removed.View(), {});
    return Result<void>::Success();
}

Result<void> FoliageStrokeEdits::MoveTo(ObjectHandle cell, uint32 block, Span<const uint32> ids,
                                        ObjectHandle newCell, uint32 newBlock,
                                        Span<FoliageInstance> instances, TypeId actorClass,
                                        MovedActors actors) noexcept {
    using Out = Result<void>;
    if (ids.Size() != instances.Size() || (cell == newCell && block == newBlock)) {
        return Out::Failure(ErrorCode::InvalidArgument);
    }

    // 옛 줄은 식생과 함께 사라지므로 먼저 읽는다. ids의 차례다.
    Array<FoliageInstanceActor> rows(FoliageAllocator());
    if (actors == MovedActors::Keep) {
        auto read = world_->With<FoliageCellComponent>(
            cell, [&](const FoliageCellComponent& component) noexcept -> Out {
                if (component.Actors().IsEmpty()) {
                    return Out::Success();
                }

                if (auto reserved = rows.TryReserve(ids.Size()); !reserved) {
                    return reserved;
                }

                for (const uint32 id : ids) {
                    (void)rows.TryPushBack(FoliageInstanceActor{0, component.FindActor(block, id)});
                }

                return Out::Success();
            });
        if (!read) {
            return read;
        }
    }

    Array<Guid> removed(FoliageAllocator());
    if (auto gone = RemoveInstances(cell, block, ids, removed); !gone) {
        return gone;
    }

    auto edit = AddInstances(newCell, newBlock, instances);
    if (!edit) {
        return Out::Failure(edit.Error());
    }

    if (!(actorClass == TypeId{})) {
        edit.Value()->actorClass = actorClass;
    }

    // 새 번호는 instances의 차례로 커진다. Actor가 없는 줄은 뺀다.
    usize kept = 0;
    for (usize index = 0; index < rows.Size(); ++index) {
        if (!(rows[index].actor == Guid{})) {
            rows[kept++] = FoliageInstanceActor{instances[index].id, rows[index].actor};
        }
    }

    if (kept == 0) {
        return Out::Success();
    }

    (void)rows.TryResize(kept);
    edit.Value()->hasMovedActors = true;
    return world_->With<FoliageCellComponent>(newCell,
                                              [&](FoliageCellComponent& component) noexcept {
                                                  return component.SetActors(newBlock, rows.View());
                                              });
}

Result<void> FoliageStrokeEdits::Set(ObjectHandle cell, uint32 block,
                                     Span<const FoliageInstance> instances) noexcept {
    auto edit = FindEdit(cell, block);
    if (!edit) {
        return Result<void>::Failure(edit.Error());
    }

    Edit& changes = *edit.Value();
    if (auto reserved = changes.originals.Reserve(changes.originals.Count() + instances.Size());
        !reserved) {
        return reserved;
    }

    Array<FoliageInstance> old(FoliageAllocator());
    if (auto reserved = old.TryReserve(instances.Size()); !reserved) {
        return reserved;
    }

    // 진짜 Actor가 있는 식생의 Actor다. instances의 차례이고, 묶음에 Actor가 없으면 비어 있다.
    Array<Guid> entities(FoliageAllocator());
    Transform place;
    uint64 before = 0;
    uint64 after = 0;
    auto changed = world_->With<FoliageCellComponent>(
        cell, [&](FoliageCellComponent& component) noexcept -> Result<void> {
            if (block >= component.Blocks().Size()) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            const FoliageEditBlock& current = component.Blocks()[block];
            if (!component.Actors().IsEmpty()) {
                if (auto reserved = entities.TryReserve(instances.Size()); !reserved) {
                    return reserved;
                }
            }

            for (const FoliageInstance& instance : instances) {
                const usize at = current.Find(instance.id);
                if (at == current.instances.Size()) {
                    return Result<void>::Failure(ErrorCode::NotFound);
                }

                (void)old.TryPushBack(current.instances[at]);
                if (!component.Actors().IsEmpty()) {
                    (void)entities.TryPushBack(component.FindActor(block, instance.id));
                }
            }

            place = component.WorldTransformOrComponents();
            before = current.revision;
            auto result = component.SetInstances(block, instances);
            after = component.BlockRevision(block);
            return result;
        });
    if (!changed) {
        return changed;
    }

    for (const FoliageInstance& value : old) {
        if (!changes.added.Contains(value.id)) {
            // 이미 고친 것이면 처음 값이 남아 있다.
            (void)changes.originals.Insert(value.id, value);
        }
    }

    search_->NoteChange(cell, block, before, after, old.View(), instances);
    // 놓는 것이 Actor가 아니면 미리보기도 없다.
    if (entities.IsEmpty() && changes.actorClass == TypeId{}) {
        return Result<void>::Success();
    }

    for (usize index = 0; index < instances.Size(); ++index) {
        const Transform moved = FoliageActorTransform(place, instances[index]);
        const Guid entity = entities.IsEmpty() ? Guid{} : entities[index];
        const ObjectHandle actor =
            entity == Guid{} ? ObjectHandle{} : ResolveFoliageActor(*world_, cell, entity);
        auto placed = Result<void>::Success();
        if (entity == Guid{}) {
            placed = actors_.Place(FoliageInstanceKey{cell, block, instances[index].id}, moved);
        } else if (!actor.IsNull()) {
            placed = MoveFoliageActor(*world_, actor, moved);
        }

        if (!placed) {
            return placed;
        }
    }

    return Result<void>::Success();
}

Result<void> FoliageStrokeEdits::SetBase(ObjectHandle cell, uint32 base,
                                         const FoliageBaseRef& value) noexcept {
    const FoliageRowKey key{cell, base};
    const bool isKnown = knownBases_.Contains(key);
    if (!isKnown) {
        FoliageBaseChange change;
        change.cell = cell;
        change.base = base;
        auto read = world_->With<FoliageCellComponent>(
            cell, [&](const FoliageCellComponent& component) noexcept -> Result<void> {
                return base < component.Bases().Size()
                           ? component.Bases()[base].CopyTo(change.before)
                           : Result<void>::Failure(ErrorCode::InvalidArgument);
            });
        if (!read) {
            return read;
        }

        if (auto pushed = bases_.TryPushBack(Move(change)); !pushed) {
            return pushed;
        }

        if (auto added = knownBases_.Add(key); !added) {
            (void)bases_.TryRemoveAt(bases_.Size() - 1);
            return Result<void>::Failure(added.Error());
        }
    }

    // 실패하면 처음 줄만 적혀 있고 바뀐 것은 없다. 기록할 때 빠진다.
    return world_->With<FoliageCellComponent>(cell, [&](FoliageCellComponent& component) noexcept {
        return component.SetBase(base, value);
    });
}

Result<void> FoliageStrokeEdits::SetVolume(ObjectHandle cell, uint32 volume,
                                           const SoftEntityId& value) noexcept {
    bool isKnown = false;
    for (const FoliageVolumeChange& change : volumes_) {
        isKnown = isKnown || (change.cell == cell && change.volume == volume);
    }

    if (!isKnown) {
        FoliageVolumeChange change;
        change.cell = cell;
        change.volume = volume;
        auto read = world_->With<FoliageCellComponent>(
            cell, [&](const FoliageCellComponent& component) noexcept -> Result<void> {
                return volume < component.Volumes().Size()
                           ? CopyFoliageVolume(component.Volumes()[volume], change.before)
                           : Result<void>::Failure(ErrorCode::InvalidArgument);
            });
        if (!read) {
            return read;
        }

        if (auto pushed = volumes_.TryPushBack(Move(change)); !pushed) {
            return pushed;
        }
    }

    // 실패하면 처음 줄만 적혀 있고 바뀐 것은 없다. 기록할 때 빠진다.
    return world_->With<FoliageCellComponent>(cell, [&](FoliageCellComponent& component) noexcept {
        return component.SetVolume(volume, value);
    });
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

    if (auto reserved = out.actorsBefore.TryReserve(edit.removedActors.Count()); !reserved) {
        return reserved;
    }

    const bool hasNewActors = !(edit.actorClass == TypeId{}) || edit.hasMovedActors;
    const usize newActors = hasNewActors ? edit.added.Count() : 0;
    if (auto reserved = out.actorsAfter.TryReserve(newActors); !reserved) {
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
                    edit.added.ForEach([&](uint32 id) noexcept {
                        keep(id);
                        const Guid actor = component.FindActor(edit.block, id);
                        if (!(actor == Guid{})) {
                            (void)out.actorsAfter.TryPushBack(FoliageInstanceActor{id, actor});
                        }
                    });
                    edit.removedActors.ForEach([&](uint32 id, const Guid& actor) noexcept {
                        // 지우다 실패한 식생은 줄도 그대로다.
                        if (current.Find(id) == current.instances.Size()) {
                            (void)out.actorsBefore.TryPushBack(FoliageInstanceActor{id, actor});
                        }
                    });
                })
            .IsOk();
    if (!isAlive) {
        return Result<void>::Success();
    }

    SortFoliageById(out.before);
    SortFoliageById(out.after);
    SortFoliageById(out.actorsBefore);
    SortFoliageById(out.actorsAfter);
    DropUnchangedFoliage(out.before, out.after);
    return Result<void>::Success();
}

Result<void> FoliageStrokeEdits::BuildBaseChanges(Array<FoliageBaseChange>& out) const noexcept {
    if (auto reserved = out.TryReserve(bases_.Size()); !reserved) {
        return reserved;
    }

    for (const FoliageBaseChange& known : bases_) {
        FoliageBaseChange change;
        change.cell = known.cell;
        change.base = known.base;
        auto copied = Result<void>::Success();
        auto read = world_->With<FoliageCellComponent>(
            known.cell, [&](const FoliageCellComponent& component) noexcept {
                if (known.base < component.Bases().Size()) {
                    copied = component.Bases()[known.base].CopyTo(change.after);
                }
            });
        if (copied) {
            copied = known.before.CopyTo(change.before);
        }

        if (!copied) {
            return copied;
        }

        if (read && !change.after.IsSameBase(change.before)) {
            (void)out.TryPushBack(Move(change));
        }
    }

    return Result<void>::Success();
}

Result<void>
FoliageStrokeEdits::BuildVolumeChanges(Array<FoliageVolumeChange>& out) const noexcept {
    if (auto reserved = out.TryReserve(volumes_.Size()); !reserved) {
        return reserved;
    }

    for (const FoliageVolumeChange& known : volumes_) {
        FoliageVolumeChange change;
        change.cell = known.cell;
        change.volume = known.volume;
        auto copied = Result<void>::Success();
        auto read = world_->With<FoliageCellComponent>(
            known.cell, [&](const FoliageCellComponent& component) noexcept {
                if (known.volume < component.Volumes().Size()) {
                    copied = CopyFoliageVolume(component.Volumes()[known.volume], change.after);
                }
            });
        if (copied) {
            copied = CopyFoliageVolume(known.before, change.before);
        }

        if (!copied) {
            return copied;
        }

        if (read && !(change.after.entity == change.before.entity &&
                      change.after.subPath.View() == change.before.subPath.View())) {
            (void)out.TryPushBack(Move(change));
        }
    }

    return Result<void>::Success();
}

Result<void> FoliageStrokeEdits::AssignActors(const Edit& edit) noexcept {
    if (edit.actorClass == TypeId{} || edit.added.Count() == 0) {
        return Result<void>::Success();
    }

    Array<FoliageInstanceActor> rows(FoliageAllocator());
    if (auto reserved = rows.TryReserve(edit.added.Count()); !reserved) {
        return reserved;
    }

    auto made = Result<void>::Success();
    // 그사이 없어진 칸이면 기록할 것도 없다.
    auto set = world_->With<FoliageCellComponent>(
        edit.cell, [&](FoliageCellComponent& component) noexcept {
            edit.added.ForEach([&](uint32 id) noexcept {
                // Actor와 함께 옮겨 온 식생이다.
                if (!made || !(component.FindActor(edit.block, id) == Guid{})) {
                    return;
                }

                auto entity = TryNewGuid();
                if (!entity) {
                    made = Result<void>::Failure(entity.Error());
                    return;
                }

                (void)rows.TryPushBack(FoliageInstanceActor{id, entity.Value()});
            });
            if (made) {
                SortFoliageById(rows);
                made = component.SetActors(edit.block, rows.View());
            }
        });
    if (!set) {
        return Result<void>::Success();
    }

    return made;
}

Result<void> FoliageStrokeEdits::BuildCommit(FoliageCommit& out) noexcept {
    actors_.Restore();
    for (const UniquePtr<Edit>& edit : edits_) {
        if (auto assigned = AssignActors(*edit); !assigned) {
            return assigned;
        }

        FoliageBlockChange change;
        if (auto built = BuildChange(*edit, change); !built) {
            return built;
        }

        if (change.before.IsEmpty() && change.after.IsEmpty()) {
            continue;
        }

        if (auto placed = AddFoliageActors(*world_, change, edit->actorClass, out); !placed) {
            return placed;
        }

        if (auto pushed = out.changes.TryPushBack(Move(change)); !pushed) {
            return pushed;
        }
    }

    auto built = BuildBaseChanges(out.rows.bases);
    return built ? BuildVolumeChanges(out.rows.volumes) : Move(built);
}

Result<bool> FoliageStrokeEdits::Commit(FoliageChangeSink& sink) noexcept {
    using Out = Result<bool>;
    FoliageCommit commit;
    if (auto built = BuildCommit(commit); !built) {
        return Out::Failure(built.Error());
    }

    if (commit.changes.IsEmpty() && commit.rows.IsEmpty()) {
        return Out::Success(false);
    }

    auto committed = CommitFoliage(*world_, sink, Move(commit));
    return committed ? Out::Success(true) : Out::Failure(committed.Error());
}

void FoliageStrokeEdits::Revert() noexcept {
    actors_.Restore();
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

    // 식생을 되돌린 뒤라 바닥의 줄도 처음 값이 맞다.
    for (const FoliageBaseChange& change : bases_) {
        if (auto reverted = ApplyFoliageBaseChange(*world_, change, true); !reverted) {
            Log::Error(LogFoliageStroke,
                       "Could not put back a foliage base changed by a cancelled edit: {Error}",
                       reverted.Error());
        }
    }

    for (const FoliageVolumeChange& change : volumes_) {
        if (auto reverted = ApplyFoliageVolumeChange(*world_, change, true); !reverted) {
            Log::Error(LogFoliageStroke,
                       "Could not put back a foliage volume changed by a cancelled edit: {Error}",
                       reverted.Error());
        }
    }

    known_.Clear();
    edits_.Clear();
    knownBases_.Clear();
    bases_.Clear();
    volumes_.Clear();
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
