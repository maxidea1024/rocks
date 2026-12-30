#include "SlotLayerRig.h"

#include <Core/Move.h>
#include <WorldIntegration/Components/VisibilityBasedPoseTick.generated.h>

#include <Base/InitializerList.h>

// 보이지 않을 때의 Tick과 필요한 본만 계산하는 질의의 시험이다(Docs/Design/AnimationComposition
// 8.4, 11.2절). 전용 서버의 World로 보이지 않는 상태를 만든다.
namespace rocks::test {
namespace skeletal_mesh_visibility_tick_tests_file {

using namespace composition_component_fixture;
using Option = VisibilityBasedPoseTick;
using Phase = ClipEventPhase;

constexpr float Tolerance = 1.0e-3f;
// 움직이는 단일 클립의 arm 이동은 10 + 30 × 초다.
constexpr float ClipSpeed = 30.0f;
// 컴포지션이 두는 pose다.
constexpr float PlayedRoot = 2.0f;
constexpr float PlayedArm = 30.0f;
constexpr double StepSeconds = 0.25;

float ClipArm(float seconds) noexcept {
    return ReferenceArm + ClipSpeed * seconds;
}

struct TickRig : SlotRig {
    void Use(bool dedicated, Option option) noexcept {
        fixture.world->SetDedicatedServer(dedicated);
        (void)With([&](SkeletalMeshComponent& c) noexcept {
            c.SetVisibilityBasedPoseTick(option);
            return true;
        });
    }

    // 1초짜리 단일 클립을 반복 재생한다. 이벤트는 0.3초의 step과 0.5–0.7초의 swing이다.
    bool PlayMoving(bool withEvents = false, bool onServer = true) noexcept {
        auto clip = mesh_fixture::MakeAnimatedClip(fixture.allocator, assets.skeleton, N("m0"),
                                                   withEvents ? N("step") : Name{},
                                                   withEvents ? N("swing") : Name{});
        SoftObjectRef<AnimationAsset> reference(fixture.allocator);
        if (!clip || !reference.TryAssign(ClipAsset, {})) {
            return false;
        }

        if (!onServer) {
            // 방금 만든 사본이라 아직 아무도 읽지 않는다.
            for (ClipEvent& event : const_cast<AnimationClipShared&>(*clip).events) {
                event.triggerOnDedicatedServer = false;
            }
        }

        return With([&](SkeletalMeshComponent& c) noexcept {
            return c.PlayAnimation(reference, true).IsOk() &&
                   c.ApplyLoadedClip(ClipAsset, clip).IsOk();
        });
    }

    float ClipTime() noexcept {
        float seconds = -1.0f;
        (void)With([&](SkeletalMeshComponent& c) noexcept {
            seconds = c.Position();
            return true;
        });
        return seconds;
    }

    bool IsClipAt(float seconds) noexcept {
        return Near(ClipTime(), seconds, Tolerance);
    }

