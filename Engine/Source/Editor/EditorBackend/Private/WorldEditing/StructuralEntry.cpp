#include "StructuralEntry.h"

#include "AttachRecord.h"
#include "SubtreeRecord.h"

#include <EditorBackend/EditorBackendLog.h>

#include <Core/Algorithms.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Memory/UniquePtr.h>
#include <EditorBackend/WorldEditing/PlacedPrefab.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>
#include <World/World.h>

namespace rocks::editor::detail {

Result<bool> EnterStructural(TransactionHistory& history, World& world) noexcept {
    if (&history.Registry() != &world.Objects()) {
        return Result<bool>::Failure(ErrorCode::InvalidArgument);
    }

    if (world.Kind() != WorldKind::Editor) {
        return Result<bool>::Failure(ErrorCode::Unsupported);
    }

    // Tick·hook 안이면 정리(Settle)를 할 수 없다 — 쓰기 전에 거부한다(17.11절 c2 리뷰).
    if (auto settled = world.CheckSettle(); !settled) {
        return Result<bool>::Failure(settled.Error());
    }

    auto entered = history.CheckStructuralEntry();
    if (entered) {
        return Result<bool>::Success(true);
    }

    if (entered.Error() == ErrorCode::NotFound) {
        return Result<bool>::Success(false);
    }

    return Result<bool>::Failure(entered.Error());
}

Result<void> RefusePlacedPrefab(World& world, Span<const ObjectHandle> objects,
                                StringView action) noexcept {
    for (const ObjectHandle object : objects) {
        if (IsPlacedPrefabObject(world, object)) {
            Log::Warning(LogEditorBackend,
                         "Object #{Slot} belongs to a prefab instance in the level; it cannot be "
                         "{Action} there",
                         object.slot, action);
            return Result<void>::Failure(ErrorCode::Unsupported);
        }
    }

    return Result<void>::Success();
}

void DeleteUnrecordedActor(TransactionHistory& history, World& world, ObjectHandle actor) noexcept {
    const ObjectHandle spawnedActor[] = {actor};
    history.MarkPackages(spawnedActor);
    Result<void> destroyed = Result<void>::Success();
    const auto level = world.GetActorLevel(actor);
    if (level && world.GetLevelScript(level.Value()) == actor) {
        auto cleared = world.SetLevelScript(level.Value(), {});
        destroyed = cleared ? Move(destroyed) : Result<void>::Failure(cleared.Error());
    } else {
        destroyed = world.DestroyActor(actor);
    }

    if (!destroyed) {
        Log::Error(LogEditorBackend,
                   "Unrecorded actor #{Slot} could not be deleted ({Error}); it stays in the "
                   "world and cannot be undone",
                   actor.slot, ErrorCodeName(destroyed.Error()));
    }

    history.NoteUnrecorded();
}

Result<UniquePtr<SubtreeRecord>> MakeSpawnRecord(TransactionHistory& history, World& world,
                                                 Span<const ObjectHandle> actors,
                                                 SubtreeRecord::Roots roots,
                                                 Span<const ObjectHandle> attached) noexcept {
    using Out = Result<UniquePtr<SubtreeRecord>>;
    Allocator& allocator = history.GetAllocator();
    auto made = UniquePtr<SubtreeRecord>::TryMake(allocator, allocator, world,
                                                  SubtreeRecord::Kind::Spawn, roots);
    Result<void> ready = made ? Result<void>::Success() : Result<void>::Failure(made.Error());
    for (usize index = 0; index < actors.Size() && ready; ++index) {
        ready = made.Value()->AddRoot(actors[index]);
    }

    for (usize index = 0; index < attached.Size() && ready; ++index) {
        ready = made.Value()->Attachments().AddCurrent(attached[index]);
    }

    if (ready) {
        ready = made.Value()->DescribePresent();
    }

    // undo가 끊지 못할 참조가 있으면 되살릴 수 없는 기록이 된다(STD429).
    if (ready) {
        ready = made.Value()->CheckRootLinks();
    }

    return ready ? Move(made) : Out::Failure(ready.Error());
}

Result<void> RecordSpawnedActors(TransactionHistory& history, World& world,
                                 ReservedRecord& reservation, bool record,
                                 Span<const ObjectHandle> actors, SubtreeRecord::Roots roots,
                                 Span<const ObjectHandle> attached) noexcept {
    if (!record) {
        // 기록 없는 편집 구간 안이면 알리지 않는다(40장 40.17절 2).
        if (!history.IsUnrecordedOpen()) {
            Log::Warning(LogEditorBackend,
                         "{Count} actor(s) starting at #{Slot} were spawned outside a transaction; "
                         "they cannot be undone",
                         actors.Size(), actors[0].slot);
        }

        history.MarkPackages(actors);
        history.NoteUnrecorded();
        return Result<void>::Success();
    }

    auto made = MakeSpawnRecord(history, world, actors, roots, attached);
    Result<void> recorded = made ? Result<void>::Success() : Result<void>::Failure(made.Error());
    // 확보한 기록도 그 사이 hook이 Transaction을 닫았으면 실패한다(17.11절 c2 재검토) — 만든
    // Actor를 지운다.
    if (recorded) {
        UniquePtr<StructuralStep> step = Move(made.Value());
        recorded = reservation.Record(step);
    }

    if (!recorded) {
        Log::Warning(LogEditorBackend,
                     "Spawning {Count} actor(s) starting at #{Slot} could not be recorded "
                     "({Error}); they are deleted",
                     actors.Size(), actors[0].slot, ErrorCodeName(recorded.Error()));
        for (const ObjectHandle actor : actors) {
            DeleteUnrecordedActor(history, world, actor);
        }
    }

    return recorded;
}

Result<void> AppendAttached(World& world, Span<const ObjectHandle> children,
                            Array<ObjectHandle>& out) noexcept {
    struct Link {
        ObjectHandle child{};
        ObjectHandle parent{};
        usize index = 0;
    };

    Array<Link> links(out.GetAllocator());
    for (const ObjectHandle child : children) {
        // 등록 hook이 다시 붙였을 수 있으므로 지금 부모를 읽는다.
        Link link;
        link.child = child;
        auto parent = world.With<SceneComponent>(
            child, [](SceneComponent& value) noexcept { return value.Parent(); });
        if (!parent) {
            // hook이 없앤 component는 기록할 부착이 없다.
            continue;
        }

        link.parent = parent.Value();
        if (link.parent.IsNull()) {
            continue;
        }

        auto indexed = world.With<SceneComponent>(link.parent, [&](SceneComponent& value) noexcept {
            const Span<const ObjectHandle> siblings = value.Children();
            while (link.index < siblings.Size() && !(siblings[link.index] == child)) {
                ++link.index;
            }
        });
        if (!indexed) {
            return indexed;
        }

        if (auto pushed = links.TryPushBack(link); !pushed) {
            return pushed;
        }
    }

    algo::Sort(links.View(), [](const Link& left, const Link& right) noexcept {
        return left.parent == right.parent ? left.index > right.index
                                           : ObjectHandleLess(left.parent, right.parent);
    });
    if (auto reserved = out.TryReserve(out.Size() + links.Size()); !reserved) {
        return reserved;
    }

    for (const Link& link : links) {
        (void)out.TryPushBack(link.child); // 예약했다
    }

    return Result<void>::Success();
}

void DeleteUnrecordedComponent(TransactionHistory& history, World& world,
                               ObjectHandle component) noexcept {
    const ObjectHandle addedComponent[] = {component};
    history.MarkPackages(addedComponent);
    if (auto destroyed = world.DestroyComponent(component); !destroyed) {
        Log::Error(LogEditorBackend,
                   "Unrecorded component #{Slot} could not be deleted ({Error}); it stays on its "
                   "actor and cannot be undone",
                   component.slot, ErrorCodeName(destroyed.Error()));
    }

    history.NoteUnrecorded();
}

Result<void> RecordAddedComponents(TransactionHistory& history, World& world,
                                   ReservedRecord& reservation, bool record,
                                   Span<const ObjectHandle> components,
                                   Span<const ObjectHandle> attached) noexcept {
    if (!record) {
        // 기록 없는 편집 구간 안이면 알리지 않는다(40장 40.17절 2).
        if (!history.IsUnrecordedOpen()) {
            Log::Warning(LogEditorBackend,
                         "{Count} component(s) starting at #{Slot} were added outside a "
                         "transaction; they cannot be undone",
                         components.Size(), components[0].slot);
        }

        history.MarkPackages(components);
        history.NoteUnrecorded();
        return Result<void>::Success();
    }

    Allocator& allocator = history.GetAllocator();
    auto made = UniquePtr<SubtreeRecord>::TryMake(
        allocator, allocator, world, SubtreeRecord::Kind::Spawn, SubtreeRecord::Roots::Component);
    Result<void> recorded = made ? Result<void>::Success() : Result<void>::Failure(made.Error());
    for (usize index = 0; index < components.Size() && recorded; ++index) {
        recorded = made.Value()->AddRoot(components[index]);
    }

    for (usize index = 0; index < attached.Size() && recorded; ++index) {
        recorded = made.Value()->Attachments().AddCurrent(attached[index]);
    }

    if (recorded) {
        recorded = made.Value()->DescribePresent();
    }

    // undo가 끊지 못할 참조가 있으면 되살릴 수 없는 기록이 된다(STD429).
    if (recorded) {
        recorded = made.Value()->CheckRootLinks();
    }

    if (recorded) {
        UniquePtr<StructuralStep> step = Move(made.Value());
        recorded = reservation.Record(step);
    }

    if (!recorded) {
        Log::Warning(LogEditorBackend,
                     "Adding {Count} component(s) starting at #{Slot} could not be recorded "
                     "({Error}); they are deleted",
                     components.Size(), components[0].slot, ErrorCodeName(recorded.Error()));
        for (const ObjectHandle component : components) {
            DeleteUnrecordedComponent(history, world, component);
        }
    }

    return recorded;
}

} // namespace rocks::editor::detail
