#include <Base/Compiler.h>
#include <Core/Containers/Array.h>
#include <Core/Diagnostics/Log.h>
#include <World/Component.generated.h>
#include <World/Component.h>
#include <World/Level.generated.h>
#include <World/Level.h>
#include <World/World.h>
#include <World/WorldLog.h>

#if ROCKS_WITH_EDITOR_DATA

// 레벨 저장 앞의 컴포넌트 알림이다(Docs/Design/LevelPackage 6.3절).
namespace rocks {

Result<void> World::NotifyLevelSaving(ObjectHandle level) noexcept {
    if (!IsSettled()) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    Array<ObjectHandle> actors(allocator_);
    auto listed = With<Level>(level, [&](Level& owner) noexcept -> Result<void> {
        if (auto copied = actors.TryAppend(owner.Actors()); !copied) {
            return copied;
        }

        return actors.TryAppend(owner.SpawnedActors());
    });
    if (!listed) {
        return listed;
    }

    // 파괴는 IsSettled가 알고, 만든 것은 이 둘이 는다.
    const uint64 spawned = spawnedTotal_;
    const usize componentCount = componentRecords_.Count();
    Array<ObjectHandle> components(allocator_);
    for (const ObjectHandle actor : actors) {
        if (actor.IsNull()) {
            continue;
        }

        const auto count = GetComponents(actor, {});
        if (!count) {
            return Result<void>::Failure(count.Error());
        }

        if (auto sized = components.TryResize(count.Value()); !sized) {
            return sized;
        }

        (void)GetComponents(actor, components.View());
        for (const ObjectHandle component : components) {
            auto notified = With<Component>(
                component, [](Component& target) noexcept { return target.OnLevelSaving(); });
            if (!notified) {
                Log::Error(LogWorld,
                           "Component {Component} of actor {Actor} can't be saved: {Error}",
                           component.slot, GetEntityId(actor), ErrorCodeName(notified.Error()));
                return notified;
            }
        }
    }

    // 알림을 받은 쪽은 자기 필드만 고친다.
    if (!IsSettled() || spawnedTotal_ != spawned || componentRecords_.Count() != componentCount) {
        Log::Error(LogWorld,
                   "A component changed the world structure while level slot {Level} was "
                   "being saved",
                   level.slot);
        return Result<void>::Failure(ErrorCode::Busy);
    }

    return Result<void>::Success();
}

} // namespace rocks

#endif