    // 질의 결과의 x다. 실패하면 lastError가 이유다.
    bool Query(std::initializer_list<uint16> bones,
               std::initializer_list<float> expected) noexcept {
        constexpr usize MaxBones = 4;
        Transform3f transforms[MaxBones];
        bool matches = false;
        (void)With([&](SkeletalMeshComponent& c) noexcept {
            const auto done =
                c.EvaluateAnimationBones(Span<const uint16>(bones.begin(), bones.size()),
                                         Span<Transform3f>(transforms, bones.size()));
            lastError = done ? ErrorCode::None : done.Error();
            matches = done.IsOk();
            return true;
        });
        usize index = 0;
        for (const float x : expected) {
            matches = matches && Near(transforms[index].translation.x, x, Tolerance);
            ++index;
        }

        return matches;
    }
};

struct TickCase {
    Option option;
    // 보이지 않을 때 하는 일이다. "재생"은 컴포지션을 재생하는 동안이다.
    bool advancesCompositions;
    bool advancesClipIdle;
    bool advancesClipPlaying;
    bool evaluatesIdle;
    bool evaluatesPlaying;
};

constexpr TickCase TickCases[] = {
    {Option::AlwaysTickPoseAndRefreshBones, true, true, true, true, true},
    {Option::AlwaysTickPose, true, true, true, false, false},
    {Option::OnlyTickAnimationCompositionsAndRefreshBonesWhenPlaying, true, false, true, false,
     true},
    {Option::OnlyTickAnimationCompositionsWhenNotRendered, true, false, false, false, false},
    {Option::OnlyTickPoseWhenRendered, false, false, false, false, false}};

// 8.4절의 표를 값마다 본다. 보이면 값과 상관없이 모두 한다.
TEST(SkeletalMeshVisibility_TickTable) {
    for (const bool dedicated : {false, true}) {
        for (const TickCase& entry : TickCases) {
            TickRig rig;
            REQUIRE(rig.ready && rig.PlayMoving() &&
                    rig.Apply(Attack, rig.Pose("Body", "DefaultSlot", PlayedRoot, PlayedArm)));
            rig.Use(dedicated, entry.option);
            REQUIRE(rig.IsPose(0.0f, ReferenceArm) && rig.IsClipAt(0.0f));

            // 단일 클립만 재생한다.
            float clip = 0.0f;
            const float step = static_cast<float>(StepSeconds);
            REQUIRE(rig.Tick(StepSeconds));
            clip += !dedicated || entry.advancesClipIdle ? step : 0.0f;
            CHECK(rig.IsClipAt(clip));
            CHECK(
                rig.IsPose(0.0f, !dedicated || entry.evaluatesIdle ? ClipArm(clip) : ReferenceArm));

            // 컴포지션을 함께 재생한다.
            const Handle handle = rig.Play(Attack);
            REQUIRE(!handle.IsNull() && rig.Tick(StepSeconds));
            const bool plays = !dedicated || entry.advancesCompositions;
            const bool evaluates = !dedicated || entry.evaluatesPlaying;
            clip += !dedicated || entry.advancesClipPlaying ? step : 0.0f;
            CHECK(rig.IsAt(handle, "A", plays ? step : 0.0f) && rig.IsClipAt(clip));
            CHECK(rig.recorder.Has(Change(handle, Kind::BlendedIn)) == plays);
            CHECK(rig.IsPose(evaluates ? PlayedRoot : 0.0f, evaluates ? PlayedArm : ReferenceArm));

            // 재생이 끝난 프레임에는 끝난 재생의 pose가 남지 않는다.
            REQUIRE(rig.Tick(CompositionLength));
            clip += !dedicated || entry.advancesClipPlaying ? CompositionLength : 0.0f;
            clip -= clip >= 1.0f ? CompositionLength : 0.0f;
            CHECK(rig.recorder.Has(Change(handle, Kind::Ended)) == plays);
            CHECK(rig.recorder.Has(AllEnded()) == plays && rig.IsClipAt(clip));
            CHECK(rig.IsPose(0.0f, evaluates ? ClipArm(clip) : ReferenceArm));
        }
    }
}

// 섞는 중에 값을 바꾸거나 다시 보이면 다음 Tick부터 그 값으로 한다.
TEST(SkeletalMeshVisibility_Switches) {
    TickRig rig;
    REQUIRE(rig.ready && rig.Apply(Attack, rig.Pose("Body", "DefaultSlot", PlayedRoot, PlayedArm)));
    rig.Use(true, Option::OnlyTickAnimationCompositionsWhenNotRendered);
    const Handle handle = rig.Play(Attack);
    REQUIRE(!handle.IsNull() && rig.Tick(HalfBlend));
    CHECK(rig.IsAt(handle, "A", static_cast<float>(HalfBlend)) && rig.IsReference());
    rig.Use(false, Option::OnlyTickAnimationCompositionsWhenNotRendered);
    REQUIRE(rig.Tick(0.0));
    CHECK(rig.IsPose(PlayedRoot * 0.5f, 20.0f));
    rig.Use(true, Option::OnlyTickPoseWhenRendered);
    REQUIRE(rig.Tick(HalfBlend));
    CHECK(rig.IsAt(handle, "A", static_cast<float>(HalfBlend)) &&
          rig.IsPose(PlayedRoot * 0.5f, 20.0f));
}

// 시간만 진행해도 섹션, 이벤트, 통지가 같은 순서로 나온다.
TEST(SkeletalMeshVisibility_EventsWithoutPose) {
    TickRig visible;
    TickRig server;
    for (TickRig* rig : {&visible, &server}) {
        REQUIRE(rig->ready);
        const MutableComposition data = rig->Pose("Body", "DefaultSlot", PlayedRoot, PlayedArm);
        REQUIRE(data && rig->AddEvent(data, "hit", 0.5f, 0.0f, false) &&
                rig->AddEvent(data, "combo", 0.75f, 0.0f, true) &&
                rig->AddEvent(data, "trail", 0.25f, 1.25f, false) && rig->Apply(Attack, data));
    }

    server.Use(true, Option::OnlyTickAnimationCompositionsWhenNotRendered);
    const Handle first = visible.Play(Attack);
    const Handle second = server.Play(Attack);
    REQUIRE(!first.IsNull() && !second.IsNull());
    for (uint32 tick = 0; tick < 12; ++tick) {
        REQUIRE(visible.Tick(0.1875) && server.Tick(0.1875));
    }

    CHECK(server.recorder.Has(AllEnded()) && server.IsReference());
    REQUIRE(visible.recorder.seen.Size() == server.recorder.seen.Size());
    for (usize index = 0; index < visible.recorder.seen.Size(); ++index) {
        Seen expected = visible.recorder.seen[index];
        Seen actual = server.recorder.seen[index];
        // 핸들과 이름의 번호는 rig마다 다르다.
        expected.handle = 0;
        actual.handle = 0;
        for (const StringView name : {"A", "B", "hit", "combo", "trail"}) {
            CHECK((expected.name == visible.N(name)) == (actual.name == server.N(name)));
        }

        expected.name = Name{};
        actual.name = Name{};
        CHECK(expected == actual);
    }
}

// 단일 클립을 멈추고 컴포지션만 진행하면 단일 클립의 진행 중인 구간 이벤트를 끝낸다.
TEST(SkeletalMeshVisibility_EndsClipEvents) {
    TickRig rig;
    REQUIRE(rig.ready && rig.PlayMoving(true) &&
            rig.Apply(Attack, rig.Pose("Body", "DefaultSlot", PlayedRoot, PlayedArm)));
    const Name swing = rig.N("swing");
    REQUIRE(rig.Tick(0.6));
    CHECK(rig.recorder.Has(Fired({}, Phase::Began, swing)) &&
          !rig.recorder.Has(Fired({}, Phase::Ended, swing)));
    rig.Use(true, Option::OnlyTickAnimationCompositionsWhenNotRendered);
    // 재생이 없으면 아무 일도 하지 않는다.
    rig.recorder.Clear();
    REQUIRE(rig.Tick(HalfBlend));
    CHECK(rig.recorder.seen.IsEmpty());
    // 시간이 흐르지 않은 Tick은 끝내지 않는다.
    REQUIRE(!rig.Play(Attack).IsNull() && rig.Tick(0.0));
    CHECK(!rig.recorder.Has(Fired({}, Phase::Ended, swing)));
    REQUIRE(rig.Tick(HalfBlend));
    CHECK(rig.recorder.Has(Fired({}, Phase::Ended, swing)) && rig.IsClipAt(0.6f));
    rig.recorder.Clear();
    REQUIRE(rig.Tick(HalfBlend));
    CHECK(!rig.recorder.Has(Fired({}, Phase::Ended, swing)));
}

// triggerOnDedicatedServer가 거짓인 이벤트는 전용 서버에서 나오지 않는다. 즉시 이벤트는 나온다.
TEST(SkeletalMeshVisibility_ServerEventFilter) {
    for (const bool dedicated : {false, true}) {
        TickRig rig;
        REQUIRE(rig.ready && rig.PlayMoving(true, false));
        const MutableComposition data = rig.Pose("Body", "DefaultSlot", PlayedRoot, PlayedArm);
        REQUIRE(data && rig.AddEvent(data, "sound", 0.25f, 0.0f, false) &&
                rig.AddEvent(data, "hit", 0.25f, 0.0f, false) &&
                rig.AddEvent(data, "combo", 0.25f, 0.0f, true));
        data->events[0].triggerOnDedicatedServer = false;
        data->events[2].triggerOnDedicatedServer = false;
        REQUIRE(rig.Apply(Attack, data));
        rig.Use(dedicated, Option::AlwaysTickPose);
        const Handle handle = rig.Play(Attack);
        REQUIRE(!handle.IsNull() && rig.Tick(0.4));
        const Phase once = Phase::Triggered;
        CHECK(rig.recorder.Has(Fired({}, once, rig.N("step"))) == !dedicated);
        CHECK(rig.recorder.Has(Fired(handle, once, rig.N("sound"))) == !dedicated);
        CHECK(rig.recorder.Has(Fired(handle, once, rig.N("hit"))));
        CHECK(rig.recorder.Has(Fired(handle, once, rig.N("combo"), true)));
    }
}

// leader를 따르는 컴포넌트의 본은 값과 상관없이 leader와 같다. leader가 계산하지 않으면 함께
// 그대로다.
TEST(SkeletalMeshVisibility_Follower) {
    TickRig rig;
    REQUIRE(rig.ready && rig.PlayMoving());
    rig.Use(true, Option::AlwaysTickPoseAndRefreshBones);
    const ObjectHandle leader = rig.component;
    const ObjectHandle follower = rig.fixture.AddMesh();
    REQUIRE(!follower.IsNull());
    rig.component = follower;
    REQUIRE(rig.SetMesh(HeroAsset) && rig.ApplyMesh(HeroAsset) &&
            rig.With([&](SkeletalMeshComponent& c) noexcept {
                c.SetVisibilityBasedPoseTick(Option::AlwaysTickPose);
                return c.SetLeaderPoseComponent(leader).IsOk();
            }));
    const auto tickBoth = [&]() noexcept {
        rig.component = leader;
        const bool ticked = rig.Tick(StepSeconds);
        rig.component = follower;
        return ticked && rig.Tick(StepSeconds);
    };
    REQUIRE(tickBoth());
    CHECK(rig.IsPose(0.0f, ClipArm(0.25f)));
    rig.Use(true, Option::AlwaysTickPoseAndRefreshBones);
    REQUIRE(tickBoth());
    CHECK(rig.IsPose(0.0f, ClipArm(0.5f)));
    rig.component = leader;
    rig.Use(true, Option::AlwaysTickPose);
    REQUIRE(tickBoth());
    CHECK(rig.IsPose(0.0f, ClipArm(0.5f)));
    // 따르는 컴포넌트는 스스로 계산하지 않는다.
    CHECK(!rig.Query({Arm}, {}) && rig.lastError == ErrorCode::Unsupported);

    // 파괴는 World Tick의 정리 단계에서 끝난다.
    REQUIRE(rig.fixture.world->DestroyComponent(leader));
    REQUIRE(rig.fixture.world->Tick(0.0));
    CHECK(rig.With(
        [](SkeletalMeshComponent& c) noexcept { return c.LeaderPoseComponent().IsNull(); }));
    CHECK(rig.IsReference());
}

// 질의는 보이는 컴포넌트가 계산하는 pose와 같고 컴포넌트를 바꾸지 않는다.
TEST(SkeletalMeshBoneQuery_MatchesPose) {
    TickRig rig;
    REQUIRE(rig.ready);
    // 재생하는 것이 없으면 참조 pose다.
    CHECK(rig.Query({Arm, Root}, {ReferenceArm, 0.0f}));
    REQUIRE(rig.PlayMoving() &&
            rig.Apply(Attack, rig.Pose("Body", "UpperBody", PlayedRoot, PlayedArm)) &&
            rig.SetLayers({{"UpperBody", "arm"}}));
    rig.Use(true, Option::AlwaysTickPose);
    REQUIRE(rig.Tick(StepSeconds));
    CHECK(rig.Query({Arm}, {ClipArm(0.25f)}) && rig.IsReference());

    // 가지 레이어를 절반 섞은 pose다. 순서와 중복은 부른 대로다.
    REQUIRE(!rig.Play(Attack).IsNull() && rig.Tick(HalfBlend));
    const float blended = (ClipArm(0.375f) + PlayedArm) * 0.5f;
    CHECK(rig.Query({Arm, Root, Arm}, {blended, 0.0f, blended}));
    CHECK(rig.IsReference() && rig.IsClipAt(0.375f));
    rig.Use(false, Option::AlwaysTickPose);
    REQUIRE(rig.Tick(0.0));
    CHECK(rig.IsPose(0.0f, blended) && rig.Query({Root, Arm}, {0.0f, blended}));

    REQUIRE(rig.With([](SkeletalMeshComponent& c) noexcept {
        c.SetForceRefPose(true);
        return true;
    }));
    CHECK(rig.Query({Arm}, {ReferenceArm}));
}

// 이벤트 처리기 안에서 불러도 된다. 즉시 이벤트면 그 이벤트의 시각에 계산한다.
TEST(SkeletalMeshBoneQuery_InsideHandler) {
    TickRig rig;
    REQUIRE(rig.ready);
    const MutableComposition data = rig.Pose("Body", "DefaultSlot", PlayedRoot, PlayedArm);
    // 블렌드 인의 절반과 그 뒤다.
    REQUIRE(data && rig.AddEvent(data, "combo", static_cast<float>(HalfBlend), 0.0f, true) &&
            rig.AddEvent(data, "hit", 0.25f, 0.0f, false) && rig.Apply(Attack, data));
    rig.Use(true, Option::AlwaysTickPose);
    float immediateArm = 0.0f;
    float laterArm = 0.0f;
    SkeletalMeshComponent* target = nullptr;
    REQUIRE(rig.With([&](SkeletalMeshComponent& c) noexcept {
        target = &c;
        return c.clipEvent
            .TryAddLambda([&](WeakObjectRef<SkeletalMeshComponent>,
                              const SkeletalMeshClipEvent& event) noexcept {
                const uint16 bones[] = {Arm};
                Transform3f transforms[1];
                if (target->EvaluateAnimationBones(bones, transforms)) {
                    (event.immediate ? immediateArm : laterArm) = transforms[0].translation.x;
                }
            })
            .IsOk();
    }));
    REQUIRE(!rig.Play(Attack).IsNull() && rig.Tick(0.5));
    CHECK(Near(immediateArm, (ReferenceArm + PlayedRoot + PlayedArm) * 0.5f, Tolerance));
    CHECK(Near(laterArm, PlayedRoot + PlayedArm, Tolerance));
    CHECK(rig.IsReference());
}

// 가상 본은 대상 본까지 계산하고, 숨긴 본도 계산한다.
TEST(SkeletalMeshBoneQuery_VirtualAndHidden) {
    TickRig rig;
    REQUIRE(rig.ready);
    VirtualBone bone;
    bone.sourceBone = rig.N("root");
    bone.targetBone = rig.N("arm");
    bone.name = rig.N("VB arm");
    REQUIRE(rig.assets.skeleton.virtualBones.TryPushBack(bone) && rig.ApplyMesh(HeroAsset) &&
            rig.PlayMoving());
    constexpr uint16 Virtual = 2;
    REQUIRE(rig.With(
        [&](SkeletalMeshComponent& c) noexcept { return c.BoneIndex(bone.name) == Virtual; }));
    rig.Use(true, Option::AlwaysTickPose);
    REQUIRE(rig.Tick(StepSeconds));
    CHECK(rig.Query({Virtual}, {ClipArm(0.25f)}));
    REQUIRE(rig.With([](SkeletalMeshComponent& c) noexcept { return c.HideBone(Arm).IsOk(); }));
    CHECK(rig.Query({Arm, Virtual}, {ClipArm(0.25f), ClipArm(0.25f)}));
}

TEST(SkeletalMeshBoneQuery_Errors) {
    TickRig rig;
    REQUIRE(rig.ready && rig.PlayMoving());
    CHECK(rig.Query({}, {}));
    CHECK(!rig.Query({2}, {}) && rig.lastError == ErrorCode::InvalidArgument);
    CHECK(rig.With([](SkeletalMeshComponent& c) noexcept {
        const uint16 bones[] = {Root, Arm};
        Transform3f transform;
        const auto done = c.EvaluateAnimationBones(bones, Span<Transform3f>(&transform, 1));
        return !done && done.Error() == ErrorCode::InvalidArgument;
    }));
    // 실패한 뒤에도 앞의 목록을 다시 계산할 수 있다.
    CHECK(rig.Query({Arm}, {ReferenceArm}));
    REQUIRE(rig.With([](SkeletalMeshComponent& c) noexcept {
        c.SetEnableAnimation(false);
        return true;
    }));
    CHECK(!rig.Query({Arm}, {}) && rig.lastError == ErrorCode::Unsupported);
    REQUIRE(rig.With([](SkeletalMeshComponent& c) noexcept {
        c.SetEnableAnimation(true);
        return true;
    }));
    REQUIRE(rig.SetMesh({}));
    CHECK(!rig.Query({Arm}, {}) && rig.lastError == ErrorCode::NotReady);
}

// 할당에 실패하면 다음 호출이 다시 준비한다. 같은 목록으로 다시 부르면 할당하지 않는다.
TEST(SkeletalMeshBoneQuery_Allocations) {
    TickRig rig;
    REQUIRE(rig.ready && rig.PlayMoving() &&
            rig.Apply(Attack, rig.Pose("Body", "DefaultSlot", PlayedRoot, PlayedArm)));
    rig.Use(true, Option::AlwaysTickPose);
    REQUIRE(!rig.Play(Attack).IsNull() && rig.Tick(HalfBlend));
    const float blended = PlayedRoot * 0.5f + (ClipArm(0.125f) + PlayedArm) * 0.5f;
    NFailAllocator& allocator = rig.fixture.worldAllocator;
    uint32 failures = 0;
    for (uint64 attempt = 1;; ++attempt) {
        allocator.FailOnAttempt(attempt);
        const bool done = rig.Query({Arm}, {blended});
        allocator.DisableFailure();
        if (done) {
            break;
        }

        REQUIRE(rig.lastError == ErrorCode::OutOfMemory);
        ++failures;
    }

    CHECK(failures >= 1);
    const uint64 before = allocator.Attempts();
    CHECK(rig.Query({Arm}, {blended}) && rig.Tick(0.0) && rig.Query({Arm}, {blended}));
    CHECK(allocator.Attempts() == before);
    CHECK(rig.Query({Root}, {PlayedRoot * 0.5f}));
}

} // namespace skeletal_mesh_visibility_tick_tests_file
} // namespace rocks::test
