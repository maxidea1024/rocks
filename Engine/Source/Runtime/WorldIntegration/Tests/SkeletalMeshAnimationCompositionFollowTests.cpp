#include "RootMotionRig.h"

#include <World/Movement/MovementComponent.generated.h>
#include <World/Movement/MovementComponent.h>

#include <Base/InitializerList.h>

// 메시의 재생이 다른 메시의 재생을 따르는 규칙과 Tick 순서의 시험이다(Docs/Design/
// AnimationComposition 6.12절). 구간을 지나가는 계산은 CompositionPlayerFollow 시험이 본다.
namespace rocks::test {
namespace skeletal_mesh_composition_follow_tests_file {

using namespace root_motion_fixture;

// 이진수로 딱 떨어지는 프레임 길이다.
constexpr double Step = 0.125;
constexpr float StepSeconds = 0.125f;

// 캐릭터 이동처럼 자기 Tick에서 메시의 시간을 진행한다.
class DrivingMovement final : public MovementComponent {
    ROCKS_NATIVE_TYPE(DrivingMovement, MovementComponent, 0x3fd07c5b91e84a26ull,
                      0x94c1a8e36f0d275bull)

public:
    explicit DrivingMovement(Allocator& allocator) noexcept : MovementComponent(allocator) {
    }

    // 마지막 Tick에서 가져간 X 움직임이다. 없으면 -1이다.
    float moved = -1.0f;

protected:
    void OnTick(const TickContext& context) noexcept override {
        MovementComponent::OnTick(context);
        moved = -1.0f;
        (void)GetWorld().With<SkeletalMeshComponent>(
            UpdatedComponent(), [&](SkeletalMeshComponent& mesh) noexcept {
                if (const auto motion = mesh.AdvanceRootMotion(context.deltaSeconds)) {
                    moved = motion->translation.x;
                }
            });
    }
};

// component가 follower의 메시다. leader의 메시를 나중에 만들어, 간선이 없으면 follower가 먼저
// Tick한다.
struct FollowRig : MoverRig {
    // mesh를 잠깐 component로 두고 body를 부른다.
    template <class Body>
    auto On(ObjectHandle mesh, Body&& body) noexcept {
        const ObjectHandle kept = component;
        component = mesh;
        auto result = body();
        component = kept;
        return result;
    }

    FollowRig() noexcept : leaderRecorder(fixture.allocator) {
        auto registered = RegisterNativeClass<DrivingMovement>(fixture.types);
        if (!ready || !registered) {
            ready = false;
            return;
        }

        movementToken = registered.Value();
        hasMovementToken = true;
        leader = fixture.AddMesh();
        ready = !leader.IsNull() && On(leader, [&]() noexcept {
            return SetMesh(HeroAsset) && ApplyMesh(HeroAsset) &&
                   With(
                       [&](SkeletalMeshComponent& c) noexcept { return leaderRecorder.Attach(c); });
        }) && fixture.world->BeginPlay().IsOk();
    }

    ~FollowRig() {
        // 기록기와 타입이 World보다 먼저 사라지지 않게 한다.
        fixture.world.Reset();
        if (hasMovementToken) {
            CHECK(fixture.types.Unregister(movementToken).IsOk());
        }
    }

    // 두 메시에서 컴포지션을 재생한다.
    bool PlayBoth(const MutableComposition& leaderData,
                  const MutableComposition& followerData) noexcept {
        attack = On(leader,
                    [&]() noexcept { return Apply(Attack, leaderData) ? Play(Attack) : Handle{}; });
        hit = Apply(Wave, followerData) ? Play(Wave) : Handle{};
        return !attack.IsNull() && !hit.IsNull();
    }

    ErrorCode Follow(ObjectHandle mesh, Handle handle, ObjectHandle leaderMesh,
                     Handle leaderHandle) noexcept {
        return On(mesh, [&]() noexcept {
            ErrorCode error = ErrorCode::OutOfMemory;
            (void)With([&](SkeletalMeshComponent& c) noexcept {
                error = ErrorOf(c.FollowAnimationComposition(handle, leaderMesh, leaderHandle));
                return true;
            });
            return error;
        });
    }

