#include "MotionWarpingScene.h"
#include "WarpCharacterScene.h"

#include <math.h>

#include <Base/InitializerList.h>

// 목표의 규칙의 시험이다(Docs/Design/MotionWarping 2.4, 4.7절).
namespace rocks::test {
namespace motion_warping_rule_tests_file {

using namespace motion_warping_fixture;
using Effect = MotionWarpRuleEffect;

constexpr Vec3 Forward(Speed* CompositionLength, 0.0f, 0.0f);
constexpr Vec3d Ledge(120.0, 40.0, 30.0);
// 애니메이션이 한 프레임에 가는 거리다.
constexpr Vec3d Step(Speed* StepSeconds, 0.0, 0.0);
// 구간의 가운데까지 도는 프레임 수다. 그 가운데 둘이 구간을 지난다.
constexpr int StepsToMiddle = 4;
constexpr double Limit = 300.0;
constexpr Vec3d TooFar(1000.0, 0.0, 0.0);

MotionWarpCondition FarFrom(ObjectHandle component, double margin = 0.0) noexcept {
    MotionWarpCondition condition;
    condition.value = Limit;
    condition.margin = margin;
    condition.measuresComponent = true;
    condition.component = WeakObjectRef<SceneComponent>(component);
    return condition;
}

// 목표에서 떨어져 있기만 하면 맞는 조건이다.
MotionWarpCondition Always() noexcept {
    return MotionWarpCondition();
}

// "Ledge" 구간 하나를 재생한다. 규칙은 door까지의 거리를 잰다.
struct RuleScene : WarpScene {
    explicit RuleScene(std::initializer_list<WindowSpec> windows = {{"Ledge"}}) noexcept {
        ready = ready && Apply(Attack, Travel(Forward, windows)) && SetTarget("Ledge", Ledge);
        door = ready ? AddMarker(Vec3d()) : ObjectHandle{};
        handle = ready ? Play(Attack) : Handle{};
        ready = ready && !door.IsNull() && !handle.IsNull();
    }

    bool AddRule(Effect effect, std::initializer_list<MotionWarpCondition> conditions,
                 StringView name = "Ledge") noexcept {
        bool isAdded = false;
        return Warping([&](MotionWarpingComponent& c) noexcept {
                   isAdded = c.AddTargetRule(N(name), effect,
                                             Span<const MotionWarpCondition>(conditions.begin(),
                                                                             conditions.size()))
                                 .IsOk();
               }) &&
               isAdded;
    }

    bool Follow(StringView name, ObjectHandle component) noexcept {
        bool isSet = false;
        return Warping([&](MotionWarpingComponent& c) noexcept {
                   isSet = c.SetTargetComponent(N(name), WeakObjectRef<SceneComponent>(component))
                               .IsOk();
               }) &&
               isSet;
    }

    bool IsFollowing(StringView name) noexcept {
        bool isFollowing = false;
        CHECK(Warping([&](MotionWarpingComponent& c) noexcept {
            const MotionWarpTarget* const target = c.FindTarget(N(name));
            isFollowing = target != nullptr && target->follows;
        }));
        return isFollowing;
    }

    bool JumpTo(float seconds) noexcept {
        return With([&](SkeletalMeshComponent& c) noexcept {
            return c.SetAnimationCompositionPosition(handle, seconds, false).IsOk();
        });
    }

    // 처음부터 다시 지난다.
    bool Rewind() noexcept {
        return JumpTo(0.0f);
    }

    // 지나는 구간 하나의 단계다. 하나가 아니면 Waiting이다.
    MotionWarpWindowPhase Phase() noexcept {
        Array<MotionWarpWindowInfo> windows(fixture.allocator);
        CHECK(Warping([&](MotionWarpingComponent& c) noexcept {
            CHECK(c.CopyActiveWindows(windows).IsOk());
        }));
        return windows.Size() == 1 ? windows[0].phase : MotionWarpWindowPhase::Waiting;
    }

