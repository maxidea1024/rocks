#include "GivenPoseRig.h"
#include "MeshScriptTestSupport.h"

#include <Animation/ClipPlaybackAttribute.h>
#include <Animation/RootMotionMode.generated.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <WorldIntegration/Components/AnimationMode.generated.h>
#include <WorldIntegration/Components/VisibilityBasedPoseTick.generated.h>

#include <Base/InitializerList.h>

// 자세의 속성 RootMotionDelta로 Actor를 옮기는 시험이다(Docs/Design/MotionWarping 4.6, 4.7절).
namespace rocks::test {
namespace skeletal_mesh_attribute_motion_tests_file {

using namespace given_pose_fixture;
using graph_component_fixture::MutableGraph;
using Follow = AttributeRootMotion;
using Mode = RootMotionMode;

// 자세 하나가 적는 이동량(cm)이다.
constexpr float Delta = 16.0f;
constexpr float PlayedSpeed = 96.0f;
constexpr float PlayedArmX = 60.0f;

// 자세를 계산할 때마다 뿌리 본에 같은 이동량을 적는 자리에, 값이 하나뿐인 클립 속성을 쓴다.
// 컴포넌트가 속성을 글자로 찾으므로 World에 이름 pool이 있어야 한다.
struct DeltaRig : PlayRig {
    DeltaRig() noexcept {
        ready = ready && mesh_script_fixture::UseWorldWithNames(*this) && MakeRoot();
        // 앞의 것은 바꾸기 전 World의 컴포넌트다.
        source = ready ? fixture.AddMesh() : ObjectHandle{};
        ready = !source.IsNull();
    }

    ~DeltaRig() noexcept {
        // 이름 pool이 World보다 먼저 사라지지 않게 한다.
        fixture.world.Reset();
    }

    bool AddDelta(AnimationClipData& data) noexcept {
        ClipPlaybackAttribute attribute(fixture.allocator);
        attribute.bone = N("root");
        attribute.name = N("RootMotionDelta");
        attribute.type = AnimationAttributeType::Transform;
        if (!attribute.times.TryPushBack(0.0f)) {
            return false;
        }

        for (const float number : {Delta, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 1.0f, 1.0f, 1.0f}) {
            if (!attribute.numbers.TryPushBack(number)) {
                return false;
            }
        }

        return data.playback.attributes.TryPushBack(Move(attribute)).IsOk();
    }

    bool PlayDelta(Follow follow) noexcept {
        clip = mesh_fixture::MakeAnimatedClip(fixture.allocator, assets.skeleton, N("m0"));
        SoftObjectRef<AnimationAsset> reference(fixture.allocator);
        return ready && clip && AddDelta(Data()) && reference.TryAssign(ClipAsset, {}) &&
               With([&](SkeletalMeshComponent& c) noexcept {
                   c.SetAttributeRootMotion(follow);
                   return c.PlayAnimation(reference, true).IsOk() &&
                          c.ApplyLoadedClip(ClipAsset, clip).IsOk();
               });
    }

    AnimationClipShared& Data() noexcept {
        // 방금 만든 것이라 원래 const가 아닌 객체다.
        return const_cast<AnimationClipShared&>(*clip);
    }

    // 다음 자세부터 적을 값의 한 수다. 이동 3, 회전 4, 크기 3의 순서다.
    void SetNumber(uint32 index, float value) noexcept {
        Data().playback.attributes[0].numbers[index] = value;
    }

    // 주 재생 없이 후처리 그래프가 이동량을 적는다. 1번이 받은 자세에 더하는 클립이다.
    bool UsePostDelta(Follow follow) noexcept {
        const auto graph = ready ? NewPost() : MutableGraph{};
        return graph && AddDelta(EditClip(graph->clips[1])) && UsePost(graph) && SetFollow(follow);
    }

    bool SetFollow(Follow follow) noexcept {
        return Edit([&](SkeletalMeshComponent& c) noexcept { c.SetAttributeRootMotion(follow); });
    }

    bool TickTimes(uint32 count) noexcept {
        for (uint32 tick = 0; tick < count; ++tick) {
            if (!Tick(Step)) {
                return false;
            }
        }

        return true;
    }

