#include "GivenPoseRig.h"

#include <Animation/Composition/CompositionBlendMode.h>
#include <Core/Text/StringBuilder.h>

#include <Base/InitializerList.h>

// 다른 컴포넌트가 준 pose를 메시가 쓴다(Docs/Design/ControlRig 12.4절): 재생하던 것을 끝내기, 오류,
// 그동안의 요청, 놓은 뒤의 재생.
namespace rocks::test {
namespace skeletal_mesh_given_pose_tests_file {

using namespace given_pose_fixture;
using Phase = ClipEventPhase;

enum class Playing : uint8 {
    Nothing,
    SingleClip,
    Graph,
    Composition
};

constexpr float PlayedMorph = 0.5f;
// step은 0.25초, swing은 0.5–0.75초다.
constexpr double InSwing = 0.6;

bool Start(PlayRig& rig, Playing playing) noexcept {
    switch (playing) {
    case Playing::Nothing:
        return rig.ready;
    case Playing::SingleClip:
        return rig.ready && rig.HoldClip(1.0f);
    case Playing::Graph:
        return rig.ready && rig.UseGraph();
    case Playing::Composition:
        return rig.ready &&
               rig.Apply(Attack, rig.Pose("Body", "DefaultSlot", 0.0f, PlayedArm, PlayedMorph)) &&
               !rig.Play(Attack).IsNull();
    }

    return false;
}

// 무엇을 재생하고 있었든 그것을 끝내고 받은 pose를 보인다. 주기 전에는 보이던 pose가 남는다.
TEST(SkeletalMeshGivenPose_ReplacesEveryPlayback) {
    for (const Playing playing :
         {Playing::Nothing, Playing::SingleClip, Playing::Graph, Playing::Composition}) {
        PlayRig rig;
        REQUIRE(Start(rig, playing) && rig.Tick(0.5));
        const float shown = rig.ArmX();
        REQUIRE(rig.Take());
        CHECK(rig.ArmX() == shown);
        CHECK(rig.With([](SkeletalMeshComponent& c) noexcept {
            return !c.IsPlaying() && !c.IsAnimationGraphPlaying() && c.CurrentClip().IsNull() &&
                   !c.IsShowingAnimationCompositions();
        }));

        REQUIRE(rig.Give());
        CHECK(rig.ArmX() == shown);
        REQUIRE(rig.Tick(Step));
        CHECK(rig.IsGiven());
        // 다시 주지 않으면 그대로다.
        REQUIRE(rig.Tick(Step) && rig.Tick(Step));
        CHECK(rig.IsGiven());
        REQUIRE(rig.Give(0.0f, 50.0f, 0.75f) && rig.Tick(0.0));
        CHECK(rig.IsPose(0.0f, 50.0f) && rig.IsMorph(0.75f));
    }
}

// 잡고 주지 않으면 다음 갱신에서 참조 pose가 된다.
TEST(SkeletalMeshGivenPose_ReferencePoseUntilGiven) {
    PlayRig rig;
    REQUIRE(Start(rig, Playing::SingleClip) && rig.Tick(Step) && !rig.IsReference());
    REQUIRE(rig.Take() && rig.Tick(Step));
    CHECK(rig.IsReference() && rig.IsMorph(0.0f));
    REQUIRE(rig.Give() && rig.Tick(Step));
    CHECK(rig.IsGiven());
}

TEST(SkeletalMeshGivenPose_Rules) {
    PlayRig rig;
    REQUIRE(rig.ready);
    const ObjectHandle other = rig.fixture.AddMesh();
    REQUIRE(!other.IsNull());
    CHECK(rig.TakeError(ObjectHandle{}) == ErrorCode::InvalidArgument);
    CHECK(rig.TakeError(rig.component) == ErrorCode::InvalidArgument);
    CHECK(rig.GiveError(rig.source, 0.0f, 0.0f) == ErrorCode::StaleHandle);
    CHECK(rig.GiveError(ObjectHandle{}, 0.0f, 0.0f) == ErrorCode::StaleHandle);
    CHECK(rig.Source().IsNull());

    // 같은 쪽이 다시 잡아도 준 pose가 남는다.
    REQUIRE(rig.Take() && rig.Give() && rig.Take() && rig.Tick(Step));
    CHECK(rig.IsGiven());
    CHECK(rig.TakeError(other) == ErrorCode::AlreadyExists);
    CHECK(rig.GiveError(other, 0.0f, 0.0f) == ErrorCode::StaleHandle);
    for (const uint32 bones : {0u, 1u, 3u}) {
        CHECK(rig.GiveError(rig.source, 0.0f, 0.0f, GivenMorph, bones) ==
              ErrorCode::InvalidArgument);
    }

    // 주는 쪽이 아니면 놓지 못한다.
    REQUIRE(rig.Edit([&](SkeletalMeshComponent& c) noexcept {
        c.ReleasePose(other);
        c.ReleasePose(ObjectHandle{});
    }));
    CHECK(rig.Source() == rig.source);
    REQUIRE(rig.Tick(Step));
    CHECK(rig.IsGiven());

    REQUIRE(rig.Release());
    CHECK(rig.Source().IsNull() && rig.IsReference());
    CHECK(rig.TakeError(other) == ErrorCode::None);
    // 놓지 않고 없어진 쪽은 자리를 막지 않는다.
    REQUIRE(rig.fixture.world->DestroyComponent(other));
    CHECK(rig.TakeError(rig.source) == ErrorCode::None);
    CHECK(rig.Source() == rig.source);
}

// 메시가 아직 없으면 잡지 못한다.
TEST(SkeletalMeshGivenPose_NeedsAMesh) {
    PlayRig rig;
    REQUIRE(rig.ready);
    rig.component = rig.fixture.AddMesh();
    REQUIRE(!rig.component.IsNull());
    CHECK(rig.TakeError(rig.source) == ErrorCode::NotReady);
    REQUIRE(rig.SetMesh(HeroAsset) && rig.ApplyMesh(HeroAsset));
    CHECK(rig.TakeError(rig.source) == ErrorCode::None);
}

// 구간 이벤트와 컴포지션의 끝은 한 번 나고, 그 뒤에는 나지 않는다.
TEST(SkeletalMeshGivenPose_EndsEventsOnce) {
    for (const bool usesGraph : {false, true}) {
        PlayRig rig;
        GraphSpec spec;
        spec.withEvents = true;
        const MutableComposition data = rig.Pose("Body", "OtherSlot", 0.0f, PlayedArm);
        REQUIRE(rig.ready && data && rig.AddEvent(data, "trail", 0.25f, 1.25f, false));
        REQUIRE((usesGraph ? rig.UseGraph(spec) : rig.PlayMoving(true)) && rig.Apply(Attack, data));
        const Handle played = rig.Play(Attack);
        REQUIRE(!played.IsNull() && rig.Tick(InSwing));
        REQUIRE(rig.CountOf(Phase::Began, "swing") == 1 && rig.CountOf(Phase::Ended, "swing") == 0);
        REQUIRE(rig.Take());
        CHECK(rig.CountOf(Phase::Ended, "swing") == 1);
        CHECK(rig.recorder.Has(Fired(played, Phase::Ended, rig.N("trail"))));
        CHECK(rig.recorder.Has(Change(played, Kind::Ended, true)) && rig.recorder.Has(AllEnded()));
        const usize seen = rig.recorder.seen.Size();
        REQUIRE(rig.Give() && rig.Tick(InSwing) && rig.Tick(InSwing));
        CHECK(rig.recorder.seen.Size() == seen);
    }
}

// 재생하라는 요청은 거절하고, 방식과 그래프를 바꾸는 것은 적어 두었다가 놓은 뒤에 쓴다.
TEST(SkeletalMeshGivenPose_RequestsWhileTaken) {
    PlayRig rig;
    const MutableComposition data = rig.Pose("Body", "DefaultSlot", 0.0f, PlayedArm);
    REQUIRE(Start(rig, Playing::Graph) && data && rig.Take() && rig.Give() && rig.Tick(Step));
    REQUIRE(rig.Apply(Attack, data));
    CHECK(rig.PlayError(Attack) == ErrorCode::Unsupported);
    SoftObjectRef<AnimationAsset> clip(rig.fixture.allocator);
    REQUIRE(clip.TryAssign(ClipAsset, {}));
    REQUIRE(rig.Edit([&](SkeletalMeshComponent& c) noexcept {
        CHECK(ErrorOf(c.PlayAnimation(clip, true)) == ErrorCode::Unsupported);
        CHECK(c.AnimationMode() == AnimationMode::AnimationGraph);
        CHECK(ErrorOf(c.RequestAnimationTransition(rig.N("Go"))) == ErrorCode::NotReady);
        c.Play(true);
        CHECK(!c.IsPlaying());
    }));
    REQUIRE(rig.SetPlayMode(AnimationMode::AnimationSingleNode) && rig.Tick(Step));
    CHECK(rig.IsGiven());
    REQUIRE(rig.SetGraph(GraphAsset) && rig.Tick(Step));
    CHECK(rig.IsGiven() && !rig.IsGraphPlaying());
    // 늦게 끝난 로드는 받지 않는다.
    CHECK(rig.ApplyGraphError(rig.NewGraph()) == ErrorCode::InvalidArgument);
    // 파라미터는 기억한다.
    REQUIRE(rig.Set("Speed", 1.0f));

    // morph 가중치는 skinning과 함께 다음 Tick에 쓴다.
    REQUIRE(rig.Release());
    CHECK(rig.IsReference());
    REQUIRE(rig.Tick(Step));
    CHECK(rig.IsReference() && rig.IsMorph(0.0f));
    REQUIRE(rig.ApplyGraphError(rig.NewGraph()) == ErrorCode::None && rig.Tick(Step));
    CHECK(rig.IsArm(graph_component_fixture::FastestArm));
    CHECK(!rig.Play(Attack).IsNull());
}

// 놓으면 저장한 설정으로 처음부터 재생한다.
TEST(SkeletalMeshGivenPose_ReleaseStartsOver) {
    PlayRig rig;
    const auto clip =
        mesh_fixture::MakeAnimatedClip(rig.fixture.allocator, rig.assets.skeleton, rig.N("m0"));
    SoftObjectRef<AnimationAsset> reference(rig.fixture.allocator);
    REQUIRE(rig.ready && clip && reference.TryAssign(ClipAsset, {}));
    const auto apply = [&]() noexcept {
        return rig.With([&](SkeletalMeshComponent& c) noexcept {
            return c.ApplyLoadedClip(ClipAsset, clip).IsOk();
        });
    };
    constexpr float StartSeconds = 0.25f;
    REQUIRE(rig.With([&](SkeletalMeshComponent& c) noexcept {
        return c.OverrideAnimationData(reference, true, true, StartSeconds, 1.0f).IsOk();
    }));
    REQUIRE(apply() && rig.Tick(0.5) && rig.ClipTime() == StartSeconds + 0.5f);
    REQUIRE(rig.Take() && rig.Give() && rig.Tick(0.5));
    CHECK(rig.IsGiven() && rig.ClipTime() == 0.0f);
    REQUIRE(rig.Release() && apply());
    CHECK(rig.ClipTime() == StartSeconds);
    CHECK(rig.IsArm(ReferenceArm + 30.0f * StartSeconds));
    REQUIRE(rig.Tick(Step));
    CHECK(rig.ClipTime() == StartSeconds + static_cast<float>(Step));
}

// 끝을 받은 처리기가 자리를 놓거나 재생을 시작하려 해도 상태가 어긋나지 않는다.
TEST(SkeletalMeshGivenPose_HandlersInsideTake) {
    for (const bool releases : {false, true}) {
        PlayRig rig;
        GraphSpec spec;
        spec.withEvents = true;
        const MutableComposition data = rig.Pose("Body", "DefaultSlot", 0.0f, PlayedArm);
        REQUIRE(rig.ready && data && rig.UseGraph(spec) && rig.Apply(Attack, data) &&
                rig.Tick(InSwing));
        SoftObjectRef<AnimationComposition> reference(rig.fixture.allocator);
        REQUIRE(reference.TryAssign(CompositionId(Attack), {}));
        uint32 ended = 0;
        ErrorCode played = ErrorCode::None;
        auto act = [&](SkeletalMeshComponent& c, const SkeletalMeshClipEvent& event) noexcept {
            if (event.phase != Phase::Ended) {
                return;
            }

            ++ended;
            CHECK(c.PoseSource() == rig.source);
            played = ErrorOf(c.PlayAnimationComposition(reference, {}));
            if (releases) {
                c.ReleasePose(rig.source);
            }
        };
        REQUIRE(rig.OnEvent(act));
        CHECK(rig.TakeError(rig.source) == (releases ? ErrorCode::StaleHandle : ErrorCode::None));
        CHECK(ended == 1 && played == ErrorCode::Unsupported);
        CHECK(rig.Source().IsNull() == releases);
        CHECK(rig.GiveError(rig.source, GivenRoot, GivenArm) ==
              (releases ? ErrorCode::StaleHandle : ErrorCode::None));
        REQUIRE(rig.Tick(Step));
        CHECK(releases ? rig.IsReference() : rig.IsGiven());
    }
}

// 할당에 실패하면 하던 재생을 계속하거나 앞서 준 pose가 남는다.
TEST(SkeletalMeshGivenPose_Allocations) {
    uint32 takeFailures = 0;
    uint32 giveFailures = 0;
    for (uint64 attempt = 1;; ++attempt) {
        PlayRig rig;
        REQUIRE(Start(rig, Playing::Graph) && rig.Tick(Step) && rig.IsArm(CalmArm));
        NFailAllocator& allocator = rig.fixture.worldAllocator;
        allocator.FailOnAttempt(attempt);
        const ErrorCode error = rig.TakeError(rig.source);
        allocator.DisableFailure();
        if (error == ErrorCode::None) {
            break;
        }

        ++takeFailures;
        CHECK(error == ErrorCode::OutOfMemory && rig.Source().IsNull() && rig.IsGraphPlaying());
        REQUIRE(rig.Tick(Step));
        CHECK(rig.IsArm(CalmArm));
    }

    for (uint64 attempt = 1;; ++attempt) {
        PlayRig rig;
        REQUIRE(rig.ready && rig.Take() && rig.Give(GivenRoot, GivenArm, -1.0f));
        NFailAllocator& allocator = rig.fixture.worldAllocator;
        allocator.FailOnAttempt(attempt);
        const ErrorCode error = rig.GiveError(rig.source, 0.0f, 50.0f);
        allocator.DisableFailure();
        if (error == ErrorCode::None) {
            break;
        }

        ++giveFailures;
        CHECK(error == ErrorCode::OutOfMemory);
        REQUIRE(rig.Tick(Step));
        CHECK(rig.IsPose(GivenRoot, GivenArm) && rig.IsMorph(0.0f));
    }

    // 자리 하나와, 커브가 늘 때의 버퍼 하나다.
    CHECK(takeFailures == 1 && giveFailures == 1);
}

// 디버그 글은 주는 쪽을 적고 재생하지 않는 것을 적지 않는다.
TEST(SkeletalMeshGivenPose_Describes) {
    PlayRig rig;
    REQUIRE(Start(rig, Playing::Graph) && rig.Take());
    const auto has = [&](StringView text) noexcept {
        StringBuilder<4096> out(rig.fixture.allocator);
        return rig.With([&](SkeletalMeshComponent& c) noexcept {
            return c.DescribeAnimation(out).IsOk();
        }) && out.View().Contains(text);
    };
    CHECK(has("Pose given by: ") && !has("Animation graph"));
    REQUIRE(rig.Release());
    CHECK(!has("Pose given by: ") && has("Animation graph"));
}

} // namespace skeletal_mesh_given_pose_tests_file
} // namespace rocks::test