    ObjectHandle door;
    Handle handle;
};

// 상대가 멀어지면 그때 읽은 자리에 고정한다. 자리가 튄 것으로 보지 않으므로, 상대가 거기 멈춘 것과
// 비트까지 같게 움직인다. 목표를 다시 주면 다시 따라간다.
TEST(MotionWarpingRules_StopFollowing) {
    const Vec3d away(500.0, 60.0, 30.0);
    RuleScene ruled;
    RuleScene plain;
    REQUIRE(ruled.ready && plain.ready);
    const ObjectHandle opponent = ruled.AddMarker(Ledge);
    const ObjectHandle control = plain.AddMarker(Ledge);
    MotionWarpCondition far;
    far.value = Limit;
    REQUIRE(ruled.Follow("Ledge", opponent) && plain.Follow("Ledge", control) &&
            ruled.AddRule(Effect::StopFollowing, {far}));
    ruled.Run(StepsToMiddle);
    plain.Run(StepsToMiddle);
    CHECK(ruled.IsFollowing("Ledge") && ruled.Location() == plain.Location());

    REQUIRE(ruled.Place(opponent, away) && plain.Place(control, away));
    ruled.Run(1);
    plain.Run(1);
    CHECK(!ruled.IsFollowing("Ledge") && ruled.Location() == plain.Location());

    REQUIRE(ruled.Place(opponent, Vec3d(0.0, 900.0, 0.0)));
    ruled.Run(1);
    plain.Run(1);
    CHECK(ruled.Location() == plain.Location() && IsNear(ruled.Location(), away));
    CHECK(ruled.notices.EndsWith(MotionWarpWindowEnd::Reached) && ruled.notices.Count('B') == 1);

    // 목표를 다시 줘도 규칙은 남는다.
    const Vec3d next = away + Ledge;
    REQUIRE(ruled.Place(opponent, next) && ruled.Follow("Ledge", opponent) && ruled.Rewind());
    ruled.Run(StepsToEnd - 1);
    REQUIRE(ruled.IsFollowing("Ledge") && ruled.Place(opponent, next + Vec3d(0.0, 5.0, 0.0)));
    ruled.Run(1);
    CHECK(IsNear(ruled.Location(), next + Vec3d(0.0, 5.0, 0.0)));
    REQUIRE(ruled.Place(opponent, next + TooFar) && ruled.Rewind());
    ruled.Run(StepsToEnd);
    CHECK(!ruled.IsFollowing("Ledge") && IsNear(ruled.Location(), next + TooFar));
}

// 다른 컴포넌트를 재는 규칙이라도 목표의 자리에 고정한다.
TEST(MotionWarpingRules_StopFollowingByComponent) {
    RuleScene scene;
    REQUIRE(scene.ready);
    const ObjectHandle opponent = scene.AddMarker(Ledge);
    REQUIRE(scene.Follow("Ledge", opponent) &&
            scene.AddRule(Effect::StopFollowing, {FarFrom(scene.door)}));
    scene.Run(StepsToMiddle);
    REQUIRE(scene.Place(scene.door, TooFar));
    scene.Run(1);
    REQUIRE(scene.Place(opponent, Vec3d()));
    scene.Run(1);
    CHECK(!scene.IsFollowing("Ledge") && IsNear(scene.Location(), Ledge));
}

// 끈 구간은 게임이 목표를 매 프레임 다시 줘도 벗어날 때까지 꺼져 있다. 목표와 규칙은 남아 다음에
// 지날 때 다시 본다.
TEST(MotionWarpingRules_DisableWindow) {
    RuleScene scene;
    REQUIRE(scene.ready && scene.AddRule(Effect::DisableWindow, {FarFrom(scene.door)}));
    CHECK(scene.Warping([&](MotionWarpingComponent& c) noexcept {
        REQUIRE(c.beforeUpdate.TryAddLambda([&](WeakObjectRef<MotionWarpingComponent>) noexcept {
            CHECK(c.SetTargetTransform(scene.N("Ledge"), Ledge, Rotator<double>()).IsOk());
        }));
    }));
    scene.Run(StepsToMiddle);
    CHECK(scene.notices.Is("UBU"));
    const Vec3d before = scene.Location();
    REQUIRE(scene.Place(scene.door, TooFar));
    scene.Run(1);
    CHECK(scene.notices.Is("UBUUE") && scene.notices.EndsWith(MotionWarpWindowEnd::Disabled) &&
          IsNear(scene.Location(), before + Step));
    CHECK(scene.Phase() == MotionWarpWindowPhase::Disabled);

    // 다시 가까워져도 이 구간은 그대로 꺼져 있다.
    REQUIRE(scene.Place(scene.door, Vec3d()));
    CHECK(scene.Warping([&](MotionWarpingComponent& c) noexcept {
        CHECK(!c.IsInWindow(scene.N("Ledge")) && c.FindTarget(scene.N("Ledge")) != nullptr);
        CHECK(c.SetTargetTransform(scene.N("Ledge"), Ledge, Rotator<double>()).IsOk());
    }));
    scene.Run(1);
    CHECK(scene.notices.Is("UBUUE") && IsNear(scene.Location(), before + Step * 2.0));

    REQUIRE(scene.Rewind());
    scene.Run(StepsToEnd);
    CHECK(IsNear(scene.Location(), Ledge) && scene.notices.Count('B') == 2 &&
          scene.notices.EndsWith(MotionWarpWindowEnd::Reached));

    // 들어설 때 이미 맞으면 시작도 끝도 알리지 않는다.
    REQUIRE(scene.Place(scene.door, TooFar) && scene.Rewind());
    scene.Run(StepsToEnd);
    CHECK(IsNear(scene.Location(), Ledge + Step * StepsToEnd) && scene.notices.Count('B') == 2 &&
          scene.notices.Count('E') == 2);
}

// 따라갈 컴포넌트가 없는 목표는 고정할 것이 없다. 자리가 튀면 규칙이 없을 때처럼 다시 맞추기
// 시작한다.
TEST(MotionWarpingRules_StopFollowingNothing) {
    struct Path {
        Vec3d locations[StepsToEnd];
        double yaws[StepsToEnd] = {};
    };
    const auto run = [](bool isRuled, Path& out) noexcept {
        WarpScene scene;
        REQUIRE(scene.ready);
        MutableComposition made = scene.Travel(Forward, {{"Ledge"}});
        REQUIRE(made);
        made->events[0].settings.Get<MotionWarpEventSettings>()->rotationPace.endRatio = 0.5f;
        REQUIRE(scene.Apply(Attack, Move(made)));
        MotionWarpTarget target;
        target.name = scene.N("Ledge");
        target.location = Ledge;
        target.rotation = Rotator<double>(0.0, 40.0, 0.0);
        target.follows = isRuled;
        const MotionWarpCondition always = Always();
        CHECK(scene.Warping([&](MotionWarpingComponent& c) noexcept {
            CHECK(!isRuled || c.AddTargetRule(target.name, Effect::StopFollowing,
                                              Span<const MotionWarpCondition>(&always, 1))
                                  .IsOk());
            REQUIRE(
                c.beforeUpdate.TryAddLambda([&](WeakObjectRef<MotionWarpingComponent>) noexcept {
                    target.location.y += 100.0;
                    CHECK(c.SetTarget(target).IsOk());
                }));
        }));
        REQUIRE(!scene.Play(Attack).IsNull());
        for (int index = 0; index < StepsToEnd; ++index) {
            scene.Run(1);
            out.locations[index] = scene.Location();
            out.yaws[index] = scene.Yaw();
        }
    };
    Path ruled;
    Path plain;
    run(true, ruled);
    run(false, plain);
    for (int index = 0; index < StepsToEnd; ++index) {
        CHECK(ruled.locations[index] == plain.locations[index] &&
              ruled.yaws[index] == plain.yaws[index]);
    }
}

// 재생의 자리를 옮겨 같은 구간에 다시 들어서면 새로 들어서는 것이다. 끄는 규칙은 시작을 알리지
// 않은 채로 끄고, margin은 쓰지 않는다.
TEST(MotionWarpingRules_JumpIntoSameWindow) {
    constexpr float BeforeWindow = 0.2f;
    RuleScene off;
    REQUIRE(off.ready && off.AddRule(Effect::DisableWindow, {FarFrom(off.door)}));
    off.Run(StepsToMiddle);
    const Vec3d before = off.Location();
    REQUIRE(off.Place(off.door, TooFar) && off.JumpTo(BeforeWindow));
    off.Run(1);
    CHECK(off.notices.Is("UBUUE") && off.notices.EndsWith(MotionWarpWindowEnd::Left) &&
          off.Phase() == MotionWarpWindowPhase::Disabled && IsNear(off.Location(), before + Step));
    off.Run(StepsToEnd);
    CHECK(off.notices.Count('B') == 1 && off.notices.Count('E') == 1);

    RuleScene held;
    REQUIRE(held.ready && held.AddRule(Effect::Hold, {FarFrom(held.door, 20.0)}));
    held.Run(StepsToMiddle - 1);
    REQUIRE(held.Place(held.door, held.Location() + Vec3d(Limit + 5.0, 0.0, 0.0)));
    held.Run(1);
    CHECK(held.Phase() == MotionWarpWindowPhase::Paused);
    REQUIRE(held.Place(held.door, held.Location() + Vec3d(Limit - 10.0, 0.0, 0.0)) &&
            held.JumpTo(BeforeWindow));
    held.Run(1);
    CHECK(held.Phase() == MotionWarpWindowPhase::Active && held.notices.Count('B') == 2);
}

// 섹션을 반복하는 재생은 한 진행에서 구간을 마치고 다시 들어선다. 맞는 동안은 다시 들어설 때도
// 끄고, 풀리면 다음 바퀴부터 맞춘다.
TEST(MotionWarpingRules_DisableWindowInLoop) {
    constexpr float SectionEnd = 1.0f;
    constexpr int StepsToLast = 7;
    RuleScene scene({{"Ledge", 0.0f, SectionEnd}});
    REQUIRE(scene.ready && scene.AddRule(Effect::DisableWindow, {FarFrom(scene.door)}) &&
            scene.With([&](SkeletalMeshComponent& c) noexcept {
                return c
                    .SetNextAnimationCompositionSection(scene.handle, scene.N("A"), scene.N("A"))
                    .IsOk();
            }));
    scene.Run(StepsToLast);
    CHECK(scene.notices.Count('B') == 1 && scene.notices.Count('E') == 0);
    Vec3d expected = scene.Location() + Step * 2.0;
    REQUIRE(scene.Place(scene.door, TooFar * 10.0));
    scene.Run(1, StepSeconds * 2.0);
    CHECK(scene.notices.Count('B') == 1 && scene.notices.Count('E') == 1 &&
          scene.notices.EndsWith(MotionWarpWindowEnd::Disabled) &&
          scene.Phase() == MotionWarpWindowPhase::Disabled && IsNear(scene.Location(), expected));

    // 한 바퀴 돌아 다시 들어설 때도 맞는다.
    expected = expected + Step * 8.0;
    scene.Run(1, SectionEnd);
    CHECK(scene.notices.Count('B') == 1 && scene.notices.Count('E') == 1 &&
          scene.Phase() == MotionWarpWindowPhase::Disabled && IsNear(scene.Location(), expected));

    REQUIRE(scene.Place(scene.door, scene.Location()));
    scene.Run(1, SectionEnd);
    CHECK(scene.notices.Count('B') == 2 && scene.Phase() == MotionWarpWindowPhase::Active);
    scene.Run(StepsToLast);
    CHECK(scene.notices.Count('E') == 2 && scene.notices.EndsWith(MotionWarpWindowEnd::Reached) &&
          IsNear(scene.Location(), Ledge));
}

// 구간을 한 프레임에 지나도 끈다.
TEST(MotionWarpingRules_DisableWindowInOneFrame) {
    RuleScene scene;
    REQUIRE(scene.ready && scene.AddRule(Effect::DisableWindow, {Always()}));
    scene.Run(1, WindowEnd);
    CHECK(scene.notices.Is("U") && IsNear(scene.Location(), Vec3d(Speed * WindowEnd, 0.0, 0.0)));
}

// 맞는 동안 목표의 mode와 규칙 가운데 더 멈추는 쪽으로 움직인다. 목표의 mode는 그대로다.
TEST(MotionWarpingRules_Pauses) {
    using Mode = MotionWarpTargetMode;
    struct Case {
        Mode mode;
        Effect effect;
        // 규칙이 맞는 동안 움직이는지다.
        bool moves;
    };

    const Case cases[] = {{Mode::Warp, Effect::KeepAnimation, true},
                          {Mode::Warp, Effect::Hold, false},
                          {Mode::KeepAnimation, Effect::KeepAnimation, true},
                          {Mode::KeepAnimation, Effect::Hold, false},
                          {Mode::Hold, Effect::KeepAnimation, false},
                          {Mode::Hold, Effect::Hold, false}};
    for (const Case& test : cases) {
        RuleScene scene;
        REQUIRE(scene.ready && scene.AddRule(test.effect, {FarFrom(scene.door)}));
        CHECK(scene.Warping([&](MotionWarpingComponent& c) noexcept {
            MotionWarpTarget target;
            target.name = scene.N("Ledge");
            target.location = Ledge;
            target.mode = test.mode;
            CHECK(c.SetTarget(target).IsOk());
        }));
        scene.Run(StepsToMiddle);
        const Vec3d before = scene.Location();
        REQUIRE(scene.Place(scene.door, TooFar));
        scene.Run(1);
        CHECK(IsNear(scene.Location(), test.moves ? before + Step : before) &&
              scene.Phase() == MotionWarpWindowPhase::Paused);
        CHECK(scene.Warping([&](MotionWarpingComponent& c) noexcept {
            REQUIRE(c.FindTarget(scene.N("Ledge")) != nullptr);
            CHECK(c.FindTarget(scene.N("Ledge"))->mode == test.mode);
        }));

        // 풀리면 목표의 mode대로 움직인다.
        const Vec3d paused = scene.Location();
        REQUIRE(scene.Place(scene.door, Vec3d()));
        scene.Run(1);
        const Vec3d expected = test.mode == Mode::Warp            ? Ledge
                               : test.mode == Mode::KeepAnimation ? paused + Step
                                                                  : paused;
        CHECK(IsNear(scene.Location(), expected));
        CHECK(scene.notices.EndsWith(MotionWarpWindowEnd::Reached));
    }

    // 두 규칙이 함께 맞으면 Hold다. 더한 차례는 상관없다.
    for (const bool holdsFirst : {false, true}) {
        RuleScene scene;
        const Effect first = holdsFirst ? Effect::Hold : Effect::KeepAnimation;
        const Effect second = holdsFirst ? Effect::KeepAnimation : Effect::Hold;
        REQUIRE(scene.ready && scene.AddRule(first, {FarFrom(scene.door)}) &&
                scene.AddRule(second, {FarFrom(scene.door)}));
        scene.Run(StepsToMiddle);
        const Vec3d before = scene.Location();
        REQUIRE(scene.Place(scene.door, TooFar));
        scene.Run(1);
        CHECK(IsNear(scene.Location(), before));
    }
}

// 문턱에서 떨리는 값이라도 margin 안이면 계속 멈춘다. 구간에 새로 들어설 때는 margin을 쓰지 않는다.
TEST(MotionWarpingRules_Margin) {
    constexpr double Margin = 20.0;
    for (const double margin : {0.0, Margin}) {
        RuleScene scene;
        REQUIRE(scene.ready && scene.AddRule(Effect::Hold, {FarFrom(scene.door, margin)}));
        scene.Run(StepsToMiddle - 1);
        const Vec3d held = scene.Location();
        const auto placeAt = [&](double distance) noexcept {
            return scene.Place(scene.door, scene.Location() + Vec3d(distance, 0.0, 0.0));
        };
        REQUIRE(placeAt(Limit + 5.0));
        scene.Run(1);
        CHECK(IsNear(scene.Location(), held));
        REQUIRE(placeAt(Limit - 10.0));
        scene.Run(1);
        CHECK(IsNear(scene.Location(), held) == (margin > 0.0));
        if (margin == 0.0) {
            continue;
        }

        REQUIRE(placeAt(Limit - Margin));
        scene.Run(1);
        CHECK(IsNear(scene.Location(), Ledge));

        // 멈춘 채로 구간을 마치고, 문턱 바로 안에서 다시 들어선다.
        REQUIRE(scene.Rewind());
        scene.Run(StepsToEnd - 1);
        REQUIRE(placeAt(Limit + 5.0));
        scene.Run(1);
        REQUIRE(scene.Rewind());
        scene.Run(2);
        REQUIRE(placeAt(Limit - 10.0));
        scene.Run(1);
        CHECK(scene.Phase() == MotionWarpWindowPhase::Active);
    }
}

// 한 규칙의 조건은 모두 맞아야 하고, 규칙끼리는 저마다 적용한다. 지운 규칙은 보지 않는다.
TEST(MotionWarpingRules_AllConditionsAnyRule) {
    // door는 바로 앞에 있으므로 각은 맞지 않는다.
    const auto behind = [](ObjectHandle door) noexcept {
        MotionWarpCondition condition = FarFrom(door);
        condition.measure = MotionWarpMeasure::Angle;
        condition.value = 90.0;
        return condition;
    };
    enum class Rules {
        Together,
        Apart,
        Removed
    };
    for (const Rules rules : {Rules::Together, Rules::Apart, Rules::Removed}) {
        RuleScene scene;
        REQUIRE(scene.ready && scene.Place(scene.door, TooFar));
        const MotionWarpCondition far = FarFrom(scene.door);
        if (rules == Rules::Together) {
            REQUIRE(scene.AddRule(Effect::DisableWindow, {far, behind(scene.door)}));
        } else {
            REQUIRE(scene.AddRule(Effect::DisableWindow, {behind(scene.door)}) &&
                    scene.AddRule(Effect::DisableWindow, {far}) &&
                    scene.AddRule(Effect::DisableWindow, {far}));
        }

        if (rules == Rules::Removed) {
            CHECK(scene.Warping([&](MotionWarpingComponent& c) noexcept {
                c.RemoveTargetRules(scene.N("Door"));
                c.RemoveTargetRules(scene.N("Ledge"));
                c.RemoveTargetRules(scene.N("Ledge"));
            }));
        }

        scene.Run(StepsToEnd);
        CHECK(IsNear(scene.Location(), rules == Rules::Apart ? Step * StepsToEnd : Ledge));
    }
}

// 지나는 구간의 목표만 본다. 같은 목표를 쓰는 다음 구간은 그때 다시 본다.
TEST(MotionWarpingRules_OnlyPassingWindows) {
    RuleScene outside;
    REQUIRE(outside.ready);
    const ObjectHandle opponent = outside.AddMarker(Ledge);
    REQUIRE(outside.Follow("Ledge", opponent) && outside.Follow("Door", opponent) &&
            outside.AddRule(Effect::StopFollowing, {Always()}) &&
            outside.AddRule(Effect::StopFollowing, {Always()}, "Door"));
    outside.Run(2);
    CHECK(outside.IsFollowing("Ledge"));
    outside.Run(1);
    CHECK(!outside.IsFollowing("Ledge") && outside.IsFollowing("Door"));

    constexpr float Middle = 0.5f;
    constexpr float LastEnd = 1.0f;
    RuleScene two({{"Ledge", WindowStart, Middle}, {"Ledge", Middle, LastEnd}});
    REQUIRE(two.ready && two.AddRule(Effect::DisableWindow, {FarFrom(two.door)}) &&
            two.Place(two.door, TooFar));
    two.Run(StepsToMiddle);
    CHECK(IsNear(two.Location(), Step * StepsToMiddle) && two.notices.Count('B') == 0);
    REQUIRE(two.Place(two.door, Vec3d()));
    two.Run(StepsToMiddle);
    CHECK(IsNear(two.Location(), Ledge) && two.notices.Count('B') == 1);
}

// 모두 섞는 방식이면 전체를 대신한 재생의 구간만 본다.
TEST(MotionWarpingRules_ReplacedPlayback) {
    WarpScene scene;
    scene.SetMode(Mode::Everything);
    REQUIRE(scene.ready && scene.PlayMovingClip() &&
            scene.Apply(Attack, scene.Travel(Forward, {{"Door", WindowStart, 1.5f}})) &&
            scene.Apply(Wave, scene.Travel(Forward, {{"Ledge"}}, "Face", "Mouth")));
    const ObjectHandle opponent = scene.AddMarker(Ledge);
    CHECK(scene.Warping([&](MotionWarpingComponent& c) noexcept {
        for (const StringView name : {StringView("Door"), StringView("Ledge")}) {
            CHECK(c.SetTargetComponent(scene.N(name), WeakObjectRef<SceneComponent>(opponent))
                      .IsOk());
        }
    }));
    REQUIRE(!scene.Play(Attack).IsNull() && !scene.Play(Wave).IsNull());
    scene.Run(2);
    const MotionWarpCondition always = Always();
    CHECK(scene.Warping([&](MotionWarpingComponent& c) noexcept {
        for (const StringView name : {StringView("Door"), StringView("Ledge")}) {
            CHECK(c.AddTargetRule(scene.N(name), Effect::StopFollowing,
                                  Span<const MotionWarpCondition>(&always, 1))
                      .IsOk());
        }
    }));
    scene.Run(1);
    CHECK(scene.Warping([&](MotionWarpingComponent& c) noexcept {
        CHECK(c.FindTarget(scene.N("Door"))->follows && !c.FindTarget(scene.N("Ledge"))->follows);
    }));
}

// beforeUpdate에서 더한 규칙은 이번 진행부터, 지운 규칙은 이번 진행부터 보지 않는다.
TEST(MotionWarpingRules_ChangedBeforeUpdate) {
    for (const bool adds : {true, false}) {
        RuleScene scene;
        REQUIRE(scene.ready && (adds || scene.AddRule(Effect::DisableWindow, {Always()})));
        CHECK(scene.Warping([&](MotionWarpingComponent& c) noexcept {
            REQUIRE(
                c.beforeUpdate.TryAddLambda([&](WeakObjectRef<MotionWarpingComponent>) noexcept {
                    if (adds) {
                        CHECK(scene.AddRule(Effect::DisableWindow, {Always()}));
                    } else {
                        c.RemoveTargetRules(scene.N("Ledge"));
                    }
                }));
        }));
        scene.Run(StepsToEnd);
        CHECK(IsNear(scene.Location(), adds ? Step * StepsToEnd : Ledge) &&
              scene.notices.Count('B') == (adds ? 0u : 1u));
    }
}

// 재던 컴포넌트가 사라지면 맞지 않은 것이다. 편집기가 다시 만들면 새것을 잰다.
TEST(MotionWarpingRules_ComponentGoneAndRegenerated) {
    RuleScene gone;
    REQUIRE(gone.ready && gone.Place(gone.door, TooFar) &&
            gone.AddRule(Effect::Hold, {FarFrom(gone.door)}));
    gone.Run(StepsToMiddle);
    CHECK(IsNear(gone.Location(), Step * 2.0));
    REQUIRE(gone.Current().DestroyComponent(gone.door));
    gone.Run(StepsToEnd - StepsToMiddle);
    CHECK(IsNear(gone.Location(), Ledge));

    RuleScene remade;
    REQUIRE(remade.ready && remade.AddRule(Effect::Hold, {FarFrom(remade.door)}));
    struct Remap {
        ObjectHandle before;
        ObjectHandle after;
    } remap{remade.door, remade.AddMarker(TooFar)};
    const auto newHandle = [](void* user, ObjectHandle old) noexcept {
        const Remap& own = *static_cast<const Remap*>(user);
        return old == own.before ? own.after : old;
    };
    REQUIRE(!remap.after.IsNull() && remade.Current().RemapRegeneratedHandles(newHandle, &remap));
    remade.Run(StepsToEnd);
    CHECK(IsNear(remade.Location(), Step * 2.0));
}

// 오류면 규칙이 남지 않는다. 목표를 없애면 규칙도 없어진다.
TEST(MotionWarpingRules_Errors) {
    WarpScene scene;
    REQUIRE(scene.ready);
    const ObjectHandle marker = scene.AddMarker(Vec3d());
    const ObjectHandle removed = scene.AddMarker(Vec3d());
    REQUIRE(!marker.IsNull() && scene.Current().DestroyComponent(removed));
    scene.Run(1);
    CHECK(scene.Warping([&](MotionWarpingComponent& c) noexcept {
        const Name ledge = scene.N("Ledge");
        const auto add = [&](Name name, const MotionWarpCondition& condition) noexcept {
            return c.AddTargetRule(name, Effect::Hold,
                                   Span<const MotionWarpCondition>(&condition, 1));
        };
        CHECK(add(Name{}, Always()).Error() == ErrorCode::InvalidArgument);
        CHECK(c.AddTargetRule(ledge, Effect::Hold, {}).Error() == ErrorCode::InvalidArgument);
        MotionWarpCondition bad;
        bad.value = NAN;
        CHECK(add(ledge, bad).Error() == ErrorCode::InvalidArgument);
        bad = Always();
        bad.margin = 1.0;
        CHECK(add(ledge, bad).Error() == ErrorCode::InvalidArgument);
        CHECK(add(ledge, FarFrom({})).Error() == ErrorCode::InvalidArgument);
        CHECK(add(ledge, FarFrom(removed)).Error() == ErrorCode::InvalidArgument);
        bad = FarFrom(marker);
        bad.measuresComponent = false;
        CHECK(add(ledge, bad).Error() == ErrorCode::InvalidArgument);
        // 하나라도 틀리면 더하지 않는다.
        const MotionWarpCondition mixed[] = {FarFrom(marker), bad};
        CHECK(c.AddTargetRule(ledge, Effect::Hold, mixed).Error() == ErrorCode::InvalidArgument);
        CHECK(c.RemoveTarget(ledge).Error() == ErrorCode::NotFound);

        // 목표보다 먼저 더할 수 있고, 규칙만 있어도 없앨 수 있다.
        REQUIRE(add(ledge, FarFrom(marker)));
        CHECK(c.RemoveTarget(ledge).IsOk() && c.RemoveTarget(ledge).Error() == ErrorCode::NotFound);
        REQUIRE(add(ledge, FarFrom(marker)));
        c.RemoveAllTargets();
        CHECK(c.RemoveTarget(ledge).Error() == ErrorCode::NotFound);
        REQUIRE(add(ledge, FarFrom(marker)) &&
                c.SetTargetTransform(ledge, Ledge, Rotator<double>()));
        c.RemoveTargetRules(ledge);
        CHECK(c.FindTarget(ledge) != nullptr && c.RemoveTarget(ledge).IsOk());
    }));
}

// 규칙을 더할 때 할당이 어디서 실패해도 규칙이 온전히 들어가거나 아예 없다.
TEST(MotionWarpingRules_AllocationFailure) {
    WarpScene scene;
    REQUIRE(scene.ready);
    NFailAllocator& allocator = scene.fixture.worldAllocator;
    uint32 failures = 0;
    bool isFailing = true;
    for (uint64 attempt = 1; isFailing; ++attempt) {
        const ObjectHandle warping = scene.AddWarping(scene.runner.actor);
        REQUIRE(!warping.IsNull());
        CHECK(scene.Warping(warping, [&](MotionWarpingComponent& c) noexcept {
            const Name ledge = scene.N("Ledge");
            const MotionWarpCondition always = Always();
            const Span<const MotionWarpCondition> conditions(&always, 1);
            allocator.FailOnAttempt(attempt);
            const auto added = c.AddTargetRule(ledge, Effect::Hold, conditions);
            isFailing = allocator.Attempts() >= attempt;
            allocator.DisableFailure();
            if (!added) {
                ++failures;
                CHECK(added.Error() == ErrorCode::OutOfMemory &&
                      c.RemoveTarget(ledge).Error() == ErrorCode::NotFound);
                CHECK(c.AddTargetRule(ledge, Effect::Hold, conditions).IsOk());
            }

            CHECK(c.RemoveTarget(ledge).IsOk());
        }));
        REQUIRE(scene.Current().DestroyComponent(warping));
        scene.Run(1);
    }

    CHECK(failures > 0);
}

// 캐릭터의 자리는 캡슐의 가운데라, 바닥의 목표도 캡슐의 절반만큼 높이가 다르다. 각은 돌아 있는
// 메시가 아니라 Actor의 앞에서 잰다.
TEST(MotionWarpingRules_CharacterAndFloorTarget) {
    const auto condition = [](MotionWarpMeasure measure, double value) noexcept {
        MotionWarpCondition made;
        made.measure = measure;
        made.value = value;
        return made;
    };
    struct Case {
        MotionWarpCondition condition;
        bool isMet;
    };

    const Case cases[] = {
        {condition(MotionWarpMeasure::Height, Character::DefaultCapsuleHalfHeight - 10.0), true},
        {condition(MotionWarpMeasure::HorizontalDistance, 400.0), false},
        {condition(MotionWarpMeasure::HorizontalAngle, 45.0), false}};
    for (const Case& test : cases) {
        WarpCharacterScene scene(true);
        WarpCharacter character;
        REQUIRE(scene.isReady && !scene.fixture.Floor().IsNull() &&
                scene.Add(character, Vec3d(), true));
        scene.fixture.Frames(2);
        const Vec3d goal(170.0, 60.0, 0.0);
        REQUIRE(scene.SetTarget(character, goal, 0.0));
        CHECK(scene.Warping(character, [&](MotionWarpingComponent& c) noexcept {
            CHECK(scene.notices.Attach(c));
            CHECK(c.AddTargetRule(scene.N("Goal"), Effect::DisableWindow,
                                  Span<const MotionWarpCondition>(&test.condition, 1))
                      .IsOk());
        }));
        REQUIRE(scene.Play(character, [](MotionWarpEventSettings&) noexcept {}));
        scene.fixture.Frames(FramesPastEnd);
        CHECK(scene.notices.Count('B') == (test.isMet ? 0u : 1u));
        const Vec3d reached = scene.Location(character);
        const bool isThere = movement::Near(reached.x, goal.x, CharacterTolerance) &&
                             movement::Near(reached.y, goal.y, CharacterTolerance);
        CHECK(isThere != test.isMet);
    }
}

} // namespace motion_warping_rule_tests_file
} // namespace rocks::test