    bool IsMoving() noexcept {
        return With([](SkeletalMeshComponent& c) noexcept { return c.IsPlayingRootMotion(); });
    }

    float ActorX() noexcept {
        float x = 0.0f;
        (void)Edit([&](SkeletalMeshComponent& c) noexcept {
            x = static_cast<float>(c.WorldLocation().x);
        });
        return x;
    }

    usize SourceCount() noexcept {
        usize count = 0;
        (void)Edit(
            [&](SkeletalMeshComponent& c) noexcept { count = c.RootMotionSources().Size(); });
        return count;
    }

    Transform3f TakeMotion(double seconds) noexcept {
        Transform3f moved = Transform3f::Identity();
        CHECK(With([&](SkeletalMeshComponent& c) noexcept {
            const Optional<Transform3f> motion = c.AdvanceRootMotion(seconds);
            moved = motion ? *motion : moved;
            return static_cast<bool>(motion);
        }));
        return moved;
    }

    // 2초 동안 root가 PlayedSpeed로 움직이는 컴포지션이다.
    MutableComposition Moving() noexcept {
        MutableComposition made = Pose("Body", "DefaultSlot", 0.0f, PlayedArmX);
        if (!made) {
            return {};
        }

        AnimationClipData& data = EditClip(made->clips[0]);
        data.playback.sampleRate =
            FrameRate::TryCreate(1, static_cast<uint32>(CompositionLength)).Value();
        data.playback.sampleCount = 2;
        data.rootMotion.enable = true;
        made->hasRootMotion = true;
        return data.playback.tracks[Root].translation.TryPushBack(
                   Vec3(PlayedSpeed * CompositionLength, 0.0f, 0.0f))
                   ? Move(made)
                   : MutableComposition{};
    }

