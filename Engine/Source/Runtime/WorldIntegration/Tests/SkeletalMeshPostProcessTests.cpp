#include "AnimationPostProcessRig.h"

#include <Animation/Composition/CompositionBlendMode.h>

#include <Base/InitializerList.h>

// 컴포넌트의 후처리 그래프가 pose를 고친다(Docs/Design/AnimationGraph 19.9절): 재생 방식, 관성,
// 켜고 끄기, LOD, leader pose, 돌 수 없는 그래프.
namespace rocks::test {
namespace skeletal_mesh_post_process_tests_file {

using namespace graph_component_fixture;

constexpr float PlayedArm = 60.0f;
constexpr double PastNudge = 0.375;

PostSpec Eventful() noexcept {
    PostSpec spec;
    spec.withEvents = true;
    return spec;
}

// 재생하는 것이 없거나 단일 클립이나 그래프여도 그 pose를 고친다.
TEST(SkeletalMeshPostProcess_AfterEveryPlayMode) {
    PostRig rig;
    REQUIRE(rig.ready && !rig.IsPostPlaying() && rig.UsePost());
    CHECK(rig.IsPostPlaying() && rig.LoadedPost() != nullptr);
    CHECK(rig.IsArm(ReferenceArm + PostArm));
    REQUIRE(rig.Tick(ShortFrame));
    CHECK(rig.IsArm(ReferenceArm + PostArm));

    // 1초의 arm은 기준에서 30만큼 더 나가 있다.
    constexpr float HeldArm = ReferenceArm + 30.0f;
    REQUIRE(rig.HoldClip(1.0f) && rig.Tick(ShortFrame));
    CHECK(rig.IsArm(HeldArm + PostArm) && rig.IsMorph(ClipMorph));

    REQUIRE(rig.UseGraph() && rig.Tick(ShortFrame));
    CHECK(rig.IsArm(CalmArm + PostArm) && rig.IsPostPlaying());
    // 재생하던 것이 없어져도 남는다.
    REQUIRE(rig.SetGraph(AssetId{}) && rig.Tick(ShortFrame));
    CHECK(rig.IsArm(ReferenceArm + PostArm));
}

// 컴포지션과 컴포넌트의 관성이 끝난 pose를 고친다. 관성이 고친 pose에서 잇지 않는다.
TEST(SkeletalMeshPostProcess_AfterCompositionsAndInertia) {
    for (const bool usesGraph : {false, true}) {
        PostRig rig;
        const MutableComposition data = rig.Pose("DefaultGroup", "DefaultSlot", 0.0f, PlayedArm);
        REQUIRE(rig.ready && data);
        data->blendIn.mode = CompositionBlendMode::Inertial;
        const float before = usesGraph ? CalmArm : ReferenceArm;
        REQUIRE((usesGraph ? rig.UseGraph() : rig.HoldClip()) && rig.UsePost() &&
                rig.Apply(Attack, data) && rig.Tick(HalfBlend) && rig.Tick(HalfBlend));
        CHECK(rig.IsArm(before + PostArm));
        REQUIRE(!rig.Play(Attack).IsNull() && rig.Tick(HalfBlend));
        CHECK(rig.IsArm(Blended(before, PlayedArm) + PostArm));
        REQUIRE(rig.Tick(HalfBlend));
        CHECK(rig.IsArm(PlayedArm + PostArm));
    }
}

// 필요한 본만 물어도 고친 pose다. 참조 pose를 강제하면 돌지 않는다.
TEST(SkeletalMeshPostProcess_QueryAndReferencePose) {
    PostRig rig;
    REQUIRE(rig.ready && rig.UseGraph() && rig.UsePost() && rig.Tick(ShortFrame));
    CHECK(rig.With([](SkeletalMeshComponent& c) noexcept {
        constexpr uint16 Bones[] = {Arm};
        Transform3f at[1];
        return c.EvaluateAnimationBones(Bones, at).IsOk() &&
               Near(at[0].translation.x, CalmArm + PostArm, GraphTolerance);
    }));
    const auto force = [&](bool value) noexcept {
        return rig.With([&](SkeletalMeshComponent& c) noexcept {
            c.SetForceRefPose(value);
            return true;
        }) && rig.Tick(ShortFrame);
    };
    REQUIRE(force(true));
    CHECK(rig.IsReference());
    REQUIRE(force(false));
    CHECK(rig.IsArm(CalmArm + PostArm));
}

// 끄면 다음에 계산하는 pose부터 그대로 보이고, 켜면 처음부터 시작한다.
TEST(SkeletalMeshPostProcess_EnablingRestarts) {
    PostRig rig;
    const MutableGraph post = rig.NewPost(Eventful());
    REQUIRE(rig.ready && rig.UseGraph() && rig.UsePost(post) && rig.Tick(PastNudge));
    CHECK(rig.CountOf(Phase::Triggered, "nudge") == 1);
    REQUIRE(rig.EnablePost(false));
    CHECK(!rig.IsPostPlaying() && rig.LoadedPost() == nullptr);
    CHECK(rig.IsArm(CalmArm + PostArm));
    REQUIRE(rig.Tick(0.0));
    CHECK(rig.IsArm(CalmArm));
    // 꺼 둔 동안에는 자료를 받지 않는다.
    CHECK(rig.ApplyPostError(post) == ErrorCode::InvalidArgument);

    REQUIRE(rig.EnablePost(true) && rig.ApplyPost(post));
    CHECK(rig.IsPostPlaying() && rig.IsArm(CalmArm + PostArm));
    // 이어 갔으면 0.75초라 다시 지나지 않는다.
    REQUIRE(rig.Tick(PastNudge));
    CHECK(rig.CountOf(Phase::Triggered, "nudge") == 2);
}

// 컴포넌트와 메시의 한계 가운데 하나라도 넘으면 멈추고, 돌아오면 이어 간다.
TEST(SkeletalMeshPostProcess_LodPauses) {
    constexpr uint32 LodCount = 3;
    constexpr int32 Detailed = 1;
    constexpr int32 Coarse = 2;
    for (const bool limitsMesh : {false, true}) {
        PostRig rig;
        const MutableGraph post = rig.NewPost(Eventful());
        REQUIRE(rig.ready && rig.UseMeshPost(PostAsset, limitsMesh ? Detailed : -1, LodCount) &&
                rig.ApplyPost(post) && rig.UseGraph() &&
                (limitsMesh || rig.SetPostMaxLod(Detailed)));
        REQUIRE(rig.TickAtLod(Detailed, PastNudge));
        CHECK(rig.IsArm(CalmArm + PostArm) && rig.CountOf(Phase::Triggered, "nudge") == 1);
        REQUIRE(rig.TickAtLod(Coarse, 0.25));
        CHECK(rig.IsArm(CalmArm) && rig.IsPostPlaying());
        CHECK(rig.CountOf(Phase::Began, "hold") == 0);
        // 0.625초가 된다.
        REQUIRE(rig.TickAtLod(Detailed, 0.25));
        CHECK(rig.IsArm(CalmArm + PostArm));
        CHECK(rig.CountOf(Phase::Triggered, "nudge") == 1 &&
              rig.CountOf(Phase::Began, "hold") == 1);
    }

    PostRig rig;
    CHECK(rig.With([](SkeletalMeshComponent& c) noexcept {
        return ErrorOf(c.SetPostProcessMaxLod(-2)) == ErrorCode::InvalidArgument &&
               c.PostProcessMaxLod() == -1;
    }));
    // 한계를 넘은 LOD에서 시작하면 갱신한 적이 없어 입력을 그대로 보인다.
    REQUIRE(rig.ready && rig.UseMeshPost({}, -1, LodCount) && rig.UseGraph() &&
            rig.TickAtLod(Coarse, ShortFrame) && rig.SetPostMaxLod(Detailed) && rig.UsePost());
    CHECK(rig.IsPostPlaying() && rig.IsArm(CalmArm));
    REQUIRE(rig.SetPostMaxLod(-1) && rig.Tick(ShortFrame));
    CHECK(rig.IsArm(CalmArm + PostArm));
}

// 다른 컴포넌트의 pose를 따르는 동안에는 멈춘다. 준 값은 남는다.
TEST(SkeletalMeshPostProcess_LeaderPose) {
    PostRig rig;
    REQUIRE(rig.ready && rig.UseGraph() && rig.Set("Speed", 1.0f) && rig.Tick(0.0));
    const ObjectHandle leader = rig.component;
    const MutableGraph post = rig.NewPost();
    rig.component = rig.fixture.AddMesh();
    REQUIRE(!rig.component.IsNull() && rig.SetMesh(HeroAsset) && rig.ApplyMesh(HeroAsset));
    REQUIRE(rig.UseGraph() && rig.UsePost(post) && rig.Set(PostStrength, 0.5f) &&
            rig.Tick(ShortFrame));
    CHECK(rig.IsArm(CalmArm + PostArm * 0.5f));
    const auto follow = [&](ObjectHandle target) noexcept {
        return rig.With([&](SkeletalMeshComponent& c) noexcept {
            return c.SetLeaderPoseComponent(target).IsOk();
        });
    };
    REQUIRE(follow(leader) && rig.Tick(ShortFrame));
    CHECK(!rig.IsPostPlaying() && rig.LoadedPost() == nullptr && rig.IsArm(FastestArm));
    CHECK(rig.ApplyPostError(post) == ErrorCode::InvalidArgument);
    CHECK(rig.HasFloat(PostStrength, 0.5f));
    CHECK(rig.RequestError("PostProcess/Go") == ErrorCode::NotReady);
    REQUIRE(follow({}) && rig.ApplyPost(post) && rig.Tick(ShortFrame));
    CHECK(rig.IsArm(CalmArm + PostArm * 0.5f));
}

// 주 그래프와 같은 그래프는 두 번 적용하지 않는다. 주 그래프를 재생하지 않으면 돈다.
TEST(SkeletalMeshPostProcess_NotTheMainGraph) {
    PostRig rig;
    const MutableGraph same = rig.NewPost({}, GraphAsset);
    REQUIRE(rig.ready && same && rig.UseGraph() && rig.SetPost(GraphAsset));
    CHECK(!rig.IsPostPlaying() && rig.ApplyPostError(same) == ErrorCode::InvalidArgument);
    CHECK(rig.RequestError("PostProcess/Go") == ErrorCode::NotReady);
    REQUIRE(rig.UseGraph(rig.NewGraph(), OtherGraphAsset) && rig.ApplyPost(same) &&
            rig.Tick(ShortFrame));
    CHECK(rig.IsPostPlaying() && rig.IsArm(CalmArm + PostArm));
    REQUIRE(rig.UseGraph() && rig.Tick(ShortFrame));
    CHECK(!rig.IsPostPlaying() && rig.IsArm(CalmArm));
    REQUIRE(rig.SetPlayMode(AnimationMode::AnimationSingleNode) && rig.ApplyPost(same) &&
            rig.Tick(ShortFrame));
    CHECK(rig.IsPostPlaying() && rig.IsArm(ReferenceArm + PostArm));
}

// 입력 pose가 하나가 아니거나 스켈레톤이 다르면 한 번 알리고 돌리지 않는다.
TEST(SkeletalMeshPostProcess_GraphsThatCannotPlay) {
    GraphLogCapture capture;
    PostRig rig;
    REQUIRE(capture.ready && rig.ready && rig.UseGraph());
    uint32 reported = 0;
    for (const uint32 inputs : {0u, 2u}) {
        PostSpec spec;
        spec.inputs = inputs;
        REQUIRE(rig.UsePost(spec) && rig.Tick(ShortFrame) && rig.Tick(ShortFrame));
        CHECK(!rig.IsPostPlaying() && rig.IsArm(CalmArm));
        CHECK(capture.Pumped().badPostInputs == ++reported);
    }

    PostSpec foreign;
    foreign.skeleton = ForeignSkeleton;
    REQUIRE(rig.UsePost(foreign) && rig.Tick(ShortFrame) && rig.Tick(ShortFrame));
    CHECK(!rig.IsPostPlaying() && rig.IsArm(CalmArm) && capture.Pumped().notPlayed == 1);
    // 고친 새 판은 바로 돈다.
    REQUIRE(rig.UsePost());
    CHECK(rig.IsPostPlaying() && rig.IsArm(CalmArm + PostArm));
}

// 할 수 없는 일이 있는 그래프는 한 번 알리고 돌린다.
TEST(SkeletalMeshPostProcess_WarnsOnce) {
    GraphLogCapture capture;
    PostRig rig;
    PostSpec slotted;
    slotted.hasSlot = true;
    REQUIRE(capture.ready && rig.ready && rig.UseGraph() && rig.UsePost(slotted) &&
            rig.Tick(ShortFrame) && rig.Tick(ShortFrame));
    CHECK(rig.IsArm(CalmArm + PostArm) && capture.Pumped().slotInPost == 1);

    PostSpec switching;
    switching.switches = true;
    REQUIRE(rig.UsePost(switching) && rig.Tick(ShortFrame));
    CHECK(rig.IsArm(CalmArm + PostArm) && capture.Pumped().inertiaInPost == 0);
    // 이어 줄 곳이 없어 바로 바뀐다.
    REQUIRE(rig.Set("PostProcess/Flag", true) && rig.Tick(ShortFrame));
    CHECK(rig.IsArm(CalmArm + OtherPostArm) && capture.Pumped().inertiaInPost == 1);
    REQUIRE(rig.Set("PostProcess/Flag", false) && rig.Tick(ShortFrame));
    CHECK(rig.IsArm(CalmArm + PostArm) && capture.Pumped().inertiaInPost == 1);
    CHECK(capture.Pumped().slotInPost == 1);
}

// 애니메이션을 끄면 주 재생과 함께 멈추고, 켜면 이어 간다. 꺼진 동안 온 그래프는 켤 때 시작한다.
TEST(SkeletalMeshPostProcess_AnimationDisabled) {
    PostRig rig;
    REQUIRE(rig.ready && rig.UseGraph() && rig.UsePost(Eventful()) && rig.Tick(0.1875) &&
            rig.Enable(false) && rig.Tick(0.5));
    CHECK(rig.IsPostPlaying() && rig.recorder.seen.IsEmpty());
    REQUIRE(rig.Enable(true) && rig.Tick(0.125));
    CHECK(rig.CountOf(Phase::Triggered, "nudge") == 1 && rig.IsArm(CalmArm + PostArm));

    PostSpec other;
    other.arm = OtherPostArm;
    REQUIRE(rig.Enable(false) && rig.UsePost(rig.NewPost(other, OtherPostAsset)));
    CHECK(!rig.IsPostPlaying() && rig.LoadedPost() != nullptr);
    REQUIRE(rig.Enable(true) && rig.Tick(ShortFrame));
    CHECK(rig.IsPostPlaying() && rig.IsArm(CalmArm + OtherPostArm));
}

// 같은 에셋의 새 판이 오면 앞 판의 구간을 끝내고 처음부터 시작한다. 준 값은 남는다. 같은 자료가
// 다시 오면 이어 간다.
TEST(SkeletalMeshPostProcess_NewVersion) {
    constexpr float HalfStrength = 0.5f;
    PostRig rig;
    const MutableGraph first = rig.NewPost(Eventful());
    REQUIRE(rig.ready && rig.UseGraph() && rig.UsePost(first) &&
            rig.Set(PostStrength, HalfStrength) && rig.Tick(0.5625));
    CHECK(rig.IsArm(CalmArm + PostArm * HalfStrength));
    CHECK(rig.CountOf(Phase::Triggered, "nudge") == 1 && rig.CountOf(Phase::Began, "hold") == 1);
    REQUIRE(rig.ApplyPost(first));
    CHECK(rig.CountOf(Phase::Ended, "hold") == 0);

    PostSpec edited = Eventful();
    edited.arm = OtherPostArm;
    const MutableGraph second = rig.NewPost(edited);
    REQUIRE(rig.ApplyPost(second));
    CHECK(rig.IsPostPlaying() && rig.LoadedPost() == second.Get());
    CHECK(rig.CountOf(Phase::Ended, "hold") == 1);
    REQUIRE(rig.Tick(PastNudge));
    CHECK(rig.IsArm(CalmArm + OtherPostArm * HalfStrength));
    CHECK(rig.CountOf(Phase::Triggered, "nudge") == 2 && rig.CountOf(Phase::Began, "hold") == 1);
}

// 갱신이나 평가에 실패한 프레임에는 받은 pose를 그대로 보이고, 다음 프레임에 다시 적용한다.
TEST(SkeletalMeshPostProcess_FailedFrame) {
    constexpr uint64 MaxAttempts = 64;
    uint64 failures = 0;
    bool finished = false;
    for (uint64 attempt = 1; attempt <= MaxAttempts && !finished; ++attempt) {
        PostRig rig;
        PostSpec slotted;
        slotted.hasSlot = true;
        // 재생하는 것이 없어 할당은 후처리의 것이다. Slot 노드의 몫을 적는 둘째 배열은 시작한 뒤의
        // 첫 Tick에 잡는다.
        REQUIRE(rig.ready && rig.UsePost(slotted));
        NFailAllocator& allocator = rig.fixture.worldAllocator;
        allocator.FailOnAttempt(attempt);
        const bool ticked = rig.Tick(ShortFrame);
        finished = allocator.Attempts() < attempt;
        allocator.DisableFailure();
        REQUIRE(ticked && rig.IsPostPlaying());
        if (rig.IsArm(ReferenceArm)) {
            ++failures;
        } else {
            CHECK(rig.IsArm(ReferenceArm + PostArm));
        }

        REQUIRE(rig.Tick(ShortFrame));
        CHECK(rig.IsArm(ReferenceArm + PostArm));
    }

    CHECK(finished && failures > 0);
}

} // namespace skeletal_mesh_post_process_tests_file
} // namespace rocks::test