    bool FollowLeader() noexcept {
        return Follow(component, hit, leader, attack) == ErrorCode::None;
    }

    Optional<AnimationCompositionStatus> LeaderStatus() noexcept {
        return On(leader, [&]() noexcept { return Status(attack); });
    }

    bool IsTogether() noexcept {
        const auto first = LeaderStatus();
        const auto second = Status(hit);
        return first && second && first->section == second->section &&
               first->position == second->position && second->leader == attack;
    }

    template <class Body>
    bool WithLeader(Body&& body) noexcept {
        return On(leader, [&]() noexcept { return With(body); });
    }

    bool Frames(uint32 count) noexcept {
        for (uint32 index = 0; index < count; ++index) {
            if (!fixture.world->Tick(Step)) {
                return false;
            }
        }

        return true;
    }

    // after가 before를 기다리는 Timing 간선이 있는지다.
    bool Waits(ObjectHandle after, ObjectHandle before) noexcept {
        World& world = *fixture.world;
        if (!world.RemoveTickPrerequisite({after}, {before}, TickEdgeSource::Timing)) {
            return false;
        }

        CHECK(world.AddTickPrerequisite({after}, {before}, TickEdgeSource::Timing).IsOk());
        return true;
    }

    Recorder leaderRecorder;
    ObjectHandle leader;
    // leader와 follower의 재생이다.
    Handle attack;
    Handle hit;
    TypeRegistrationToken movementToken{};
    bool hasMovementToken = false;
};

// 먼저 만든 메시가 나중 메시를 따라도 같은 프레임에 같은 자리다. 풀면 간선도 없어진다.
TEST(SkeletalMeshCompositionFollow_SameFrame) {
    FollowRig rig;
    REQUIRE(rig.ready && rig.PlayBoth(rig.Make(), rig.Make()));
    REQUIRE(rig.Frames(2));
    REQUIRE(rig.WithLeader([&](SkeletalMeshComponent& c) noexcept {
        return c.SetAnimationCompositionPlayRate(rig.attack, 1.5f).IsOk();
    }));
    REQUIRE(rig.Frames(1) && !rig.IsTogether());
    // 부른 자리에서 바로 맞는다.
    REQUIRE(rig.FollowLeader() && rig.IsTogether());
    CHECK(rig.Waits(rig.component, rig.leader));
    for (uint32 frame = 0; frame < 6; ++frame) {
        REQUIRE(rig.Frames(1));
        CHECK(rig.IsTogether());
    }

    REQUIRE(rig.With([&](SkeletalMeshComponent& c) noexcept {
        return c.StopFollowingAnimationComposition(rig.hit).IsOk() &&
               c.StopFollowingAnimationComposition(rig.hit).IsOk();
    }));
    CHECK(!rig.Waits(rig.component, rig.leader) && rig.Status(rig.hit)->leader.IsNull() &&
          rig.Status(rig.hit)->playRate == 1.5f);
    REQUIRE(rig.With([&](SkeletalMeshComponent& c) noexcept {
        return c.SetAnimationCompositionPaused(rig.hit, true).IsOk();
    }));
    REQUIRE(rig.Frames(1));
    CHECK(!rig.IsTogether());
}

// leader가 pose를 계산한 뒤에 옮긴 것은 다음 프레임에 함께 보인다.
TEST(SkeletalMeshCompositionFollow_MovedAfterPose) {
    FollowRig rig;
    REQUIRE(rig.ready);
    const MutableComposition leaderData = rig.Make();
    REQUIRE(leaderData && rig.AddEvent(leaderData, "go", 0.3f, 0.0f, false) &&
            rig.PlayBoth(leaderData, rig.Make()) && rig.FollowLeader());
    SkeletalMeshComponent* target = nullptr;
    REQUIRE(rig.WithLeader([&](SkeletalMeshComponent& c) noexcept {
        target = &c;
        return c.clipEvent
            .TryAddLambda(
                [&](WeakObjectRef<SkeletalMeshComponent>, const SkeletalMeshClipEvent&) noexcept {
                    CHECK(target->JumpToAnimationCompositionSection(rig.attack, rig.N("B")).IsOk());
                })
            .IsOk();
    }));
    REQUIRE(rig.Frames(3));
    CHECK(rig.LeaderStatus()->position == 1.0f && rig.IsAt(rig.hit, "A", 3.0f * StepSeconds));
    REQUIRE(rig.Frames(1));
    CHECK(rig.IsTogether() && rig.IsAt(rig.hit, "B", 1.0f + StepSeconds));
    CHECK(rig.recorder.Has(Entered(rig.hit, rig.N("B"))));
}

// 혼자 멈췄던 follower는 그동안의 이벤트를 내지 않고 leader의 자리로 간다.
TEST(SkeletalMeshCompositionFollow_PausedFollower) {
    for (const bool pausesBoth : {false, true}) {
        FollowRig rig;
        REQUIRE(rig.ready);
        const MutableComposition data = rig.Make();
        REQUIRE(data && rig.AddEvent(data, "step", 0.3f, 0.0f, false) &&
                rig.PlayBoth(rig.Make(), data) && rig.FollowLeader() && rig.Frames(1));
        const auto pause = [&](bool value) noexcept {
            const auto set = [value](SkeletalMeshComponent& c) noexcept {
                c.SetPauseAnims(value);
                return true;
            };
            return rig.With(set) && (!pausesBoth || rig.WithLeader(set));
        };
        REQUIRE(pause(true) && rig.Frames(3));
        CHECK(rig.IsAt(rig.hit, "A", StepSeconds));
        REQUIRE(pause(false) && rig.Frames(2));
        CHECK(rig.IsTogether());
        // 함께 멈췄으면 놓친 것이 없다.
        CHECK(rig.recorder.Has(Fired(rig.hit, ClipEventPhase::Triggered, rig.N("step"))) ==
              pausesBoth);
    }
}

// leader의 컴포넌트가 사라지면 풀리고, 그 자리에서 스스로 간다.
TEST(SkeletalMeshCompositionFollow_LeaderDestroyed) {
    FollowRig rig;
    REQUIRE(rig.ready && rig.PlayBoth(rig.Make(), rig.Make()) && rig.FollowLeader() &&
            rig.Frames(2));
    REQUIRE(rig.fixture.world->DestroyComponent(rig.leader) && rig.Frames(2));
    const auto before = rig.Status(rig.hit);
    REQUIRE(before);
    CHECK(before->leader.IsNull() && before->position >= 2.0f * StepSeconds);
    REQUIRE(rig.Frames(1));
    CHECK(rig.IsAt(rig.hit, "A", before->position + StepSeconds));
}

// 같은 메시의 다른 그룹을 따르면 간선 없이 같은 프레임에 맞는다.
TEST(SkeletalMeshCompositionFollow_SameMesh) {
    FollowRig rig;
    REQUIRE(rig.ready && rig.PlayBoth(rig.Make(), rig.Make("Face")) &&
            rig.Apply(Attack, rig.Make()));
    const Handle body = rig.Play(Attack);
    REQUIRE(!body.IsNull());
    CHECK(rig.Follow(rig.component, rig.hit, rig.component, body) == ErrorCode::None);
    CHECK(!rig.Waits(rig.component, rig.component));
    REQUIRE(rig.With([&](SkeletalMeshComponent& c) noexcept {
        return c.SetAnimationCompositionPlayRate(body, 2.0f).IsOk();
    }));
    REQUIRE(rig.Frames(3));
    CHECK(rig.IsAt(body, "A", 0.75f) && rig.IsAt(rig.hit, "A", 0.75f));
}

TEST(SkeletalMeshCompositionFollow_Errors) {
    FollowRig rig;
    REQUIRE(rig.ready && rig.PlayBoth(rig.Make(), rig.Make("Face")) &&
            rig.Apply(Attack, rig.Make()));
    const Handle body = rig.Play(Attack);
    const ObjectHandle mesh = rig.component;
    REQUIRE(!body.IsNull() && rig.FollowLeader());

    // 끝난 재생, 다른 메시의 재생, 메시가 아닌 것이다.
    CHECK(rig.Follow(mesh, rig.hit, rig.leader, Handle::Create()) == ErrorCode::StaleHandle);
    CHECK(rig.Follow(mesh, Handle::Create(), rig.leader, rig.attack) == ErrorCode::StaleHandle);
    CHECK(rig.Follow(mesh, rig.hit, mesh, rig.attack) == ErrorCode::StaleHandle);
    CHECK(rig.Follow(mesh, rig.hit, ObjectHandle{}, rig.attack) == ErrorCode::StaleHandle);
    CHECK(rig.Follow(mesh, rig.hit, mesh, rig.hit) == ErrorCode::InvalidArgument);
    // 두 메시에 걸친 고리다: attack → body → hit → attack.
    CHECK(rig.Follow(rig.leader, rig.attack, mesh, rig.hit) == ErrorCode::CycleDetected);
    REQUIRE(rig.Follow(mesh, body, mesh, rig.hit) == ErrorCode::None);
    CHECK(rig.Follow(rig.leader, rig.attack, mesh, body) == ErrorCode::CycleDetected);
    // 실패해도 앞의 관계는 그대로다.
    CHECK(rig.Status(rig.hit)->leader == rig.attack && rig.LeaderStatus()->leader.IsNull());

    REQUIRE(rig.With([&](SkeletalMeshComponent& c) noexcept {
        return ErrorOf(c.JumpToAnimationCompositionSection(rig.hit, rig.N("B"))) ==
                   ErrorCode::Unsupported &&
               ErrorOf(c.SetAnimationCompositionPlayRate(rig.hit, 2.0f)) ==
                   ErrorCode::Unsupported &&
               ErrorOf(c.SetAnimationCompositionPaused(rig.hit, true)) == ErrorCode::Unsupported &&
               ErrorOf(c.StopFollowingAnimationComposition(Handle::Create())) ==
                   ErrorCode::StaleHandle;
    }));
    REQUIRE(rig.Frames(1) && rig.IsTogether());
    CHECK(rig.IsAt(body, "A", StepSeconds));

    // 끊긴 leader를 계속 따르지만, 새로 따를 수는 없다.
    REQUIRE(rig.WithLeader([&](SkeletalMeshComponent& c) noexcept {
        return c.StopAnimationComposition(rig.attack).IsOk();
    }));
    REQUIRE(rig.Frames(1));
    CHECK(rig.IsTogether());
    CHECK(rig.Follow(mesh, body, rig.leader, rig.attack) == ErrorCode::Unsupported);
    REQUIRE(rig.Frames(3));
    CHECK(rig.Status(rig.hit)->leader.IsNull() && !rig.Waits(mesh, rig.leader));
    CHECK(rig.Status(body)->leader == rig.hit);
}

// 이동 컴포넌트가 시간을 진행하는 Actor에서는 이동도 leader의 메시를 기다린다.
TEST(SkeletalMeshCompositionFollow_MovementWaits) {
    FollowRig rig;
    REQUIRE(rig.ready);
    ObjectHandle actor;
    REQUIRE(rig.With([&](SkeletalMeshComponent& c) noexcept {
        actor = c.GetOwner();
        return true;
    }));
    World& world = *rig.fixture.world;
    const auto movement = world.AddComponent<DrivingMovement>(actor);
    REQUIRE(movement);
    REQUIRE(world.With<DrivingMovement>(movement.Value(), [&](DrivingMovement& value) noexcept {
        CHECK(value.SetUpdatedComponent(rig.component).IsOk());
    }));
    rig.SetMode(Mode::AnimationCompositionsOnly);
    REQUIRE(rig.PlayBoth(rig.Make(), rig.Moving()) && rig.FollowLeader());
    CHECK(rig.Waits(movement.Value(), rig.leader) && rig.Waits(rig.component, rig.leader));
    for (uint32 frame = 0; frame < 6; ++frame) {
        REQUIRE(rig.Frames(1));
        CHECK(rig.IsTogether());
        REQUIRE(world.With<DrivingMovement>(movement.Value(), [&](DrivingMovement& value) noexcept {
            CHECK(Near(value.moved, Speed * StepSeconds, Tolerance));
        }));
    }

    REQUIRE(rig.With([&](SkeletalMeshComponent& c) noexcept {
        return c.StopFollowingAnimationComposition(rig.hit).IsOk();
    }));
    CHECK(!rig.Waits(movement.Value(), rig.leader));
}

} // namespace skeletal_mesh_composition_follow_tests_file
} // namespace rocks::test
