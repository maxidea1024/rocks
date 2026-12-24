#include "ListStandaloneLevelInstances.h"

#include <Core/Containers/Array.h>
#include <LevelAssets/LevelInstanceActor.generated.h>
#include <LevelAssets/LevelInstanceActor.h>
#include <LevelAssets/LevelInstanceSubsystem.h>
#include <World/World.h>

namespace rocks::bake_extract {

namespace ListStandaloneLevelInstances_cpp {

namespace {

// 레벨 인스턴스 Actor 하나다.
struct InstanceLink {
    // 이 Actor가 읽는 Level의 인스턴스 Guid다.
    Guid instance{};
    // 이 Actor가 놓인 Level의 인스턴스 Guid다(단독 Level이면 빈 값).
    Guid parent{};
    bool isStandalone = false;
};

Result<void> ListLinks(World& world, Array<InstanceLink>& out) noexcept {
    auto listed = Result<void>::Success();
    world.ForEachActor([&](ObjectHandle actor) noexcept {
        if (!listed || world.IsPendingDestroy(actor) || !world.Resolve<LevelInstanceActor>(actor)) {
            return;
        }

        InstanceLink link;
        link.instance = LevelInstanceSubsystem::DeriveLevelInstanceGuid(world.GetEntityId(actor));
        if (auto level = world.GetActorLevel(actor)) {
            if (auto parent = world.GetLevelInstanceGuid(level.Value())) {
                link.parent = parent.Value();
            }
        }

        (void)world.With<LevelInstanceActor>(actor, [&](const LevelInstanceActor& value) noexcept {
            link.isStandalone = value.runtimeBehavior == LevelInstanceRuntimeBehavior::Standalone;
        });
        // 쿠킹은 배치가 펼친 레벨 인스턴스를 runtimeBehavior와 무관하게 굽지 않고 따로 읽는다.
        link.isStandalone = link.isStandalone || world.GetPlacementMember(actor).instance != Guid{};
        listed = out.TryPushBack(link);
    });
    return listed;
}

} // namespace

} // namespace ListStandaloneLevelInstances_cpp

Result<void> ListStandaloneLevelInstances(Allocator& allocator, World& world,
                                          HashSet<Guid>& out) noexcept {
    using namespace ListStandaloneLevelInstances_cpp;
    Array<InstanceLink> links(allocator);
    if (auto listed = ListLinks(world, links); !listed) {
        return listed;
    }

    // 안쪽 인스턴스가 바깥보다 먼저 올 수 있어 더할 것이 없을 때까지 돈다(도는 횟수는 중첩 깊이다).
    for (bool added = true; added;) {
        added = false;
        for (const InstanceLink& link : links) {
            if (out.Contains(link.instance) || !(link.isStandalone || out.Contains(link.parent))) {
                continue;
            }

            if (auto inserted = out.Add(link.instance); !inserted) {
                return Result<void>::Failure(inserted.Error());
            }

            added = true;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::bake_extract
