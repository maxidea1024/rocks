// 액터 식생과 그 Actor를 맞추는 명령들(Docs/Design/Foliage 9.9절).
#include <FoliageTools/Actors/FoliageActorEdits.h>

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Cells/FoliageCellAccess.h"
#include "../Cells/FoliageCellTable.h"
#include "../Stroke/FoliageCommit.h"
#include "../Surface/FoliageBaseNumber.h"
#include "../Surface/FoliageGroundSegment.h"
#include "FoliageActorPlace.h"

#include <Core/Algorithms.h>
#include <Core/Containers/HashSet.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Guid.h>
#include <Core/Move.h>
#include <Foliage/Cells/FoliageCellActor.generated.h>
#include <Foliage/Cells/FoliageCellComponent.generated.h>
#include <Foliage/Cells/FoliageCellComponent.h>
#include <Foliage/Cells/FoliageCellGrid.h>
#include <Foliage/FoliageTypeActor.h>
#include <FoliageTools/Cells/FoliageCellLookup.h>
#include <FoliageTools/Stroke/FoliageChangeSink.h>
#include <FoliageTools/Surface/FoliageSurfaceQuery.h>
#include <FoliageTools/Surface/FoliageSurfaceTracer.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeRegistry.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>

namespace rocks {

namespace {

constexpr LogCategory LogFoliageActorEdits{"FoliageActorEdits"};

Result<FoliageBlockChange> CopyFoliageChange(const FoliageBlockChange& change) noexcept {
    using Out = Result<FoliageBlockChange>;
    FoliageBlockChange copy;
    copy.cell = change.cell;
    copy.block = change.block;
    auto copied = copy.before.TryAppend(change.before.View());
    if (copied) {
        copied = copy.after.TryAppend(change.after.View());
    }

    if (copied) {
        copied = copy.actorsBefore.TryAppend(change.actorsBefore.View());
    }

    if (copied) {
        copied = copy.actorsAfter.TryAppend(change.actorsAfter.View());
    }

    return copied ? Out::Success(Move(copy)) : Out::Failure(copied.Error());
}

// 명령 하나가 칸을 고치는 동안 되돌릴 값을 쥔다. 끝내지 않고 사라지면 모두 되돌린다.
class FoliageActorEdit {
public:
    FoliageActorEdit(World& world, FoliageChangeSink& sink) noexcept
        : world_(world), sink_(sink), table_(world) {
    }

    FoliageActorEdit(const FoliageActorEdit&) = delete;
    FoliageActorEdit& operator=(const FoliageActorEdit&) = delete;

    ~FoliageActorEdit() noexcept {
        for (usize index = undo_.Size(); index > 0; --index) {
            if (auto undone = ApplyFoliageChange(world_, undo_[index - 1], true); !undone) {
                Log::Error(LogFoliageActorEdits,
                           "Could not put back the foliage changed by a failed command: {Error}",
                           undone.Error());
            }
        }

        if (!cells_.IsEmpty()) {
            sink_.Discard(world_, cells_.View());
        }
    }

    // change대로 칸을 고치고 기록할 것에 더한다. actorClass가 0이 아니면 표에서 바뀐 Actor를
    // 만들고 지운다.
    Result<void> Apply(FoliageBlockChange&& change, TypeId actorClass) noexcept {
        auto kept = CopyFoliageChange(change);
        if (!kept) {
            return Result<void>::Failure(kept.Error());
        }

        if (auto reserved = commit_.changes.TryReserve(commit_.changes.Size() + 1); !reserved) {
            return reserved;
        }

        // 도중에 실패해도 되돌릴 수 있게 먼저 쥔다.
        if (auto pushed = undo_.TryPushBack(Move(kept.Value())); !pushed) {
            return pushed;
        }

        if (auto applied = ApplyFoliageChange(world_, change, false); !applied) {
            return applied;
        }

        if (!(actorClass == TypeId{})) {
            if (auto added = AddFoliageActors(world_, change, actorClass, commit_); !added) {
                return added;
            }
        }

        return commit_.changes.TryPushBack(Move(change));
    }

