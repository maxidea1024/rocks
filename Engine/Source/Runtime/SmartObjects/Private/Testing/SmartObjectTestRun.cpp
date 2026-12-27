#include "SmartObjectTestRun.h"

#include "../SmartObjectsLog.h"

#include <Core/Move.h>
#include <SmartObjects/SmartObjectSubsystem.h>
#include <SmartObjects/Testing/SmartObjectTest.generated.h>
#include <SmartObjects/Testing/SmartObjectTest.h>
#include <SmartObjects/Testing/SmartObjectTestActor.generated.h>
#include <SmartObjects/Testing/SmartObjectTestActor.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>
#include <World/World.h>

namespace rocks::detail {

namespace {

bool SameSmartObjectTestPlace(const Transform& left, const Transform& right) noexcept {
    return left.translation == right.translation && left.rotation == right.rotation &&
           left.scale == right.scale;
}

} // namespace

bool SmartObjectTestRun::Read(World& world) noexcept {
    // 파괴는 frame 끝에 하므로 그때까지 Actor가 남아 있다.
    if (world.IsPendingDestroy(actor)) {
        return false;
    }

    ObjectHandle root;
    read.Clear();
    Result<void> listed = Result<void>::Success();
    const auto opened =
        world.With<SmartObjectTestActor>(actor, [&](SmartObjectTestActor& value) noexcept {
            runEveryFrame = value.runEveryFrame;
            runsObjects = value.runSmartObjectsInEditor;
            runInGame = value.runInGame;
            root = value.RootComponent();
            for (usize index = 0; listed && index < value.tests.Size(); ++index) {
                const ObjectHandle test = value.tests[index];
                if (!test.IsNull()) {
                    listed = read.TryPushBack(Test{test, 0});
                }
            }
        });
    if (!opened) {
        return false;
    }

    readable = listed.IsOk();
    if (!readable) {
        if (!reported) {
            reported = true;
            Log::Warning(LogSmartObjects,
                         "Smart object test actor {Actor} can't list its tests: "
                         "{Error}",
                         world.GetEntityId(actor), ErrorCodeName(listed.Error()));
        }

        return true;
    }

    for (Test& test : read) {
        (void)world.With<SmartObjectTest>(test.object, [&](SmartObjectTest& value) noexcept {
            test.requests = value.RunRequests();
        });
    }

    (void)world.With<SceneComponent>(root, [&](SceneComponent& scene) noexcept {
        transform = Transform(scene.WorldQuaternion(), scene.WorldLocation(), scene.WorldScale3D());
    });
    return true;
}

void SmartObjectTestRun::Update(World& world, SmartObjectSubsystem& objects) noexcept {
    if (ran && !runEveryFrame && ranLayout == objects.LayoutSerial() &&
        SameSmartObjectTestPlace(ranAt, transform) && tests == read) {
        return;
    }

    // 목록에서 빠진 시험의 결과도 버린다.
    Reset(world);
    // 두 목록의 메모리를 번갈아 쓴다.
    Array<Test> previous(Move(tests));
    tests = Move(read);
    read = Move(previous);
    ranAt = transform;
    // 시험이 객체를 바꾸면 다음 frame에 다시 돈다.
    ranLayout = objects.LayoutSerial();
    ran = true;
    const SmartObjectTestContext context{world, objects, actor, transform};
    const auto canGoOn = [&]() noexcept {
        return !closed && !world.IsPendingDestroy(actor) && objects.IsRunning();
    };
    for (usize index = 0; index < tests.Size() && canGoOn(); ++index) {
        (void)world.With<SmartObjectTest>(
            tests[index].object, [&](SmartObjectTest& value) noexcept { value.Run(context); });
    }
}

void SmartObjectTestRun::Reset(World& world) noexcept {
    if (!ran) {
        return;
    }

    ran = false;
    for (const Test& test : tests) {
        (void)world.With<SmartObjectTest>(test.object,
                                          [](SmartObjectTest& value) noexcept { value.Reset(); });
    }
}

void SmartObjectTestRun::Draw(World& world, SmartObjectSubsystem& objects,
                              LineBatcher& out) const noexcept {
    if (!ran || closed) {
        return;
    }

    const SmartObjectTestContext context{world, objects, actor, transform};
    for (const Test& test : tests) {
        (void)world.With<SmartObjectTest>(
            test.object, [&](SmartObjectTest& value) noexcept { value.Draw(context, out); });
    }
}

} // namespace rocks::detail
