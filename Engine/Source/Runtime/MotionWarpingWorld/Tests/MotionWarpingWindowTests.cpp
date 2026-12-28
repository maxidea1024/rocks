#include "MotionWarpingScene.h"
#include "WarpWarningLog.h"

#include <World/Movement/RootMotionModifierContext.h>
#include <math.h>

// 구간이 끊기는 경우와 처리기, 코드로 더한 구간의 시험이다(Docs/Design/MotionWarping 4.3, 4.7절).
namespace rocks::test {
namespace motion_warping_window_tests_file {

using namespace motion_warping_fixture;

constexpr Vec3 Forward(Speed* CompositionLength, 0.0f, 0.0f);
constexpr Vec3d Ledge(120.0, 40.0, 30.0);
// 구간의 가운데까지 도는 프레임 수다.
constexpr int StepsToMiddle = 4;

// 목표가 있는 구간을 재생해 가운데까지 돈다.
struct PassingScene : WarpScene {
    PassingScene() noexcept {
        ready = ready && Apply(Attack, Travel(Forward, {{"Ledge"}})) && SetTarget("Ledge", Ledge);
        handle = ready ? Play(Attack) : Handle{};
        ready = ready && !handle.IsNull();
        Run(ready ? StepsToMiddle : 0);
        ready = ready && notices.Is("UBU");
    }

    bool IsTicking() noexcept {
        bool isTicking = false;
        CHECK(Warping([&](MotionWarpingComponent& c) noexcept { isTicking = c.IsTickEnabled(); }));
        return isTicking;
    }

