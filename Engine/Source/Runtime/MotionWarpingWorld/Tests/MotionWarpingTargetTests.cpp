#include "MotionWarpingScene.h"
#include "WarpWarningLog.h"

#include <Base/InitializerList.h>
#include <World/Movement/MovementComponent.generated.h>
#include <World/Movement/RotatingMovementComponent.generated.h>
#include <World/Movement/RotatingMovementComponent.h>

#include <math.h>

// 목표를 담고 그 자리를 읽는 시험이다(Docs/Design/MotionWarping 2.2, 4.7절).
namespace rocks::test {
namespace motion_warping_target_tests_file {

using namespace motion_warping_fixture;

constexpr Vec3 Forward(Speed* CompositionLength, 0.0f, 0.0f);

MotionWarpTarget Following(Name name, ObjectHandle component) noexcept {
    MotionWarpTarget target;
    target.name = name;
    target.component = WeakObjectRef<SceneComponent>(component);
    target.follows = true;
    return target;
}

TEST(MotionWarpingTargets_SetAndRemove) {
    WarpScene scene;
    REQUIRE(scene.ready);
    const ObjectHandle marker = scene.AddMarker(Vec3d(5.0, 6.0, 7.0));
    const ObjectHandle removed = scene.AddMarker(Vec3d());
    REQUIRE(!marker.IsNull() && scene.Current().DestroyComponent(removed));
    scene.Run(1);
    CHECK(scene.Warping([&](MotionWarpingComponent& c) noexcept {
        const Name ledge = scene.N("Ledge");
        const Rotator<double> level;
        CHECK(c.Targets().IsEmpty() && c.FindTarget(ledge) == nullptr);
        CHECK(c.RemoveTarget(ledge).Error() == ErrorCode::NotFound);
        c.RemoveAllTargets();
        REQUIRE(c.SetTargetTransform(ledge, Vec3d(1.0, 2.0, 3.0), level) &&
                c.SetTargetTransform(scene.N("Door"), Vec3d(4.0, 0.0, 0.0), level));

        // 오류면 앞의 목표가 남는다.
        CHECK(c.SetTargetTransform(Name{}, Vec3d(), level).Error() == ErrorCode::InvalidArgument);
        CHECK(c.SetTargetTransform(ledge, Vec3d(NAN, 0.0, 0.0), level).Error() ==
              ErrorCode::InvalidArgument);
        CHECK(c.SetTargetTransform(ledge, Vec3d(), Rotator<double>(0.0, INFINITY, 0.0)).Error() ==
              ErrorCode::InvalidArgument);
        MotionWarpTarget bad;
        bad.name = ledge;
        bad.locationOffset = Vec3d(0.0, NAN, 0.0);
        CHECK(c.SetTarget(bad).Error() == ErrorCode::InvalidArgument);
        bad.locationOffset = Vec3d();
        bad.rotationOffset = Rotator<double>(NAN, 0.0, 0.0);
        CHECK(c.SetTarget(bad).Error() == ErrorCode::InvalidArgument);
        CHECK(c.SetTargetComponent(ledge, {}).Error() == ErrorCode::InvalidArgument);
        CHECK(c.SetTargetComponent(ledge, WeakObjectRef<SceneComponent>(removed)).Error() ==
              ErrorCode::InvalidArgument);
        REQUIRE(c.FindTarget(ledge) != nullptr);
        CHECK(c.FindTarget(ledge)->location == Vec3d(1.0, 2.0, 3.0) && c.Targets().Size() == 2);

        // 같은 이름은 바꾼다.
        REQUIRE(c.SetTargetComponent(ledge, WeakObjectRef<SceneComponent>(marker)));
        CHECK(c.Targets().Size() == 2 && c.FindTarget(ledge)->follows &&
              c.FindTarget(ledge)->location == Vec3d(5.0, 6.0, 7.0));
        REQUIRE(c.RemoveTarget(ledge));
        CHECK(c.FindTarget(ledge) == nullptr && c.FindTarget(scene.N("Door")) != nullptr);
        c.RemoveAllTargets();
        CHECK(c.Targets().IsEmpty());
    }));
}

// 떨어진 자리의 축 셋이다. 목표는 (100, 0, 50)에서 90도 돌아 있고 주인은 원점에 있다.
TEST(MotionWarpingTargets_OffsetSpaces) {
    struct Case {
        MotionWarpOffsetSpace space;
        Vec3d expected;
    };

    // 목표에서 주인을 향하는 축이다. y는 위와 x에 직각이고 z는 x와 y에 직각이다.
    const double length = sqrt(100.0 * 100.0 + 50.0 * 50.0);
    const Vec3d toward(-100.0 / length, 0.0, -50.0 / length);
    const Vec3d side(0.0, -1.0, 0.0);
    const Vec3d up(-50.0 / length, 0.0, 100.0 / length);
    const Vec3d base(100.0, 0.0, 50.0);
    const Vec3d offset(10.0, 20.0, 30.0);
    const Case cases[] = {
        {MotionWarpOffsetSpace::Target, base + Vec3d(-20.0, 10.0, 30.0)},
        {MotionWarpOffsetSpace::World, base + offset},
        {MotionWarpOffsetSpace::TowardOwner,
         base + toward * offset.x + side * offset.y + up * offset.z},
    };
    for (const Case& test : cases) {
        WarpScene scene;
        REQUIRE(scene.ready);
        const ObjectHandle marker = scene.AddMarker(base, 90.0);
        MotionWarpTarget target = Following(scene.N("Ledge"), marker);
        target.follows = false;
        target.offsetSpace = test.space;
        target.locationOffset = offset;
        target.rotationOffset = Rotator<double>(0.0, 15.0, 0.0);
        CHECK(scene.Warping([&](MotionWarpingComponent& c) noexcept {
            REQUIRE(c.SetTarget(target));
            const MotionWarpTarget& read = *c.FindTarget(target.name);
            CHECK(IsNear(read.location, test.expected, 1.0e-9) &&
                  Near(read.rotation.yaw, 105.0, 1.0e-9));
        }));
    }
}

// 주인을 향하는 축은 목표를 줄 때 정한 그대로다. 주인이 목표와 수평으로 같은 자리면 목표의 축을
// 쓰고 경고한다.
TEST(MotionWarpingTargets_OwnerAxesStay) {
    WarpWarningLog log;
    WarpScene scene;
    REQUIRE(log.ready && scene.ready && scene.Apply(Attack, scene.Travel(Forward, {{"Ledge"}})));
    const ObjectHandle marker = scene.AddMarker(Vec3d(100.0, 0.0, 0.0));
    MotionWarpTarget target = Following(scene.N("Ledge"), marker);
    target.offsetSpace = MotionWarpOffsetSpace::TowardOwner;
    // 주인 쪽으로 가까이, 목표를 지나친 뒤에도 같은 쪽이다.
    target.locationOffset = Vec3d(-50.0, 0.0, 0.0);
    CHECK(scene.Warping([&](MotionWarpingComponent& c) noexcept { REQUIRE(c.SetTarget(target)); }));
    REQUIRE(!scene.Play(Attack).IsNull());
    scene.Run(StepsToEnd);
    CHECK(IsNear(scene.Location(), Vec3d(150.0, 0.0, 0.0)));
    CHECK(log.Count("right at the target") == 0);

    REQUIRE(scene.Place(marker, scene.Location() + Vec3d(0.0, 0.0, 40.0), 90.0));
    CHECK(scene.Warping([&](MotionWarpingComponent& c) noexcept {
        REQUIRE(c.SetTarget(target));
        CHECK(IsNear(c.FindTarget(target.name)->location,
                     scene.Location(marker) + Vec3d(0.0, -50.0, 0.0), 1.0e-6));
    }));
    CHECK(log.Count("right at the target") == 1);
}

// 따라가는 목표는 쓸 때마다 읽고, 사라지면 마지막 자리에 남는다. 따라가지 않으면 줄 때의 자리다.
TEST(MotionWarpingTargets_Follow) {
    enum class Change : uint8 {
        Move,
        MoveUnfollowed,
        Destroy
    };

    const Vec3d start(150.0, 0.0, 0.0);
    const Vec3d later(130.0, 60.0, 10.0);
    for (const Change change : {Change::Move, Change::MoveUnfollowed, Change::Destroy}) {
        WarpScene scene;
        REQUIRE(scene.ready && scene.Apply(Attack, scene.Travel(Forward, {{"Ledge"}})));
        const ObjectHandle marker = scene.AddMarker(start);
        MotionWarpTarget target = Following(scene.N("Ledge"), marker);
        target.follows = change != Change::MoveUnfollowed;
        CHECK(scene.Warping(
            [&](MotionWarpingComponent& c) noexcept { REQUIRE(c.SetTarget(target)); }));
        REQUIRE(!scene.Play(Attack).IsNull());
        scene.Run(4);
        REQUIRE(scene.Place(marker, later));
        scene.Run(1);
        if (change == Change::Destroy) {
            // 마지막으로 읽은 자리가 남는다.
            REQUIRE(scene.Current().DestroyComponent(marker));
        }

        scene.Run(1);
        CHECK(IsNear(scene.Location(), change == Change::MoveUnfollowed ? start : later));
    }
}

// 본과 소켓을 따라간다. 없는 이름이면 컴포넌트의 자리를 쓰고 목표마다 한 번 경고한다.
TEST(MotionWarpingTargets_Bones) {
    WarpWarningLog log;
    WarpScene scene;
    Runner other;
    REQUIRE(log.ready && scene.ready && scene.AddRunner(other) &&
            scene.Place(other.mesh, Vec3d(100.0, 0.0, 0.0), 90.0));
    scene.Run(1);
    struct Case {
        StringView bone;
        double reach;
    };

    // arm은 root에서 10, 소켓 grip은 arm에서 1만큼 앞이다.
    for (const Case& test : {Case{"", 0.0}, Case{"arm", 10.0}, Case{"grip", 11.0}}) {
        CHECK(scene.Warping([&](MotionWarpingComponent& c) noexcept {
            const Name name = scene.N("Hand");
            REQUIRE(c.SetTargetComponent(name, WeakObjectRef<SceneComponent>(other.mesh),
                                         test.bone.IsEmpty() ? Name{} : scene.N(test.bone)));
            CHECK(IsNear(c.FindTarget(name)->location, Vec3d(100.0, test.reach, 0.0), 1.0e-3) &&
                  Near(c.FindTarget(name)->rotation.yaw, 90.0, 1.0e-3));
        }));
    }

    CHECK(log.Count("does not have the bone or socket") == 0);
    CHECK(scene.Warping([&](MotionWarpingComponent& c) noexcept {
        REQUIRE(c.SetTargetComponent(scene.N("Ledge"), WeakObjectRef<SceneComponent>(other.mesh),
                                     scene.N("tail")));
        CHECK(IsNear(c.FindTarget(scene.N("Ledge"))->location, Vec3d(100.0, 0.0, 0.0)));
    }));
    scene.Select(scene.runner);
    REQUIRE(scene.Apply(Attack, scene.Travel(Forward, {{"Ledge"}})) &&
            !scene.Play(Attack).IsNull());
    scene.Run(StepsToEnd);
    CHECK(log.Count("does not have the bone or socket") == 1);
}

// 목표를 옮기는 메시가 뒤에 Tick할 차례여도 이번 프레임에 옮긴 자리를 쓴다. 목표를 없애면 순서가
// 돌아가고, 다시 주면 또 바뀐다.
TEST(MotionWarpingTargets_MoverTicksFirst) {
    WarpScene scene;
    Runner other;
    REQUIRE(scene.ready && scene.AddRunner(other));
    REQUIRE(scene.Apply(Attack, scene.Travel(Vec3(0.0f, Speed * CompositionLength, 0.0f), {})));
    scene.Select(scene.runner);
    REQUIRE(scene.Apply(Attack, scene.Travel(Forward, {{"Ledge"}})));
    for (const bool follows : {false, true, false, true}) {
        REQUIRE(scene.Place(scene.runner.mesh, Vec3d()) &&
                scene.Place(other.mesh, Vec3d(100.0, 0.0, 0.0)));
        const Vec3d apart(0.0, 0.0, 20.0);
        CHECK(scene.Warping([&](MotionWarpingComponent& c) noexcept {
            MotionWarpTarget target = Following(scene.N("Ledge"), other.mesh);
            target.locationOffset = apart;
            c.RemoveAllTargets();
            CHECK(!follows || c.SetTarget(target).IsOk());
        }));
        // 간선은 다음 단계부터 맞는다.
        scene.Run(1);
        // 간선이 없으면 앞에 만든 것이 먼저 Tick한다. 처리기에서 상대의 자리를 읽어 확인한다.
        Vec3d seen;
        auto watched = Result<DelegateHandle>::Failure(ErrorCode::NotReady);
        CHECK(scene.Warping([&](MotionWarpingComponent& c) noexcept {
            watched =
                c.beforeUpdate.TryAddLambda([&](WeakObjectRef<MotionWarpingComponent>) noexcept {
                    seen = scene.Location(other.mesh);
                });
        }));
        REQUIRE(watched);
        for (const Runner& runner : {scene.runner, other}) {
            scene.Select(runner);
            REQUIRE(!scene.Play(Attack).IsNull());
        }

        scene.Run(StepsToEnd);
        const Vec3d reached = scene.Location(other.mesh);
        CHECK(IsNear(reached, Vec3d(100.0, Speed * WindowEnd, 0.0)));
        CHECK(IsNear(seen, follows ? reached : reached - Vec3d(0.0, Speed * StepSeconds, 0.0)));
        if (follows) {
            CHECK(IsNear(scene.Location(), reached + apart));
        }

        CHECK(scene.Warping([&](MotionWarpingComponent& c) noexcept {
            CHECK(c.beforeUpdate.Remove(watched.Value()));
        }));
        // 끝까지 돌려 재생을 비운다.
        scene.Run(12);
    }
}

// 목표를 줄 때는 이어지지 않았던 순서다. 구간에 들어설 때 다시 맞춘다.
TEST(MotionWarpingTargets_AttachedLater) {
    WarpScene scene;
    Runner other;
    REQUIRE(scene.ready && scene.AddRunner(other));
    REQUIRE(scene.Apply(Attack, scene.Travel(Vec3(0.0f, Speed * CompositionLength, 0.0f), {})));
    scene.Select(scene.runner);
    REQUIRE(scene.Apply(Attack, scene.Travel(Forward, {{"Ledge"}})));
    const ObjectHandle marker = scene.AddMarker(Vec3d());
    REQUIRE(!marker.IsNull() && scene.Warping([&](MotionWarpingComponent& c) noexcept {
        REQUIRE(c.SetTarget(Following(scene.N("Ledge"), marker)));
    }));
    for (const Runner& runner : {scene.runner, other}) {
        scene.Select(runner);
        REQUIRE(!scene.Play(Attack).IsNull());
    }

    scene.Run(1);
    bool isAttached = false;
    REQUIRE(scene.Current().With<SceneComponent>(marker, [&](SceneComponent& value) noexcept {
        isAttached = value.AttachTo(other.mesh).IsOk();
    }) && isAttached);
    scene.Run(StepsToEnd - 1);
    CHECK(IsNear(scene.Location(marker), Vec3d(0.0, Speed * WindowEnd, 0.0)));
    CHECK(IsNear(scene.Location(), scene.Location(marker)));
}

// 자기 Actor에 붙어 있는 목표에는 순서를 걸지 않는다. 메시가 둘이어도 서로를 기다리지 않는다.
TEST(MotionWarpingTargets_OnItsOwnActor) {
    WarpWarningLog log;
    WarpScene scene;
    const ObjectHandle marker = scene.ready ? scene.AddMarker(Vec3d()) : ObjectHandle{};
    REQUIRE(log.ready && !marker.IsNull() &&
            scene.Current().AddComponent<SkeletalMeshComponent>(scene.runner.actor));
    bool isAttached = false;
    REQUIRE(scene.Current().With<SceneComponent>(marker, [&](SceneComponent& value) noexcept {
        isAttached = value.AttachTo(scene.runner.mesh).IsOk();
    }) && isAttached);
    REQUIRE(scene.Warping([&](MotionWarpingComponent& c) noexcept {
        CHECK(c.SetTarget(Following(scene.N("Ledge"), marker)).IsOk());
    }));
    scene.Run(2);
    CHECK(log.Count("prerequisite") == 0 && log.Count("follow") == 0);
}

// root motion을 가져가지 않는 이동 컴포넌트가 있어도 실제로 옮기는 메시를 기다린다.
TEST(MotionWarpingTargets_MoverWithMovementComponent) {
    WarpScene scene;
    Runner other;
    REQUIRE(scene.ready && scene.AddRunner(other));
    REQUIRE(scene.Apply(Attack, scene.Travel(Vec3(0.0f, Speed * CompositionLength, 0.0f), {})));
    const auto rotating = scene.Current().AddComponent<RotatingMovementComponent>(other.actor);
    bool isSet = false;
    REQUIRE(rotating &&
            scene.Current().With<RotatingMovementComponent>(
                rotating.Value(),
                [&](RotatingMovementComponent& value) noexcept {
                    CHECK(value.SetRotationRate(Rotator<double>()).IsOk());
                    isSet = value.SetUpdatedComponent(other.mesh).IsOk();
                }) &&
            isSet);
    scene.Select(scene.runner);
    REQUIRE(scene.Apply(Attack, scene.Travel(Forward, {{"Ledge"}})) &&
            scene.Warping([&](MotionWarpingComponent& c) noexcept {
                CHECK(c.SetTarget(Following(scene.N("Ledge"), other.mesh)).IsOk());
            }));
    scene.Run(1);
    for (const Runner& runner : {scene.runner, other}) {
        scene.Select(runner);
        REQUIRE(!scene.Play(Attack).IsNull());
    }

    scene.Run(StepsToEnd);
    CHECK(IsNear(scene.Location(other.mesh), Vec3d(0.0, Speed * WindowEnd, 0.0)));
    CHECK(IsNear(scene.Location(), scene.Location(other.mesh)));
}

// 둘이 서로를 목표로 하면 뒤에 건 쪽은 한 프레임 늦은 자리를 쓴다. 앞의 목표를 없애면 뒤의 것이
// 제 순서를 얻는다.
TEST(MotionWarpingTargets_MutualTargets) {
    WarpScene scene;
    Runner other;
    REQUIRE(scene.ready && scene.AddRunner(other));
    const Vec3 across(0.0f, Speed * CompositionLength, 0.0f);
    REQUIRE(scene.Apply(Attack, scene.Travel(across, {{"Partner"}})));
    scene.Select(scene.runner);
    REQUIRE(scene.Apply(Attack, scene.Travel(Forward, {{"Partner"}})));
    const Name partner = scene.N("Partner");
    const Vec3d apart(0.0, 50.0, 0.0);
    // 나중에 만든 other가 먼저 목표를 준다.
    CHECK(scene.Warping(other.warping, [&](MotionWarpingComponent& c) noexcept {
        MotionWarpTarget target = Following(partner, scene.runner.mesh);
        target.locationOffset = apart * -1.0;
        REQUIRE(c.SetTarget(target));
    }));
    CHECK(scene.Warping([&](MotionWarpingComponent& c) noexcept {
        MotionWarpTarget target = Following(partner, other.mesh);
        target.locationOffset = apart;
        REQUIRE(c.SetTarget(target));
    }));
    const auto playBoth = [&]() noexcept {
        REQUIRE(scene.Place(scene.runner.mesh, Vec3d()) &&
                scene.Place(other.mesh, Vec3d(100.0, 0.0, 0.0)));
        for (const Runner& runner : {scene.runner, other}) {
            scene.Select(runner);
            REQUIRE(!scene.Play(Attack).IsNull());
        }

        scene.Run(StepsToEnd - 1);
    };
    scene.Run(1);
    playBoth();
    const Vec3d late = scene.Location(other.mesh);
    scene.Run(1);
    // 앞에 도는 쪽은 상대의 앞 프레임 자리에, 뒤에 도는 쪽은 지금 자리에 맞춘다.
    CHECK(IsNear(scene.Location(), late + apart));
    CHECK(IsNear(scene.Location(other.mesh), scene.Location() - apart));

    scene.Run(12);
    CHECK(scene.Warping(other.warping, [&](MotionWarpingComponent& c) noexcept {
        REQUIRE(c.RemoveTarget(partner));
    }));
    playBoth();
    scene.Run(1);
    CHECK(IsNear(scene.Location(other.mesh), Vec3d(100.0, Speed * WindowEnd, 0.0)));
    CHECK(IsNear(scene.Location(), scene.Location(other.mesh) + apart));
}

// 편집기가 목표의 컴포넌트를 다시 만들면 새것을 따라간다. 다른 목표는 그대로다.
TEST(MotionWarpingTargets_RegeneratedComponent) {
    WarpScene scene;
    REQUIRE(scene.ready && scene.Apply(Attack, scene.Travel(Forward, {{"Ledge"}})));
    struct Remap {
        ObjectHandle before;
        ObjectHandle after;
    } remap{scene.AddMarker(Vec3d(10.0, 0.0, 0.0)), scene.AddMarker(Vec3d(120.0, 40.0, 30.0))};
    const ObjectHandle kept = scene.AddMarker(Vec3d());
    REQUIRE(!remap.before.IsNull() && !remap.after.IsNull() && !kept.IsNull());
    CHECK(scene.Warping([&](MotionWarpingComponent& c) noexcept {
        REQUIRE(c.SetTarget(Following(scene.N("Ledge"), remap.before)) &&
                c.SetTarget(Following(scene.N("Door"), kept)));
    }));
    const auto newHandle = [](void* user, ObjectHandle old) noexcept {
        const Remap& own = *static_cast<const Remap*>(user);
        return old == own.before ? own.after : old;
    };
    REQUIRE(scene.Current().RemapRegeneratedHandles(newHandle, &remap));
    CHECK(scene.Warping([&](MotionWarpingComponent& c) noexcept {
        REQUIRE(c.FindTarget(scene.N("Ledge")) != nullptr &&
                c.FindTarget(scene.N("Door")) != nullptr);
        CHECK(c.FindTarget(scene.N("Ledge"))->component.Handle() == remap.after);
        CHECK(c.FindTarget(scene.N("Door"))->component.Handle() == kept);
    }));
    REQUIRE(!scene.Play(Attack).IsNull());
    scene.Run(StepsToEnd);
    CHECK(IsNear(scene.Location(), scene.Location(remap.after)));
}

// 목표를 줄 때 할당이 어디서 실패해도 목표가 온전히 들어가거나 아예 없다. 다시 주면 된다.
TEST(MotionWarpingTargets_AllocationFailure) {
    WarpScene scene;
    REQUIRE(scene.ready);
    const ObjectHandle marker = scene.AddMarker(Vec3d(5.0, 0.0, 0.0));
    NFailAllocator& allocator = scene.fixture.worldAllocator;
    uint32 failures = 0;
    bool isFailing = true;
    for (uint64 attempt = 1; isFailing; ++attempt) {
        // 처음 쓰는 컴포넌트라야 실행 상태부터 만든다.
        const ObjectHandle warping = scene.AddWarping(scene.runner.actor);
        REQUIRE(!marker.IsNull() && !warping.IsNull());
        CHECK(scene.Warping(warping, [&](MotionWarpingComponent& c) noexcept {
            const MotionWarpTarget target = Following(scene.N("Ledge"), marker);
            allocator.FailOnAttempt(attempt);
            const auto set = c.SetTarget(target);
            isFailing = allocator.Attempts() >= attempt;
            allocator.DisableFailure();
            if (!set) {
                ++failures;
                CHECK(set.Error() == ErrorCode::OutOfMemory && c.Targets().IsEmpty());
                CHECK(c.SetTarget(target).IsOk());
            }

            CHECK(c.Targets().Size() == 1 && c.Targets()[0].location == Vec3d(5.0, 0.0, 0.0));
        }));
        REQUIRE(scene.Current().DestroyComponent(warping));
        scene.Run(1);
    }

    CHECK(failures > 0);
}

} // namespace motion_warping_target_tests_file
} // namespace rocks::test