    SharedPtr<const AnimationClipShared> clip;
};

bool IsTurn(const Quat& rotation, float radians) noexcept {
    const Quat expected = Quat::FromUnitAxisAngle(Vec3::UnitZ(), radians);
    return math::Abs(Dot(rotation, expected)) > 1.0f - 1.0e-5f;
}

// 움직임은 자세를 계산한 다음 진행부터 나온다. 캐릭터가 아닌 Actor도 움직인다.
TEST(SkeletalMeshAttributeMotion_MovesActor) {
    for (const Follow follow : {Follow::Off, Follow::Delta, Follow::Velocity}) {
        DeltaRig rig;
        REQUIRE(rig.PlayDelta(follow));
        CHECK(!rig.IsMoving());
        REQUIRE(rig.Tick(Step));
        const bool moves = follow != Follow::Off;
        CHECK(rig.IsActorAt(0.0f) && rig.IsMoving() == moves);
        REQUIRE(rig.TickTimes(3));
        CHECK(rig.IsActorAt(moves ? 3.0f * Delta : 0.0f));
        CHECK(rig.SourceCount() == 0);
    }
}

struct ModeCase {
    Mode mode;
    bool moves;
};

constexpr ModeCase ModeCases[] = {{Mode::None, false},
                                  {Mode::Discard, false},
                                  {Mode::Everything, true},
                                  {Mode::AnimationCompositionsOnly, true}};

// root motion을 쓰지 않는 방식이면 움직이지 않고, 다시 써도 그동안의 것이 한꺼번에 나오지 않는다.
TEST(SkeletalMeshAttributeMotion_Modes) {
    for (const ModeCase& entry : ModeCases) {
        DeltaRig rig;
        REQUIRE(rig.PlayDelta(Follow::Delta) && rig.SetMode(entry.mode) && rig.TickTimes(5));
        CHECK(rig.IsMoving() == entry.moves);
        const float moved = entry.moves ? 4.0f * Delta : 0.0f;
        CHECK(rig.IsActorAt(moved));
        REQUIRE(rig.SetMode(Mode::Everything) && rig.Tick(Step));
        CHECK(rig.IsActorAt(moved + Delta));
    }
}

// Velocity는 흐른 시간만큼, Delta는 적은 만큼 움직인다. 재생 속도는 시간에 들지 않는다.
TEST(SkeletalMeshAttributeMotion_FrameLengths) {
    for (const float rate : {1.0f, 2.0f}) {
        for (const Follow follow : {Follow::Delta, Follow::Velocity}) {
            DeltaRig rig;
            REQUIRE(rig.PlayDelta(follow) && rig.With([&](SkeletalMeshComponent& c) noexcept {
                return c.SetGlobalAnimRateScale(rate).IsOk();
            }));
            REQUIRE(rig.Tick(Step) && rig.Tick(2.0 * Step));
            const bool isDelta = follow == Follow::Delta;
            CHECK(rig.IsActorAt(isDelta ? Delta : 2.0f * Delta));
            // 앞 자세의 이동량은 두 배 긴 시간의 것이다.
            REQUIRE(rig.Tick(Step));
            CHECK(rig.IsActorAt(isDelta ? 2.0f * Delta : 2.5f * Delta));
        }
    }
}

// 세 Tick에 한 번 자세를 계산한다. 보간하는 동안 보이는 자세의 속성은 세지 않는다.
TEST(SkeletalMeshAttributeMotion_SkippedPoses) {
    for (const StepMode mode : {StepMode::Hold, StepMode::Interpolate}) {
        for (const Follow follow : {Follow::Delta, Follow::Velocity}) {
            DeltaRig rig;
            REQUIRE(rig.PlayDelta(follow) && rig.TickWith(Step, StepOf(mode, 0)));
            float expected = 0.0f;
            for (uint32 tick = 1; tick <= 2 * Interval; ++tick) {
                REQUIRE(rig.TickWith(Step, StepOf(mode, tick)));
                // 첫 자세만 Tick 하나의 이동량이다.
                const bool isFirst = tick <= Interval;
                const float smooth = isFirst ? Delta : Delta / static_cast<float>(Interval);
                const float whole = tick % Interval == 1 ? Delta : 0.0f;
                expected += follow == Follow::Velocity ? smooth : whole;
                CHECK(rig.IsActorAt(expected) && rig.IsMoving());
            }
        }
    }
}

// Tick 밖에서 다시 계산한 자세는 앞 자세의 이동량을 바꾸지 않는다.
TEST(SkeletalMeshAttributeMotion_PoseOutsideTick) {
    DeltaRig rig;
    REQUIRE(rig.PlayDelta(Follow::Velocity) && rig.Tick(Step));
    rig.SetNumber(0, 10.0f * Delta);
    REQUIRE(rig.With([](SkeletalMeshComponent& c) noexcept {
        const bool placed = c.SetPosition(0.5f, false).IsOk();
        c.RefreshBoneTransforms();
        return placed;
    }));
    // 자세는 다시 계산했다.
    CHECK(rig.IsArm(ReferenceArm + 15.0f));
    REQUIRE(rig.Tick(Step));
    CHECK(rig.IsActorAt(Delta));
    REQUIRE(rig.Tick(Step));
    CHECK(rig.IsActorAt(11.0f * Delta));
}

TEST(SkeletalMeshAttributeMotion_Paused) {
    DeltaRig rig;
    const auto pause = [&](bool paused) noexcept {
        return rig.Edit([&](SkeletalMeshComponent& c) noexcept { c.SetPauseAnims(paused); });
    };
    REQUIRE(rig.PlayDelta(Follow::Velocity) && rig.TickTimes(2) && pause(true));
    CHECK(!rig.IsMoving());
    REQUIRE(rig.TickTimes(6));
    CHECK(rig.IsActorAt(Delta));
    REQUIRE(pause(false) && rig.Tick(Step));
    CHECK(rig.IsMoving() && rig.IsActorAt(2.0f * Delta));
}

// 자세에 속성이 없으면 마지막 속도로 계속 가지 않는다.
TEST(SkeletalMeshAttributeMotion_AttributeGone) {
    for (const Follow follow : {Follow::Delta, Follow::Velocity}) {
        DeltaRig rig;
        REQUIRE(rig.PlayDelta(follow) && rig.TickTimes(2) && rig.PlayMoving() && rig.Tick(Step));
        CHECK(!rig.IsMoving());
        const float stopped = rig.ActorX();
        REQUIRE(rig.TickTimes(3));
        CHECK(!rig.IsMoving() && rig.IsActorAt(stopped));
    }
}

// 자세를 0.5초 넘게 계산하지 않으면 멈춘다. 다시 계산하면 마지막 갱신의 시간만 센다.
TEST(SkeletalMeshAttributeMotion_Silent) {
    for (const Follow follow : {Follow::Delta, Follow::Velocity}) {
        DeltaRig rig;
        const auto tickAs = [&](VisibilityBasedPoseTick option) noexcept {
            return rig.Edit(
                [&](SkeletalMeshComponent& c) noexcept { c.SetVisibilityBasedPoseTick(option); });
        };
        REQUIRE(rig.PlayDelta(follow));
        rig.fixture.world->SetDedicatedServer(true);
        REQUIRE(tickAs(VisibilityBasedPoseTick::AlwaysTickPoseAndRefreshBones) && rig.TickTimes(2));
        CHECK(rig.IsActorAt(Delta));

        // 앞 자세의 움직임 하나와, 자세가 없는 0.5초와 멈추기로 한 Tick이다.
        REQUIRE(tickAs(VisibilityBasedPoseTick::AlwaysTickPose) && rig.TickTimes(5));
        CHECK(rig.IsMoving());
        REQUIRE(rig.Tick(Step));
        CHECK(!rig.IsMoving());
        const float stopped = follow == Follow::Velocity ? 7.0f * Delta : 2.0f * Delta;
        CHECK(rig.IsActorAt(stopped));
        // 모인 시간은 0.5초를 넘을 때마다 다시 센다. 다음 자세의 Tick에서 넘게 맞춘다.
        REQUIRE(rig.TickTimes(2));
        CHECK(rig.IsActorAt(stopped));

        REQUIRE(tickAs(VisibilityBasedPoseTick::AlwaysTickPoseAndRefreshBones) && rig.Tick(Step));
        CHECK(rig.IsMoving() && rig.IsActorAt(stopped));
        REQUIRE(rig.Tick(Step));
        CHECK(rig.IsActorAt(stopped + Delta));
    }
}

// root motion이 있는 컴포지션을 재생하는 동안은 컴포지션만 Actor를 움직인다.
TEST(SkeletalMeshAttributeMotion_CompositionMoves) {
    for (const Follow follow : {Follow::Delta, Follow::Velocity}) {
        DeltaRig rig;
        REQUIRE(rig.PlayDelta(follow) && rig.TickTimes(2) && rig.Apply(Attack, rig.Moving()) &&
                !rig.Play(Attack).IsNull());
        for (uint32 tick = 1; tick <= 8; ++tick) {
            REQUIRE(rig.Tick(Step));
            CHECK(rig.IsActorAt(Delta +
                                PlayedSpeed * static_cast<float>(Step) * static_cast<float>(tick)));
            CHECK(rig.SourceCount() == 1);
        }

        // 다 끝나면 다시 속성이 움직인다. 구간을 맞출 재생은 없다.
        REQUIRE(rig.TickTimes(12));
        const float before = rig.ActorX();
        REQUIRE(rig.Tick(Step));
        CHECK(rig.IsMoving() && rig.IsActorAt(before + Delta) && rig.SourceCount() == 0);
    }
}

// 속성이 컴포지션 뒤에 적혀 재생 내내 남아도, 블렌드 아웃을 시작하는 진행까지는 컴포지션의
// 움직임과 재생을 낸다. 구간을 맞추는 쪽이 마지막 조각을 받는다.
TEST(SkeletalMeshAttributeMotion_CompositionBlendsOut) {
    constexpr uint32 ActiveTicks = 14;
    for (const Follow follow : {Follow::Delta, Follow::Velocity}) {
        DeltaRig rig;
        REQUIRE(rig.UsePostDelta(follow) && rig.TickTimes(2) && rig.Apply(Attack, rig.Moving()) &&
                !rig.Play(Attack).IsNull());
        float expected = Delta;
        for (uint32 tick = 1; tick <= ActiveTicks + 4; ++tick) {
            REQUIRE(rig.Tick(Step));
            const bool isActive = tick <= ActiveTicks;
            expected += isActive ? PlayedSpeed * static_cast<float>(Step) : Delta;
            CHECK(rig.IsActorAt(expected) && rig.IsMoving());
            CHECK(rig.SourceCount() == (isActive ? 1u : 0u));
        }
    }
}

// 회전은 가장 짧은 축으로 나눈다. 정규화하지 않은 회전은 정규화하고 크기는 보지 않는다.
TEST(SkeletalMeshAttributeMotion_Turns) {
    constexpr float Quarter = math::Pi<float> / 2.0f;
    for (const float turn : {Quarter, -Quarter}) {
        DeltaRig rig;
        REQUIRE(rig.PlayDelta(Follow::Velocity));
        const Quat rotation = Quat::FromUnitAxisAngle(Vec3::UnitZ(), turn);
        // 부호를 바꾼 quaternion은 같은 회전이다.
        for (const float length : {1.0f, -1.0f, 2.0f}) {
            rig.SetNumber(5, rotation.z * length);
            rig.SetNumber(6, rotation.w * length);
            rig.SetNumber(7, 3.0f);
            REQUIRE(rig.SetFollow(Follow::Velocity) && rig.Tick(Step));
            const Transform3f half = rig.TakeMotion(0.5 * Step);
            CHECK(IsTurn(half.rotation, 0.5f * turn));
            CHECK(Near(half.translation.x, 0.5f * Delta, Tolerance));
            CHECK(half.scale.x == 1.0f && half.scale.y == 1.0f && half.scale.z == 1.0f);
            // 앞 Tick이 이어받는다. 다음 자세는 진행한 절반의 것이다.
            REQUIRE(rig.SetFollow(Follow::Delta) && rig.Tick(Step));
            const Transform3f whole = rig.TakeMotion(0.25 * Step);
            CHECK(IsTurn(whole.rotation, turn) && Near(whole.translation.x, Delta, Tolerance));
            REQUIRE(rig.Tick(Step));
        }
    }
}

class InvalidLogs final : public RuntimeLogSink {
public:
    Result<void> Write(const LogEvent& event) noexcept override {
        count += StringView(event.message)
                         .Contains("is not a valid movement", StringComparison::CaseSensitive)
                     ? 1
                     : 0;
        return Result<void>::Success();
    }