    Handle handle;
};

// 움직임이 없어도 끊긴 프레임에 알린다. 재생이 끝나면 Tick을 끈다.
TEST(MotionWarpingWindows_Interrupted) {
    PassingScene stopped;
    REQUIRE(stopped.ready && stopped.IsTicking());
    REQUIRE(stopped.With([&](SkeletalMeshComponent& c) noexcept {
        return c.StopAnimationComposition(stopped.handle).IsOk();
    }));
    const Vec3d before = stopped.Location();
    stopped.Run(1);
    CHECK(stopped.notices.Is("UBUE") &&
          stopped.notices.EndsWith(MotionWarpWindowEnd::Interrupted) &&
          IsNear(stopped.Location(), before));
    // 블렌드 아웃이 끝나야 재생이 없어진다.
    stopped.Run(3);
    CHECK(stopped.notices.Is("UBUE") && !stopped.IsTicking());

    // 같은 슬롯 그룹의 새 재생이 앞의 것을 끊는다. 새 재생은 구간을 처음부터 지난다.
    PassingScene replaced;
    REQUIRE(replaced.ready && !replaced.Play(Attack).IsNull());
    replaced.Run(1);
    CHECK(replaced.notices.EndsWith(MotionWarpWindowEnd::Interrupted) && replaced.IsTicking());
    replaced.Run(StepsToEnd - 1);
    CHECK(replaced.notices.Count('B') == 2 &&
          replaced.notices.EndsWith(MotionWarpWindowEnd::Reached) &&
          IsNear(replaced.Location(), Ledge));

    // 메시가 사라져도 끝난다.
    PassingScene removed;
    REQUIRE(removed.ready && removed.Current().DestroyComponent(removed.runner.mesh));
    removed.Run(1);
    CHECK(removed.notices.EndsWith(MotionWarpWindowEnd::Interrupted) && !removed.IsTicking());
}

// 모두 섞는 방식은 블렌드 아웃 중에도 재생을 내놓는다. 끊긴 것은 한 번만 알리고, 닿지 못하는
// 구간의 경고도 재생마다 한 번이다.
TEST(MotionWarpingWindows_BlendingOut) {
    WarpWarningLog log;
    WarpScene scene;
    scene.SetMode(Mode::Everything);
    REQUIRE(log.ready && scene.ready && scene.PlayMovingClip() &&
            scene.Apply(Attack, scene.Travel(Forward, {{"Ledge", WindowStart, 1.9f}})) &&
            scene.SetTarget("Ledge", Ledge));
    const Handle handle = scene.Play(Attack);
    REQUIRE(!handle.IsNull());
    scene.Run(StepsToMiddle);
    CHECK(scene.notices.Is("UBU"));
    REQUIRE(scene.With([&](SkeletalMeshComponent& c) noexcept {
        return c.StopAnimationComposition(handle).IsOk();
    }));
    scene.Run(4);
    CHECK(scene.notices.Is("UBUE") && scene.notices.EndsWith(MotionWarpWindowEnd::Interrupted));
    CHECK(log.Count("ends after the root motion stops") == 1);
}

// 구간 밖으로 옮기거나 구간의 앞으로 되돌아가면 벗어난 것이다.
TEST(MotionWarpingWindows_Left) {
    PassingScene jumped;
    REQUIRE(jumped.ready && jumped.With([&](SkeletalMeshComponent& c) noexcept {
        return c.JumpToAnimationCompositionSection(jumped.handle, jumped.N("B")).IsOk();
    }));
    jumped.Run(1);
    CHECK(jumped.notices.Is("UBUE") && jumped.notices.EndsWith(MotionWarpWindowEnd::Left));

    // 거꾸로 재생하면 앞쪽 끝에서 블렌드 아웃한다. 구간을 그보다 뒤에 둔다.
    WarpScene reversed;
    REQUIRE(reversed.ready &&
            reversed.Apply(Attack, reversed.Travel(Forward, {{"Ledge", 0.75f, 1.25f}})) &&
            reversed.SetTarget("Ledge", Ledge));
    const Handle handle = reversed.Play(Attack);
    reversed.Run(StepsToEnd + 2);
    REQUIRE(reversed.notices.Is("UBU") && reversed.With([&](SkeletalMeshComponent& c) noexcept {
        return c.SetAnimationCompositionPlayRate(handle, -1.0f).IsOk();
    }));
    reversed.Run(3);
    CHECK(reversed.notices.Count('E') == 1 && reversed.notices.EndsWith(MotionWarpWindowEnd::Left));
}

// 메시가 움직임을 버리는 동안에도 구간은 같은 까닭으로 끝난다.
TEST(MotionWarpingWindows_EndsWhileDiscarding) {
    PassingScene scene;
    REQUIRE(scene.ready);
    const Vec3d before = scene.Location();
    REQUIRE(scene.With([&](SkeletalMeshComponent& c) noexcept {
        c.SetMobility(ComponentMobility::Static);
        return true;
    }));
    scene.Run(2);
    CHECK(scene.notices.Is("UBUE") && scene.notices.EndsWith(MotionWarpWindowEnd::Reached) &&
          IsNear(scene.Location(), before));
}

// 끈 구간은 벗어날 때까지 애니메이션 그대로다. 다시 들어오면 새로 시작한다.
TEST(MotionWarpingWindows_DisableActive) {
    PassingScene scene;
    REQUIRE(scene.ready);
    const Vec3d before = scene.Location();
    CHECK(scene.Warping([&](MotionWarpingComponent& c) noexcept {
        c.DisableActiveWindows();
        CHECK(scene.notices.Is("UBUE") && scene.notices.EndsWith(MotionWarpWindowEnd::Disabled) &&
              !c.IsInWindow(scene.N("Ledge")));
        Array<MotionWarpWindowInfo> windows(scene.fixture.allocator);
        REQUIRE(c.CopyActiveWindows(windows) && windows.Size() == 1);
        CHECK(windows[0].phase == MotionWarpWindowPhase::Disabled);
        // 두 번 꺼도 한 번만 알린다.
        c.DisableActiveWindows();
    }));
    scene.Run(2);
    CHECK(scene.notices.Is("UBUE") &&
          IsNear(scene.Location(), before + Vec3d(Speed * 0.25, 0.0, 0.0)));

    scene.Run(1);
    REQUIRE(scene.With([&](SkeletalMeshComponent& c) noexcept {
        return c.SetAnimationCompositionPosition(scene.handle, 0.0f, false).IsOk();
    }));
    scene.Run(StepsToEnd);
    CHECK(scene.notices.Count('B') == 2 && scene.notices.EndsWith(MotionWarpWindowEnd::Reached) &&
          IsNear(scene.Location(), Ledge));
}

// 컴포넌트를 끄면 지나던 구간이 끝난다. 다시 켜면 남은 구간에서 맞춘다.
TEST(MotionWarpingWindows_DisabledComponent) {
    PassingScene scene;
    REQUIRE(scene.ready);
    const Vec3d before = scene.Location();
    const auto setEnabled = [&](bool enabled) noexcept {
        CHECK(scene.Warping(
            [&](MotionWarpingComponent& c) noexcept { CHECK(c.SetEnabled(enabled).IsOk()); }));
    };
    setEnabled(false);
    CHECK(scene.notices.EndsWith(MotionWarpWindowEnd::Interrupted) && !scene.IsTicking());
    scene.Run(1);
    CHECK(IsNear(scene.Location(), before + Vec3d(Speed * StepSeconds, 0.0, 0.0)));
    setEnabled(true);
    scene.Run(1);
    CHECK(scene.notices.EndsWith(MotionWarpWindowEnd::Reached) && IsNear(scene.Location(), Ledge));
}

// beforeUpdate에서 준 목표는 이번 진행부터 쓴다. 들어서는 구간이 isStarting으로 보인다.
TEST(MotionWarpingWindows_TargetBeforeUpdate) {
    WarpScene scene;
    REQUIRE(scene.ready && scene.Apply(Attack, scene.Travel(Forward, {{"Ledge"}})));
    struct Seen {
        uint32 starts = 0;
        uint32 continues = 0;
    } seen;
    CHECK(scene.Warping([&](MotionWarpingComponent& c) noexcept {
        REQUIRE(c.beforeUpdate.TryAddLambda([&](WeakObjectRef<MotionWarpingComponent>) noexcept {
            Array<MotionWarpWindowInfo> windows(scene.fixture.allocator);
            CHECK(c.CopyActiveWindows(windows).IsOk() && windows.Size() == 1 &&
                  c.IsInWindow(scene.N("Ledge")));
            for (const MotionWarpWindowInfo& window : windows) {
                seen.starts += window.isStarting ? 1 : 0;
                seen.continues += window.isStarting ? 0 : 1;
                if (window.isStarting) {
                    CHECK(window.phase == MotionWarpWindowPhase::Waiting &&
                          window.target == scene.N("Ledge"));
                    CHECK(c.SetTargetTransform(window.target, Ledge, Rotator<double>()).IsOk());
                }
            }
        }));
    }));
    // 구간을 한 프레임에 지나도 닿는다.
    REQUIRE(!scene.Play(Attack).IsNull());
    scene.Run(1, WindowEnd);
    CHECK(seen.starts == 1 && seen.continues == 0 && IsNear(scene.Location(), Ledge));
}

enum class HandlerChange : uint8 {
    Stop,
    SetPosition,
    Restart,
    AddTarget,
    AddWindow,
    DisableWindows,
    DisableComponent,
    RemoveComponent,
    DestroyActor
};

// 마지막 진행의 beforeUpdate에서 바꾼다. 재생을 바꿔도 이미 지나간 시간의 움직임은 그대로 고친다.
// 컴포넌트를 끄거나 없애면 애니메이션 그대로 움직인다.
TEST(MotionWarpingWindows_HandlerChanges) {
    for (const HandlerChange change :
         {HandlerChange::Stop, HandlerChange::SetPosition, HandlerChange::Restart,
          HandlerChange::AddTarget, HandlerChange::AddWindow, HandlerChange::DisableWindows,
          HandlerChange::DisableComponent, HandlerChange::RemoveComponent,
          HandlerChange::DestroyActor}) {
        PassingScene scene;
        REQUIRE(scene.ready);
        scene.Run(1);
        const Vec3d before = scene.Location();
        World& world = scene.Current();
        const auto run = [&](MotionWarpingComponent& c) noexcept {
            switch (change) {
            case HandlerChange::Stop:
                CHECK(scene.With([&](SkeletalMeshComponent& mesh) noexcept {
                    return mesh.StopAnimationComposition(scene.handle).IsOk();
                }));
                break;
            case HandlerChange::SetPosition:
                CHECK(scene.With([&](SkeletalMeshComponent& mesh) noexcept {
                    return mesh.SetAnimationCompositionPosition(scene.handle, 1.25f, false).IsOk();
                }));
                break;
            case HandlerChange::Restart:
                CHECK(!scene.Play(Attack).IsNull());
                break;
            case HandlerChange::AddTarget:
                for (int index = 0; index < 16; ++index) {
                    char name[] = "Other0";
                    name[5] = static_cast<char>('a' + index);
                    CHECK(
                        c.SetTargetTransform(scene.N(StringView(name)), Vec3d(), Rotator<double>())
                            .IsOk());
                }

                break;
            case HandlerChange::AddWindow:
                for (int index = 0; index < 16; ++index) {
                    CHECK(c.AddWindow(scene.handle, 1.5f, 1.625f, scene.Settings("Ledge")).IsOk());
                }

                break;
            case HandlerChange::DisableWindows:
                c.DisableActiveWindows();
                break;
            case HandlerChange::DisableComponent:
                CHECK(c.SetEnabled(false).IsOk());
                break;
            case HandlerChange::RemoveComponent:
                CHECK(world.DestroyComponent(scene.runner.warping).IsOk());
                break;
            case HandlerChange::DestroyActor:
                CHECK(world.DestroyActor(scene.runner.actor).IsOk());
                break;
            }
        };
        CHECK(scene.Warping([&](MotionWarpingComponent& c) noexcept {
            REQUIRE(c.beforeUpdate.TryAddLambda(
                [&](WeakObjectRef<MotionWarpingComponent>) noexcept { run(c); }));
        }));
        scene.Run(1);
        if (change == HandlerChange::DestroyActor) {
            CHECK(!world.With<Actor>(scene.runner.actor, [](Actor&) noexcept {}));
            continue;
        }

        const bool isWarped = change != HandlerChange::DisableWindows &&
                              change != HandlerChange::DisableComponent &&
                              change != HandlerChange::RemoveComponent;
        CHECK(IsNear(scene.Location(),
                     isWarped ? Ledge : before + Vec3d(Speed * StepSeconds, 0.0, 0.0)));
        const MotionWarpWindowEnd reason =
            change == HandlerChange::DisableWindows     ? MotionWarpWindowEnd::Disabled
            : change == HandlerChange::DisableComponent ? MotionWarpWindowEnd::Interrupted
                                                        : MotionWarpWindowEnd::Reached;
        // 없앤 컴포넌트도 시작을 알린 구간의 끝을 알린다.
        CHECK(scene.notices.Count('E') == 1 && scene.notices.EndsWith(reason));
        scene.Run(2);
    }
}

// 들어서는 구간을 beforeUpdate에서 끄면 시작과 끝을 알리지 않는다.
TEST(MotionWarpingWindows_DisabledBeforeStart) {
    // 프레임의 경계에서 시작하는 것, 가운데에서 시작하는 것, 한 프레임에 지나는 것이다.
    for (const WindowSpec& window :
         {WindowSpec{"Ledge"}, WindowSpec{"Ledge", 0.3f, 0.7f}, WindowSpec{"Ledge", 0.3f, 0.35f}}) {
        WarpScene scene;
        REQUIRE(scene.ready && scene.Apply(Attack, scene.Travel(Forward, {window})) &&
                scene.SetTarget("Ledge", Ledge));
        bool disables = true;
        CHECK(scene.Warping([&](MotionWarpingComponent& c) noexcept {
            REQUIRE(
                c.beforeUpdate.TryAddLambda([&](WeakObjectRef<MotionWarpingComponent>) noexcept {
                    if (disables) {
                        c.DisableActiveWindows();
                        c.DisableActiveWindows();
                        CHECK(!c.IsInWindow(scene.N("Ledge")));
                    }
                }));
        }));
        const Handle handle = scene.Play(Attack);
        REQUIRE(!handle.IsNull());
        scene.Run(StepsToEnd + 1);
        CHECK(scene.notices.Is("U"));
        CHECK(IsNear(scene.Location(), Vec3d(Speed * (WindowEnd + StepSeconds), 0.0, 0.0)));

        // 벗어났다가 다시 들어오면 켜진다.
        disables = false;
        REQUIRE(scene.With([&](SkeletalMeshComponent& c) noexcept {
            return c.SetAnimationCompositionPosition(handle, 0.0f, false).IsOk();
        }));
        scene.Run(StepsToEnd);
        CHECK(scene.notices.Count('B') == 1 &&
              scene.notices.EndsWith(MotionWarpWindowEnd::Reached));
    }
}

// 알림의 처리기에서 구간을 끄거나 컴포넌트를 없애도 된다. 이어진 알림은 차례대로 나온다.
TEST(MotionWarpingWindows_ChangesInNotices) {
    WarpScene scene;
    REQUIRE(scene.ready && scene.Apply(Attack, scene.Travel(Forward, {{"Ledge"}, {"Ledge"}})) &&
            scene.SetTarget("Ledge", Ledge));
    CHECK(scene.Warping([&](MotionWarpingComponent& c) noexcept {
        REQUIRE(c.windowBegan.TryAddLambda(
            [&](WeakObjectRef<MotionWarpingComponent>, const MotionWarpWindowInfo&) noexcept {
                c.DisableActiveWindows();
            }));
    }));
    REQUIRE(!scene.Play(Attack).IsNull());
    scene.Run(StepsToMiddle);
    CHECK(scene.notices.Is("UBBEE") && scene.notices.EndsWith(MotionWarpWindowEnd::Disabled));

    WarpScene removed;
    REQUIRE(removed.ready && removed.Apply(Attack, removed.Travel(Forward, {{"Ledge"}})) &&
            removed.SetTarget("Ledge", Ledge));
    CHECK(removed.Warping([&](MotionWarpingComponent& c) noexcept {
        REQUIRE(c.windowBegan.TryAddLambda(
            [&](WeakObjectRef<MotionWarpingComponent>, const MotionWarpWindowInfo&) noexcept {
                CHECK(removed.Current().DestroyComponent(removed.runner.warping).IsOk());
            }));
    }));
    REQUIRE(!removed.Play(Attack).IsNull());
    removed.Run(StepsToEnd);
    CHECK(removed.notices.Is("UBE") && removed.notices.EndsWith(MotionWarpWindowEnd::Interrupted) &&
          removed.Location().x > Speed * WindowStart);
}

// 처리기 안에서 같은 컴포넌트에 움직임을 또 맡기면 고치지 않는다.
TEST(MotionWarpingWindows_NestedUpdate) {
    WarpWarningLog log;
    WarpScene scene;
    REQUIRE(log.ready && scene.ready && scene.Apply(Attack, scene.Travel(Forward, {{"Ledge"}})) &&
            scene.SetTarget("Ledge", Ledge));
    CHECK(scene.Warping([&](MotionWarpingComponent& c) noexcept {
        REQUIRE(c.beforeUpdate.TryAddLambda([&](WeakObjectRef<MotionWarpingComponent>) noexcept {
            RootMotionModifierContext context;
            context.provider = scene.runner.mesh;
            context.deltaSeconds = StepSeconds;
            context.translationScale = 2.0;
            Transform3f motion = Transform3f::Identity();
            motion.translation = Vec3(1.0f, 2.0f, 3.0f);
            const Transform3f same = c.ModifyRootMotion(context, motion);
            CHECK(same.translation.x == 2.0f && same.translation.y == 4.0f &&
                  same.translation.z == 6.0f);
        }));
    }));
    REQUIRE(!scene.Play(Attack).IsNull());
    scene.Run(StepsToEnd);
    CHECK(IsNear(scene.Location(), Ledge) &&
          log.Count("requested inside a warp event handler") == StepsToEnd - 2);
}

// 코드로 더한 구간은 에셋의 구간처럼 일하고, 그 재생에서만 쓴다.
TEST(MotionWarpingWindows_AddWindow) {
    WarpScene scene;
    REQUIRE(scene.ready && scene.Apply(Attack, scene.Travel(Forward, {})) &&
            scene.SetTarget("Ledge", Ledge));
    const Handle handle = scene.Play(Attack);
    REQUIRE(!handle.IsNull());
    CHECK(scene.Warping([&](MotionWarpingComponent& c) noexcept {
        const auto add = [&](Handle to, float start, float end, StringView target) noexcept {
            const auto added =
                c.AddWindow(to, start, end,
                            target.IsEmpty() ? MotionWarpEventSettings(scene.fixture.allocator)
                                             : scene.Settings(target));
            return added ? ErrorCode::None : added.Error();
        };
        CHECK(add(Handle{}, 0.25f, 0.75f, "Ledge") == ErrorCode::StaleHandle);
        CHECK(add(handle, 0.75f, 0.25f, "Ledge") == ErrorCode::InvalidArgument);
        CHECK(add(handle, 0.25f, 0.25f, "Ledge") == ErrorCode::InvalidArgument);
        CHECK(add(handle, -0.25f, 0.25f, "Ledge") == ErrorCode::InvalidArgument);
        CHECK(add(handle, NAN, 0.25f, "Ledge") == ErrorCode::InvalidArgument);
        CHECK(add(handle, 0.25f, INFINITY, "Ledge") == ErrorCode::InvalidArgument);
        CHECK(add(handle, 0.25f, 0.75f, "") == ErrorCode::InvalidArgument);
        CHECK(add(handle, 0.25f, 0.75f, "Ledge") == ErrorCode::None);
        RootMotionScaleEventSettings scale;
        scale.scale = Vec3(NAN, 1.0f, 1.0f);
        CHECK(c.AddWindow(handle, 1.0f, 1.25f, scale).Error() == ErrorCode::InvalidArgument);
        scale.scale = Vec3::Splat(3.0f);
        CHECK(c.AddWindow(handle, 1.0f, 1.25f, scale).IsOk());
    }));
    scene.Run(StepsToEnd);
    CHECK(IsNear(scene.Location(), Ledge));
    scene.Run(4);
    // 0.25초는 그대로, 0.25초는 세 배다.
    CHECK(IsNear(scene.Location(), Ledge + Vec3d(Speed, 0.0, 0.0)) &&
          scene.notices.Count('B') == 2);
    scene.Run(8);
    CHECK(scene.Warping([&](MotionWarpingComponent& c) noexcept {
        CHECK(!c.IsTickEnabled());
        CHECK(c.AddWindow(handle, 0.25f, 0.75f, scene.Settings("Ledge")).Error() ==
              ErrorCode::StaleHandle);
    }));
    REQUIRE(!scene.Play(Attack).IsNull());
    scene.Run(StepsToEnd);
    CHECK(scene.notices.Count('B') == 2);

    // 더한 구간은 에셋의 구간 뒤에 적용한다.
    WarpScene both;
    REQUIRE(both.ready && both.SetTarget("First", Vec3d(-10.0, 0.0, 0.0)) &&
            both.SetTarget("Ledge", Ledge) &&
            both.Apply(Attack, both.Travel(Forward, {{"First"}})));
    const Handle second = both.Play(Attack);
    REQUIRE(!second.IsNull());
    CHECK(both.Warping([&](MotionWarpingComponent& c) noexcept {
        CHECK(c.AddWindow(second, WindowStart, WindowEnd, both.Settings("Ledge")).IsOk());
    }));
    both.Run(StepsToEnd);
    REQUIRE(both.notices.Count('B') == 2);
    CHECK(both.notices.seen[1].window.target == both.N("First") && IsNear(both.Location(), Ledge));
}

} // namespace motion_warping_window_tests_file
} // namespace rocks::test