    // 칸을 찾고, 없으면 만든다. FoliageCellComponent를 준다.
    Result<ObjectHandle> CellFor(const FoliageCellKey& key) noexcept {
        if (auto reserved = cells_.TryReserve(cells_.Size() + 1); !reserved) {
            return Result<ObjectHandle>::Failure(reserved.Error());
        }

        auto actor = table_.Find(key);
        if (actor && actor.Value().IsNull()) {
            actor = sink_.SpawnCell(world_, key);
            if (actor) {
                (void)cells_.TryPushBack(actor.Value());
                if (auto added = table_.Add(key, actor.Value()); !added) {
                    return Result<ObjectHandle>::Failure(added.Error());
                }
            }
        }

        if (!actor) {
            return actor;
        }

        return world_.With<FoliageCellActor>(
            actor.Value(),
            [](const FoliageCellActor& cell) noexcept { return cell.FoliageHandle(); });
    }

    // 바뀐 것이 있으면 한 번에 기록한다.
    Result<void> Finish() noexcept {
        if (!commit_.changes.IsEmpty()) {
            if (auto committed = CommitFoliage(world_, sink_, Move(commit_)); !committed) {
                return committed;
            }
        }

        undo_.Clear();
        cells_.Clear();
        return Result<void>::Success();
    }

private:
    World& world_;
    FoliageChangeSink& sink_;
    FoliageCommit commit_;
    FoliageCellTable table_;
    Array<FoliageBlockChange> undo_{FoliageAllocator()};
    // sink가 새로 만든 칸 Actor다.
    Array<ObjectHandle> cells_{FoliageAllocator()};
};

bool IsFoliageActorOfClass(World& world, ObjectHandle actor, TypeId actorClass) noexcept {
    auto type = world.Objects().AcquireType(world.Access(), actor);
    return type && type.Value().Id() == actorClass;
}

// 칸의 표가 entity로 적은 Actor를 source에 맞춰 다시 만들거나 지워야 하는지다. entity가 0이면
// Actor가 없는 식생이다.
bool NeedsNewFoliageActor(World& world, ObjectHandle cell, const Guid& entity,
                          const FoliageTypeActor& source) noexcept {
    if (!source.PlacesActors()) {
        return !(entity == Guid{});
    }

    const ObjectHandle actor = ResolveFoliageActor(world, cell, entity);
    return actor.IsNull() || !IsFoliageActorOfClass(world, actor, source.actorClass.Id());
}

// type의 묶음을 에셋의 값에 맞추는 변화를 만든다. 묶음이 없으면 빈 변화다.
Result<FoliageBlockChange> PlanFoliageRespawn(World& world, ObjectHandle cell,
                                              const SoftObjectRef<FoliageType>& type,
                                              const FoliageTypeActor& source) noexcept {
    using Out = Result<FoliageBlockChange>;
    FoliageBlockChange change;
    change.cell = cell;
    Array<FoliageInstanceActor> rows(FoliageAllocator());
    auto read = world.With<FoliageCellComponent>(
        cell, [&](const FoliageCellComponent& component) noexcept -> Result<void> {
            usize block = 0;
            while (block < component.Types().Size() && component.Types()[block] != type) {
                ++block;
            }

            if (block >= component.Blocks().Size()) {
                return Result<void>::Success();
            }

            change.block = static_cast<uint32>(block);
            for (const FoliageInstance& instance : component.Blocks()[block].instances) {
                const Guid actor = component.FindActor(change.block, instance.id);
                if (auto pushed = rows.TryPushBack(FoliageInstanceActor{instance.id, actor});
                    !pushed) {
                    return pushed;
                }

                if (source.attachToBase || instance.base == FoliageInstance::NoBase) {
                    continue;
                }

                FoliageInstance freed = instance;
                freed.base = FoliageInstance::NoBase;
                auto pushed = change.before.TryPushBack(instance);
                if (pushed) {
                    pushed = change.after.TryPushBack(freed);
                }

                if (!pushed) {
                    return pushed;
                }
            }

            return Result<void>::Success();
        });
    if (!read) {
        return Out::Failure(read.Error());
    }

    for (const FoliageInstanceActor& row : rows) {
        if (!NeedsNewFoliageActor(world, cell, row.actor, source)) {
            continue;
        }

        if (!(row.actor == Guid{})) {
            if (auto pushed = change.actorsBefore.TryPushBack(row); !pushed) {
                return Out::Failure(pushed.Error());
            }
        }

        if (!source.PlacesActors()) {
            continue;
        }

        auto entity = TryNewGuid();
        if (!entity) {
            return Out::Failure(entity.Error());
        }

        if (auto pushed =
                change.actorsAfter.TryPushBack(FoliageInstanceActor{row.id, entity.Value()});
            !pushed) {
            return Out::Failure(pushed.Error());
        }
    }

    return Out::Success(Move(change));
}

// 변화가 건드리는 식생의 수다. 줄은 모두 식생 번호 순이다. Actor를 놓지 않게 된 종류면 줄이
// actorsBefore에만 있다.
usize CountRenewedFoliage(const FoliageBlockChange& change) noexcept {
    const Array<FoliageInstanceActor>& rows =
        change.actorsAfter.IsEmpty() ? change.actorsBefore : change.actorsAfter;
    usize count = change.before.Size() + rows.Size();
    usize next = 0;
    for (const FoliageInstance& instance : change.before) {
        while (next < rows.Size() && rows[next].id < instance.id) {
            ++next;
        }

        if (next < rows.Size() && rows[next].id == instance.id) {
            --count;
        }
    }

    return count;
}

// PlanFoliageRespawn이 건드릴 식생의 수다. 변화는 만들지 않는다. 편집할 때마다 부르므로 actors를
// 되풀이해 쓴다. 오류: 할당 실패.
Result<usize> CountStaleInCell(World& world, ObjectHandle cell,
                               const SoftObjectRef<FoliageType>& type,
                               const FoliageTypeActor& source, Array<Guid>& actors) noexcept {
    using Out = Result<usize>;
    actors.Clear();
    usize stale = 0;
    // 바탕을 놓아야 하는 식생은 여기서 세고, Actor를 보아야 하는 것만 모은다.
    auto read = world.With<FoliageCellComponent>(
        cell, [&](const FoliageCellComponent& component) noexcept -> Result<void> {
            usize block = 0;
            while (block < component.Types().Size() && component.Types()[block] != type) {
                ++block;
            }

            if (block >= component.Blocks().Size()) {
                return Result<void>::Success();
            }

            for (const FoliageInstance& instance : component.Blocks()[block].instances) {
                if (!source.attachToBase && instance.base != FoliageInstance::NoBase) {
                    ++stale;
                    continue;
                }

                if (auto pushed = actors.TryPushBack(
                        component.FindActor(static_cast<uint32>(block), instance.id));
                    !pushed) {
                    return pushed;
                }
            }

            return Result<void>::Success();
        });
    if (!read) {
        return Out::Failure(read.Error());
    }

    for (const Guid& actor : actors) {
        stale += NeedsNewFoliageActor(world, cell, actor, source) ? 1 : 0;
    }

    return Out::Success(stale);
}

// 식생으로 넣을 Actor 하나다.
struct IncludedFoliageActor {
    ObjectHandle actor;
    ObjectHandle level;
    Guid entity{};
    Transform place;
    Name runtimeGrid;
    Array<SoftObjectRef<Object>> worldLayers{FoliageAllocator()};
};

// 이미 식생인 Actor를 모은다. 편집한 뒤 아직 Tick이 돌지 않았을 수 있으므로 칸의 표를 본다.
Result<void> CollectFoliageActors(World& world, HashSet<ObjectHandle>& out) noexcept {
    Array<ObjectHandle> cells(FoliageAllocator());
    if (auto collected = CollectFoliageCells(world, cells); !collected) {
        return collected;
    }

    Array<Guid> entities(FoliageAllocator());
    for (const ObjectHandle cell : cells) {
        entities.Clear();
        auto read = world.With<FoliageCellComponent>(
            cell, [&entities](const FoliageCellComponent& component) noexcept -> Result<void> {
                for (const FoliageActorRef& row : component.Actors()) {
                    if (auto pushed = entities.TryPushBack(row.actor.entity); !pushed) {
                        return pushed;
                    }
                }

                return Result<void>::Success();
            });
        if (!read) {
            return read;
        }

        for (const Guid& entity : entities) {
            const ObjectHandle actor = ResolveFoliageActor(world, cell, entity);
            if (actor.IsNull()) {
                continue;
            }

            if (auto added = out.Add(actor); !added) {
                return Result<void>::Failure(added.Error());
            }
        }
    }

    return Result<void>::Success();
}

// actor를 식생으로 넣을 값을 읽는다. 자리가 없는(뿌리가 없는) Actor면 거짓이다.
Result<bool> ReadIncludedFoliageActor(World& world, IncludedFoliageActor& included) noexcept {
    using Out = Result<bool>;
    ObjectHandle root;
    auto read = world.With<Actor>(included.actor, [&](const Actor& actor) noexcept {
        root = actor.RootComponent();
        included.runtimeGrid = actor.RuntimeGrid();
        return CopyFoliageLayers(actor.WorldLayers(), included.worldLayers);
    });
    if (!read) {
        return Out::Failure(read.Error());
    }

    if (root.IsNull()) {
        return Out::Success(false);
    }

    auto placed = world.With<SceneComponent>(root, [&](const SceneComponent& component) noexcept {
        included.place = component.WorldTransformOrComponents();
    });
    if (!placed) {
        return Out::Failure(placed.Error());
    }

    auto ref = world.MakeEntityRef(FoliageAllocator(), included.actor, included.level);
    if (!ref) {
        return Out::Failure(ref.Error());
    }

    included.entity = ref.Value().entity;
    return Out::Success(true);
}

// 한 칸에 넣을 식생이다. 둘의 차례가 같다.
struct IncludedFoliageGroup {
    // FoliageCellComponent다.
    ObjectHandle cell;
    Array<FoliageInstance> instances{FoliageAllocator()};
    Array<Guid> entities{FoliageAllocator()};
};

// included를 받을 칸을 찾아 그 묶음에 더한다. 칸의 식생은 아직 고치지 않는다.
Result<void> GroupIncludedFoliageActor(World& world, const IncludedFoliageActor& included,
                                       bool attachToBase, int32 gridSize,
                                       FoliageSurfaceTracer& tracer, FoliageActorEdit& edit,
                                       Array<IncludedFoliageGroup>& groups) noexcept {
    using Out = Result<void>;
    const Vec3d& position = included.place.translation;
    auto number = FoliageCellGrid::CellAt(position, gridSize);
    if (!number) {
        return Out::Failure(number.Error());
    }

    auto rotation = included.place.rotation.TryNormalize();
    if (!rotation) {
        return Out::Failure(rotation.Error());
    }

    FoliageCellKey key;
    key.level = included.level;
    key.cell = number.Value();
    key.gridSize = gridSize;
    key.runtimeGrid = included.runtimeGrid;
    key.worldLayers = included.worldLayers.View();
    auto cell = edit.CellFor(key);
    if (!cell) {
        return Out::Failure(cell.Error());
    }

    FoliageSurfaceBase ground;
    if (attachToBase) {
        FoliageSurfaceQuery query;
        query.segment = FoliageGroundSegment(position, Vec3d(0.0, 0.0, 1.0));
        query.ignoredActors = Span<const ObjectHandle>(&included.actor, 1);
        auto hit = tracer.Trace(query);
        if (!hit) {
            return Out::Failure(hit.Error());
        }

        if (hit.Value()) {
            ground = hit.Value()->base;
        }
    }

    auto base = FindOrAddFoliageBase(world, cell.Value(), included.level, ground);
    if (!base) {
        return Out::Failure(base.Error());
    }

    // 새 식생을 받는 칸은 회전과 크기 없이 제자리에 있다(FoliageCellActor::IsInPlace).
    auto origin = world.With<FoliageCellComponent>(
        cell.Value(), [](const FoliageCellComponent& component) noexcept {
            return component.WorldTransformOrComponents().translation;
        });
    if (!origin) {
        return Out::Failure(origin.Error());
    }

    FoliageInstance instance;
    instance.position = Vector3<float>(position - origin.Value());
    instance.rotation = Quaternion<float>(rotation.Value());
    instance.preAlignRotation = instance.rotation;
    instance.scale = Vector3<float>(included.place.scale);
    instance.base = base.Value();
    usize at = 0;
    while (at < groups.Size() && groups[at].cell != cell.Value()) {
        ++at;
    }

    if (at == groups.Size()) {
        IncludedFoliageGroup made;
        made.cell = cell.Value();
        if (auto pushed = groups.TryPushBack(Move(made)); !pushed) {
            return pushed;
        }
    }

    if (auto pushed = groups[at].instances.TryPushBack(instance); !pushed) {
        return pushed;
    }

    return groups[at].entities.TryPushBack(included.entity);
}

// group을 칸에 넣는 변화를 만들어 edit에 더한다.
Result<void> IncludeFoliageGroup(World& world, const SoftObjectRef<FoliageType>& type,
                                 IncludedFoliageGroup&& group, FoliageActorEdit& edit) noexcept {
    using Out = Result<void>;
    FoliageBlockChange change;
    change.cell = group.cell;
    Array<uint32> ids(FoliageAllocator());
    // 번호는 더해야 받는다. 곧바로 빼고 변화로 다시 넣어, 되돌리는 길을 하나로 한다.
    auto numbered = world.With<FoliageCellComponent>(
        group.cell, [&](FoliageCellComponent& component) noexcept -> Result<void> {
            auto block = component.FindOrAddType(type);
            if (!block) {
                return Out::Failure(block.Error());
            }

            change.block = block.Value();
            if (auto added = component.AddInstances(change.block, group.instances.View(), ids);
                !added) {
                return added;
            }

            return component.RemoveInstances(change.block, ids.View());
        });
    if (!numbered) {
        return numbered;
    }

    for (usize index = 0; index < ids.Size(); ++index) {
        group.instances[index].id = ids[index];
        if (auto pushed = change.actorsAfter.TryPushBack(
                FoliageInstanceActor{ids[index], group.entities[index]});
            !pushed) {
            return pushed;
        }
    }

    change.after = Move(group.instances);
    return edit.Apply(Move(change), TypeId{});
}

} // namespace

Result<usize> RespawnFoliageActors(World& world, const SoftObjectRef<FoliageType>& type,
                                   const FoliageTypeActor& source,
                                   FoliageChangeSink& sink) noexcept {
    using Out = Result<usize>;
    if (source.actorClass.IsNull()) {
        return Out::Failure(ErrorCode::InvalidArgument);
    }

    if (auto recording = sink.CheckRecording(); !recording) {
        return Out::Failure(recording.Error());
    }

    Array<ObjectHandle> cells(FoliageAllocator());
    if (auto collected = CollectFoliageCells(world, cells); !collected) {
        return Out::Failure(collected.Error());
    }

    FoliageActorEdit edit(world, sink);
    usize renewed = 0;
    for (const ObjectHandle cell : cells) {
        if (EditableFoliageLevel(world, sink, cell).IsNull()) {
            continue;
        }

        auto change = PlanFoliageRespawn(world, cell, type, source);
        if (!change) {
            return Out::Failure(change.Error());
        }

        const usize count = CountRenewedFoliage(change.Value());
        if (count == 0) {
            continue;
        }

        if (auto applied = edit.Apply(Move(change.Value()), source.actorClass.Id()); !applied) {
            return Out::Failure(applied.Error());
        }

        renewed += count;
    }

    auto finished = edit.Finish();
    return finished ? Out::Success(renewed) : Out::Failure(finished.Error());
}

Result<usize> CountStaleFoliageActors(World& world, const SoftObjectRef<FoliageType>& type,
                                      const FoliageTypeActor& source) noexcept {
    using Out = Result<usize>;
    if (source.actorClass.IsNull()) {
        return Out::Failure(ErrorCode::InvalidArgument);
    }

    Array<ObjectHandle> cells(FoliageAllocator());
    if (auto collected = CollectFoliageCells(world, cells); !collected) {
        return Out::Failure(collected.Error());
    }

    Array<Guid> actors(FoliageAllocator());
    usize count = 0;
    for (const ObjectHandle cell : cells) {
        auto stale = CountStaleInCell(world, cell, type, source, actors);
        if (!stale) {
            return stale;
        }

        count += stale.Value();
    }

    return Out::Success(count);
}

Result<usize> ExcludeFoliageActors(World& world, Span<const FoliageInstanceKey> keys,
                                   FoliageChangeSink& sink) noexcept {
    using Out = Result<usize>;
    if (auto recording = sink.CheckRecording(); !recording) {
        return Out::Failure(recording.Error());
    }

    Array<FoliageBlockChange> changes(FoliageAllocator());
    HashSet<FoliageInstanceKey> seen(FoliageAllocator());
    for (const FoliageInstanceKey& key : keys) {
        if (seen.Contains(key)) {
            continue;
        }

        if (auto added = seen.Add(key); !added) {
            return Out::Failure(added.Error());
        }

        FoliageInstance instance;
        Guid entity{};
        (void)world.With<FoliageCellComponent>(
            key.cell, [&](const FoliageCellComponent& component) noexcept {
                entity = component.FindActor(key.block, key.id);
                if (!(entity == Guid{})) {
                    const FoliageEditBlock& block = component.Blocks()[key.block];
                    instance = block.instances[block.Find(key.id)];
                }
            });
        if (ResolveFoliageActor(world, key.cell, entity).IsNull() ||
            EditableFoliageLevel(world, sink, key.cell).IsNull()) {
            continue;
        }

        usize at = 0;
        while (at < changes.Size() &&
               (changes[at].cell != key.cell || changes[at].block != key.block)) {
            ++at;
        }

        if (at == changes.Size()) {
            FoliageBlockChange made;
            made.cell = key.cell;
            made.block = key.block;
            if (auto pushed = changes.TryPushBack(Move(made)); !pushed) {
                return Out::Failure(pushed.Error());
            }
        }

        auto noted = changes[at].before.TryPushBack(instance);
        if (noted) {
            noted = changes[at].actorsBefore.TryPushBack(FoliageInstanceActor{key.id, entity});
        }

        if (!noted) {
            return Out::Failure(noted.Error());
        }
    }

    FoliageActorEdit edit(world, sink);
    usize excluded = 0;
    for (FoliageBlockChange& change : changes) {
        const auto byId = [](const auto& left, const auto& right) noexcept {
            return left.id < right.id;
        };
        algo::Sort(change.before.View(), byId);
        algo::Sort(change.actorsBefore.View(), byId);
        excluded += change.before.Size();
        // Actor는 남긴다.
        if (auto applied = edit.Apply(Move(change), TypeId{}); !applied) {
            return Out::Failure(applied.Error());
        }
    }

    auto finished = edit.Finish();
    return finished ? Out::Success(excluded) : Out::Failure(finished.Error());
}

Result<usize> IncludeFoliageActors(World& world, Span<const ObjectHandle> actors,
                                   const SoftObjectRef<FoliageType>& type,
                                   const FoliageTypeActor& source, FoliageChangeSink& sink,
                                   int32 gridSize) noexcept {
    using Out = Result<usize>;
    if (type.IsNull() || source.actorClass.IsNull() || !source.PlacesActors() ||
        gridSize < FoliageSettings::MinGridSize || gridSize > FoliageSettings::MaxGridSize) {
        return Out::Failure(ErrorCode::InvalidArgument);
    }

    if (auto recording = sink.CheckRecording(); !recording) {
        return Out::Failure(recording.Error());
    }

    HashSet<ObjectHandle> known(FoliageAllocator());
    if (auto collected = CollectFoliageActors(world, known); !collected) {
        return Out::Failure(collected.Error());
    }

    FoliageActorEdit edit(world, sink);
    FoliageSurfaceTracer tracer(world);
    Array<IncludedFoliageGroup> groups(FoliageAllocator());
    usize count = 0;
    for (const ObjectHandle actor : actors) {
        if (known.Contains(actor) || !IsSavedFoliageActor(world, actor) ||
            !IsFoliageActorOfClass(world, actor, source.actorClass.Id())) {
            continue;
        }

        auto level = world.GetActorLevel(actor);
        if (!level || !sink.CanEdit(world, level.Value())) {
            continue;
        }

        IncludedFoliageActor included;
        included.actor = actor;
        included.level = level.Value();
        auto isPlaced = ReadIncludedFoliageActor(world, included);
        if (!isPlaced) {
            return Out::Failure(isPlaced.Error());
        }

        if (!isPlaced.Value()) {
            continue;
        }

        // 목록에 두 번 든 것도 한 번만 넣는다.
        if (auto added = known.Add(actor); !added) {
            return Out::Failure(added.Error());
        }

        if (auto grouped = GroupIncludedFoliageActor(world, included, source.attachToBase, gridSize,
                                                     tracer, edit, groups);
            !grouped) {
            return Out::Failure(grouped.Error());
        }

        ++count;
    }

    for (IncludedFoliageGroup& group : groups) {
        if (auto done = IncludeFoliageGroup(world, type, Move(group), edit); !done) {
            return Out::Failure(done.Error());
        }
    }

    auto finished = edit.Finish();
    return finished ? Out::Success(count) : Out::Failure(finished.Error());
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