    uint32 count = 0;
};

// 시험 동안의 기록을 InvalidLogs로 보낸다. 앞 시험이 남긴 기록은 먼저 버린다.
struct InvalidLogCapture {
    InvalidLogCapture() noexcept
        : drained(Drain(allocator)), system(allocator, Config()), scope(system) {
        ready = system.Start().IsOk() && system.AddSink(logs).IsOk();
    }

    static bool Drain(Allocator& allocator) noexcept {
        LogSystem reset(allocator, LogSystemConfig::ForTool());
        (void)reset.Start();
        LogInstallScope installed(reset);
        return true;
    }

    static LogSystemConfig Config() noexcept {
        LogSystemConfig config;
        config.mode = LogMode::Manual;
        return config;
    }

    InvalidLogs logs;
    SystemAllocator allocator;
    bool drained = false;
    LogSystem system;
    LogInstallScope scope;
    bool ready = false;
};

// 쓸 수 없는 값이면 멈추고 한 번만 알린다. 쓸 수 있는 값이 오면 다시 움직인다.
TEST(SkeletalMeshAttributeMotion_InvalidValues) {
    InvalidLogCapture capture;
    DeltaRig rig;
    REQUIRE(capture.ready && rig.PlayDelta(Follow::Velocity) && rig.TickTimes(2));
    rig.SetNumber(1, platform::PlatformMath::Infinity<float>());
    REQUIRE(rig.TickTimes(3));
    CHECK(!rig.IsMoving() && rig.IsActorAt(2.0f * Delta));
    rig.SetNumber(1, 0.0f);
    // 길이가 0인 회전이다.
    rig.SetNumber(6, 0.0f);
    REQUIRE(rig.TickTimes(2));
    CHECK(!rig.IsMoving() && rig.IsActorAt(2.0f * Delta));
    rig.SetNumber(6, 1.0f);
    REQUIRE(rig.TickTimes(2));
    CHECK(rig.IsMoving() && rig.IsActorAt(3.0f * Delta));
    (void)capture.system.Pump();
    CHECK(capture.logs.count == 1);
}

// 자세를 다른 곳에서 받거나 메시를 바꾸면 앞의 움직임이 남지 않는다.
TEST(SkeletalMeshAttributeMotion_NothingLeft) {
    const auto start = [](DeltaRig& rig) noexcept {
        return rig.PlayDelta(Follow::Velocity) && rig.Tick(Step) && rig.IsMoving();
    };

    DeltaRig off;
    REQUIRE(start(off) && off.SetFollow(Follow::Off));
    CHECK(!off.IsMoving());
    REQUIRE(off.SetFollow(Follow::Velocity));
    CHECK(!off.IsMoving());

    DeltaRig given;
    REQUIRE(start(given) && given.Take());
    CHECK(!given.IsMoving());
    REQUIRE(given.Give() && given.TickTimes(2) && given.Release());
    CHECK(!given.IsMoving() && given.IsActorAt(0.0f));

    // 받은 자세를 보이는 동안에도 후처리는 돈다. 그동안의 것은 놓아도 나오지 않는다.
    DeltaRig post;
    REQUIRE(post.UsePostDelta(Follow::Velocity) && post.Tick(Step) && post.IsMoving() &&
            post.Take() && post.Give() && post.TickTimes(3));
    CHECK(!post.IsMoving());
    REQUIRE(post.Release());
    CHECK(!post.IsMoving() && post.IsActorAt(0.0f));

    // 자세를 계산하지 않는 메시도 재생을 끝내 참조 자세로 돌아가면 바로 멈춘다.
    DeltaRig hidden;
    REQUIRE(start(hidden));
    hidden.fixture.world->SetDedicatedServer(true);
    REQUIRE(hidden.Edit([](SkeletalMeshComponent& c) noexcept {
        c.SetVisibilityBasedPoseTick(VisibilityBasedPoseTick::AlwaysTickPose);
        c.SetAnimationMode(AnimationMode::AnimationCustomMode);
    }));
    CHECK(!hidden.IsMoving());

    DeltaRig changed;
    REQUIRE(start(changed) && changed.ApplyMesh(HeroAsset));
    CHECK(!changed.IsMoving());

    DeltaRig reference;
    REQUIRE(start(reference) && reference.Edit([](SkeletalMeshComponent& c) noexcept {
        c.SetForceRefPose(true);
    }) && reference.Tick(Step));
    CHECK(!reference.IsMoving());

    DeltaRig follower;
    REQUIRE(follower.ready);
    const ObjectHandle component = follower.component;
    const ObjectHandle leader = follower.fixture.AddMesh();
    REQUIRE(!leader.IsNull());
    follower.component = leader;
    REQUIRE(follower.SetMesh(HeroAsset) && follower.ApplyMesh(HeroAsset));
    follower.component = component;
    const auto follow = [&](ObjectHandle target) noexcept {
        return follower.With([&](SkeletalMeshComponent& c) noexcept {
            return c.SetLeaderPoseComponent(target).IsOk();
        });
    };
    REQUIRE(start(follower) && follow(leader) && follower.Tick(Step));
    CHECK(!follower.IsMoving());
    REQUIRE(follow({}));
    CHECK(!follower.IsMoving() && follower.IsActorAt(0.0f));
}

// 주 재생이 없어도 후처리 그래프가 적은 속성으로 움직인다.
TEST(SkeletalMeshAttributeMotion_PostProcessOnly) {
    DeltaRig rig;
    REQUIRE(rig.UsePostDelta(Follow::Velocity) && rig.TickTimes(3));
    CHECK(rig.IsMoving() && rig.IsActorAt(2.0f * Delta));
}

TEST(SkeletalMeshAttributeMotion_Allocations) {
    DeltaRig rig;
    REQUIRE(rig.PlayDelta(Follow::Velocity) && rig.TickTimes(3));
    const uint64 before = rig.fixture.worldAllocator.Attempts();
    REQUIRE(rig.TickTimes(3));
    CHECK(rig.fixture.worldAllocator.Attempts() == before);
}

} // namespace skeletal_mesh_attribute_motion_tests_file
} // namespace rocks::test
