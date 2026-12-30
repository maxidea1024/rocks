#include "AttributeFollow.h"

#include <Core/Text/NamePool.h>

#include <Base/InitializerList.h>

// 스켈레탈 메시가 재생하는 모든 길에서 애니메이션 속성이 자세와 함께 나온다
// (Docs/Design/AnimationRuntime 10.4절).
namespace rocks::test {
namespace skeletal_mesh_attribute_tests_file {

using namespace attribute_follow;
using blend_component_fixture::ArmAt;
using blend_component_fixture::SlowArm;
using graph_component_fixture::FastestArm;
using graph_component_fixture::MutableGraph;
using graph_component_fixture::SwitchSeconds;

void SetCurveEvaluation(AttributeRig& rig, bool isOn) noexcept {
    CHECK(
        rig.Edit([&](SkeletalMeshComponent& c) noexcept { c.SetAllowAnimCurveEvaluation(isOn); }));
}

// 그래프의 모든 클립에 Follow를 넣는다.
MutableGraph Following(AttributeRig& rig, MutableGraph graph) noexcept {
    bool filled = static_cast<bool>(graph);
    if (graph) {
        for (const SharedAnimationClip& clip : graph->clips) {
            filled = filled && AddFollow(rig, EditClip(clip));
        }
    }

    return filled ? Move(graph) : MutableGraph{};
}

TEST(SkeletalMeshAttribute_SingleClip) {
    AttributeRig rig;
    REQUIRE(rig.ready && rig.AttributeCount() == 0);
    REQUIRE(rig.PlayFollowing() && rig.Tick(0.5));
    CHECK(rig.AttributeCount() == 2 && rig.Shown(Arm) != ReferenceArm && rig.FollowsPose());
    REQUIRE(rig.Tick(Step));
    CHECK(rig.FollowsPose());

    // 커브의 평가를 끄면 커브만 없어진다.
    SetCurveEvaluation(rig, false);
    REQUIRE(rig.Tick(Step));
    CHECK(rig.CurveCount() == 0 && rig.AttributeCount() == 2 && rig.FollowsPose());
    SetCurveEvaluation(rig, true);
    REQUIRE(rig.Tick(Step));
    CHECK(rig.CurveCount() == 1 && rig.FollowsPose());

    // 참조 pose로 돌아가면 남지 않는다.
    REQUIRE(rig.Edit([](SkeletalMeshComponent& c) noexcept { c.SetForceRefPose(true); }) &&
            rig.Tick(Step));
    CHECK(rig.IsReference() && rig.AttributeCount() == 0);
}

TEST(SkeletalMeshAttribute_BlendSpace) {
    AttributeRig rig;
    const auto blend = rig.NewBlend();
    REQUIRE(rig.ready && blend && AddFollow(rig, rig.ClipOf(blend, 0)) &&
            AddFollow(rig, rig.ClipOf(blend, 1)) && rig.PlayBlend(blend, 0.25f));
    for (const float input : {0.25f, 0.75f, 1.0f, 0.0f}) {
        REQUIRE(rig.SetInput(input) && rig.Tick(Step));
        CHECK(Near(rig.Shown(Arm), ArmAt(input), FollowTolerance) && rig.FollowsPose());
    }

    // 표본 하나만 가지면 다른 쪽은 기본값이다.
    rig.ClipOf(blend, 1).playback.attributes.Clear();
    REQUIRE(rig.PlayBlend(blend, 0.25f) && rig.Tick(Step));
    CHECK(Near(rig.Shown(Arm), 0.75f * SlowArm, FollowTolerance));
}

// 온몸을 덮는 슬롯이 나타나고 사라지는 동안에도 자세를 따른다.
TEST(SkeletalMeshAttribute_WholeBodySlot) {
    AttributeRig rig;
    REQUIRE(rig.ready && rig.PlayFollowing() && rig.Tick(Step) &&
            rig.Apply(Attack, rig.Following("DefaultSlot", 4.0f, 60.0f, 0.5f)) &&
            !rig.Play(Attack).IsNull());
    for (uint32 tick = 0; tick < 20; ++tick) {
        REQUIRE(rig.Tick(Step));
        CHECK(rig.AttributeCount() == 2 && rig.FollowsPose());
    }

    // 커브를 끄면 속성만 나온다.
    REQUIRE(!rig.Play(Attack).IsNull());
    SetCurveEvaluation(rig, false);
    REQUIRE(rig.Tick(0.5 * Step));
    CHECK(rig.CurveCount() == 0 && rig.FollowsPose());
}

// 가지만 덮는 레이어는 그 밖의 본에 바탕의 속성을 남긴다.
TEST(SkeletalMeshAttribute_BranchSlot) {
    for (const int32 depth : {0, 4}) {
        AttributeRig rig;
        REQUIRE(rig.ready && rig.PlayFollowing() && rig.SetLayers({{"UpperSlot", "arm", depth}}) &&
                rig.Apply(Attack, rig.Following("UpperSlot", 4.0f, 60.0f)) &&
                !rig.Play(Attack).IsNull());
        for (uint32 tick = 0; tick < 4; ++tick) {
            REQUIRE(rig.Tick(Step));
            CHECK(rig.AttributeCount() == 2 && rig.FollowsPose());
            CHECK(rig.Shown(Root) == 0.0f);
        }

        // 다 덮어도 root에는 바탕의 것이 있다.
        CHECK(depth != 0 || Near(rig.Shown(Arm), 60.0f, FollowTolerance));
    }
}

TEST(SkeletalMeshAttribute_AdditiveSlot) {
    AttributeRig rig;
    const MutableComposition data = rig.Pose("Body", "DefaultSlot", 1.0f, ReferenceArm + 8.0f);
    REQUIRE(rig.ready && data && AddFollow(rig, EditClip(data->clips[0]), -ReferenceArm));
    EditClip(data->clips[0]).additiveType = AdditiveType::LocalSpace;
    EditClip(data->clips[0]).additiveBasePose = AdditiveBasePose::RefPose;
    data->tracks[0].additiveType = AdditiveType::LocalSpace;
    REQUIRE(rig.PlayFollowing() && rig.Apply(Attack, data) && !rig.Play(Attack).IsNull());
    for (uint32 tick = 0; tick < 4; ++tick) {
        REQUIRE(rig.Tick(Step));
        CHECK(rig.FollowsPose());
    }

    CHECK(Near(rig.Shown(Root), 1.0f, FollowTolerance));
}

// 슬롯이 바탕을 다 가리면 바탕을 계산하지 않는다. 그때 앞의 LOD에만 있던 본의 속성이 남지 않는다.
TEST(SkeletalMeshAttribute_DropsBonesOfOtherLods) {
    for (const bool isCovered : {false, true}) {
        AttributeRig rig;
        constexpr bool RootOnlyLastLod = true;
        REQUIRE(rig.assets.AllowEveryLod());
        auto mesh =
            rig.assets.ReadWithLods(rig.fixture.allocator, 2, 0, SkeletonAsset, RootOnlyLastLod);
        REQUIRE(rig.ready && mesh && rig.With([&](SkeletalMeshComponent& c) noexcept {
            return c.ApplyLoadedSkinnedMesh(HeroAsset, mesh).IsOk();
        }));
        REQUIRE(rig.PlayFollowing() && rig.TickAtLod(0, Step));
        if (isCovered) {
            REQUIRE(rig.Apply(Attack, rig.Following("DefaultSlot", 4.0f, 60.0f)) &&
                    !rig.Play(Attack).IsNull() && rig.Tick(0.5));
        }

        REQUIRE(rig.AttributeCount() == 2 && rig.FollowsPose());
        REQUIRE(rig.TickAtLod(1, Step));
        CHECK(rig.AttributeCount() == 1 && rig.Shown(Root) == (isCovered ? 4.0f : 0.0f));
        REQUIRE(rig.TickAtLod(0, Step));
        CHECK(rig.AttributeCount() == 2 && rig.FollowsPose());
    }
}

TEST(SkeletalMeshAttribute_AnimationGraph) {
    AttributeRig rig;
    REQUIRE(rig.ready && rig.UseGraph(Following(rig, rig.NewGraph())) && rig.Set("Speed", 0.25f) &&
            rig.Tick(Step));
    CHECK(Near(rig.Shown(Arm), 0.75f * CalmArm + 0.25f * FastestArm, FollowTolerance) &&
          rig.FollowsPose());
    // 그래프의 Slot 노드와 후처리까지 지난다.
    REQUIRE(rig.Apply(Attack, rig.Following("DefaultSlot", 4.0f, 60.0f)) &&
            !rig.Play(Attack).IsNull() && rig.UsePost(Following(rig, rig.NewPost())));
    for (uint32 tick = 0; tick < 4; ++tick) {
        REQUIRE(rig.Tick(Step));
        CHECK(rig.AttributeCount() == 2 && rig.FollowsPose());
    }

    SetCurveEvaluation(rig, false);
    REQUIRE(rig.Tick(Step));
    CHECK(rig.CurveCount() == 0 && rig.FollowsPose());
}

// 후처리는 고치기 전의 속성을 받아 고친다. 매 프레임 고쳐도 쌓이지 않는다.
TEST(SkeletalMeshAttribute_PostProcess) {
    AttributeRig rig;
    REQUIRE(rig.ready && rig.PlayFollowing() && rig.UsePost(Following(rig, rig.NewPost())));
    for (uint32 tick = 0; tick < 6; ++tick) {
        REQUIRE(rig.Tick(Step));
        CHECK(rig.AttributeCount() == 2 && rig.FollowsPose());
    }

    REQUIRE(rig.EnablePost(false) && rig.Tick(Step));
    CHECK(rig.FollowsPose());
}

// 관성은 자세에만 남는다. 속성은 바로 새 동작의 것이다.
TEST(SkeletalMeshAttribute_Inertia) {
    AttributeRig rig;
    GraphSpec spec;
    spec.switches = true;
    REQUIRE(rig.ready && rig.UseGraph(Following(rig, rig.NewGraph(spec))) && rig.Tick(Step));
    CHECK(rig.Shown(Arm) == CalmArm && rig.FollowsPose());
    REQUIRE(rig.Set("Flag", true) && rig.Tick(0.5 * static_cast<double>(SwitchSeconds)));
    CHECK(rig.Shown(Arm) == FastestArm && rig.ArmX() < FastestArm - 1.0f);
    REQUIRE(rig.Tick(static_cast<double>(SwitchSeconds)));
    CHECK(rig.FollowsPose());
}

// 갱신을 건너뛴 프레임에는 자세처럼 따라간다.
TEST(SkeletalMeshAttribute_SkippedFrames) {
    for (const StepMode mode : {StepMode::Interpolate, StepMode::Hold}) {
        AttributeRig rig;
        REQUIRE(rig.ready && rig.PlayFollowing() && rig.Tick(Step));
        for (uint32 tick = 0; tick < 2 * Interval; ++tick) {
            REQUIRE(rig.TickWith(0.5 * Step, StepOf(mode, tick)));
            CHECK(rig.AttributeCount() == 2 && rig.FollowsPose());
        }
    }
}

struct GivenAttribute {
    uint16 bone = 0;
    float value = 0.0f;
};

ErrorCode
GiveAttributes(AttributeRig& rig, std::initializer_list<GivenAttribute> given,
               AnimationAttributeBlendMode mode = AnimationAttributeBlendMode::Blend) noexcept {
    Transform3f local[2] = {Transform3f::Identity(), Transform3f::Identity()};
    local[Root].translation.x = GivenRoot;
    local[Arm].translation.x = GivenArm;
    PoseChannels channels(rig.fixture.allocator);
    for (const GivenAttribute& attribute : given) {
        CHECK(channels.attributes.TrySet(attribute.bone, rig.N("Follow"),
                                         AnimationAttributeValue(attribute.value), mode));
    }

    ErrorCode error = ErrorCode::OutOfMemory;
    CHECK(rig.Edit([&](SkeletalMeshComponent& c) noexcept {
        error = ErrorOf(c.GivePose(rig.source, local, channels));
    }));
    return error;
}

TEST(SkeletalMeshAttribute_GivenPose) {
    AttributeRig rig;
    REQUIRE(rig.ready && rig.PlayFollowing() && rig.Tick(Step) && rig.Take());
    REQUIRE(GiveAttributes(rig, {{Root, GivenRoot}, {Arm, GivenArm}}) == ErrorCode::None &&
            rig.Tick(Step));
    CHECK(rig.AttributeCount() == 2 && rig.FollowsPose());

    // 메시에 없는 본의 속성은 받지 않고, 앞서 준 것이 남는다.
    CHECK(GiveAttributes(rig, {{Root, 1.0f}, {2, 1.0f}}) == ErrorCode::InvalidArgument);
    REQUIRE(rig.Tick(Step));
    CHECK(rig.AttributeCount() == 2 && rig.FollowsPose());

    // 주지 않은 것은 없다.
    REQUIRE(GiveAttributes(rig, {{Arm, GivenArm}}) == ErrorCode::None && rig.Tick(Step));
    CHECK(rig.AttributeCount() == 1 && rig.Shown(Arm) == GivenArm);
    REQUIRE(GiveAttributes(rig, {}) == ErrorCode::None && rig.Tick(Step));
    CHECK(rig.AttributeCount() == 0);
}

// 섞는 방식은 프로젝트 설정에서만 정한다.
TEST(SkeletalMeshAttribute_GivenPoseTakesTheProjectModes) {
    AttributeRig rig;
    REQUIRE(rig.ready && rig.Take() &&
            GiveAttributes(rig, {{Root, GivenRoot}, {Arm, GivenArm}},
                           AnimationAttributeBlendMode::Override) == ErrorCode::None &&
            rig.Tick(Step) && rig.AttributeCount() == 2);
    CHECK(rig.With([](SkeletalMeshComponent& c) noexcept {
        bool isBlend = true;
        for (const AnimationAttribute& attribute : c.PoseView().attributes->Values()) {
            isBlend = isBlend && attribute.mode == AnimationAttributeBlendMode::Blend;
        }

        return isBlend;
    }));
}

// 다른 메시를 따르는 메시의 속성은 따르는 메시에 묻는다.
TEST(SkeletalMeshAttribute_FollowerHasNone) {
    AttributeRig rig;
    REQUIRE(rig.ready && rig.PlayFollowing() && rig.Tick(Step) && rig.AttributeCount() == 2);
    const ObjectHandle leader = rig.component;
    rig.component = rig.fixture.AddMesh();
    REQUIRE(!rig.component.IsNull() && rig.SetMesh(HeroAsset) && rig.ApplyMesh(HeroAsset) &&
            rig.With([&](SkeletalMeshComponent& c) noexcept {
                return c.SetLeaderPoseComponent(leader).IsOk();
            }) &&
            rig.Tick(Step));
    CHECK(rig.With([](SkeletalMeshComponent& c) noexcept {
        return c.PoseView().curves != nullptr && c.PoseView().attributes == nullptr;
    }));
    rig.component = leader;
    CHECK(rig.AttributeCount() == 2);
}

TEST(SkeletalMeshAttribute_MeshChanges) {
    AttributeRig rig;
    REQUIRE(rig.ready && rig.PlayFollowing() && rig.Tick(Step) && rig.AttributeCount() == 2);
    REQUIRE(rig.SetMesh(AssetId{}));
    CHECK(rig.AttributeCount() == 0);
    // 메시를 바꾸면 처음부터 다시 재생한다. 이 World에는 로더가 없어 클립을 다시 준다.
    REQUIRE(rig.SetMesh(HeroAsset) && rig.ApplyMesh(HeroAsset) && rig.PlayFollowing() &&
            rig.Tick(Step));
    CHECK(rig.AttributeCount() == 2 && rig.FollowsPose());
}

// 한 바퀴를 재생한 뒤에는 할당하지 않는다.
TEST(SkeletalMeshAttribute_Allocations) {
    for (const bool usesGraph : {false, true}) {
        AttributeRig rig;
        REQUIRE(rig.ready &&
                (usesGraph ? rig.UseGraph(Following(rig, rig.NewGraph())) : rig.PlayFollowing()));
        const MutableComposition data = rig.Following("DefaultSlot", 4.0f, 60.0f);
        REQUIRE(data && rig.Apply(Attack, data) && rig.UsePost(Following(rig, rig.NewPost())));
        const auto play = [&]() noexcept {
            return !rig.Play(Attack).IsNull() && rig.Tick(Step) && rig.Tick(Step) && rig.Tick(Step);
        };
        REQUIRE(play() && play());
        const uint64 before = rig.fixture.worldAllocator.Attempts();
        for (uint32 tick = 0; tick < 6; ++tick) {
            REQUIRE(rig.Tick(Step));
        }

        CHECK(rig.fixture.worldAllocator.Attempts() == before && rig.FollowsPose());
    }
}

// --- 섞는 방식의 설정 ---

// World가 프로젝트 설정을 읽는 rig다.
struct SettingsRig : FollowRig<SlotRig> {
    SettingsRig() noexcept : FollowRig<SlotRig>(WorldKind::Game, true) {
    }

    ~SettingsRig() noexcept {
        // 설정이 World보다 먼저 없어진다.
        fixture.world.Reset();
    }

    ErrorCode SetModes(StringView text) noexcept {
        const auto added = settings.context->ReplaceLayerText(config::ConfigLayer::Project, "modes",
                                                              "Engine", "<test>", text);
        return added ? ErrorOf(settings.context->Sync()) : added.Error();
    }

    // 두 본에 정수 Combo를 넣은 컴포지션이다.
    bool AddCombo(AnimationClipData& data, int32 value) noexcept {
        ClipPlaybackAttribute attribute(fixture.allocator);
        attribute.bone = N("arm");
        attribute.name = N("Combo");
        attribute.type = AnimationAttributeType::Int;
        return attribute.times.TryPushBack(0.0f) && attribute.integers.TryPushBack(value) &&
               data.playback.attributes.TryPushBack(Move(attribute));
    }

    int32 Combo() noexcept {
        int32 value = -1;
        const Name name = N("Combo");
        (void)With([&](SkeletalMeshComponent& c) noexcept {
            const SkeletalMeshPoseView view = c.PoseView();
            const AnimationAttributeValue* const found = view.attributes->Find(
                {static_cast<uint16>(Arm), name, AnimationAttributeType::Int});
            value = found != nullptr ? found->Get<int32>() : -1;
            return true;
        });
        return value;
    }
};

// Combo가 2인 클립을 8인 컴포지션이 3/4만큼 덮는다. 섞으면 6.5를 반올림한 7이다.
TEST(SkeletalMeshAttribute_BlendModeSettings) {
    constexpr int32 Base = 2;
    constexpr int32 Slot = 8;
    constexpr int32 Mixed = 7;
    SettingsRig rig;
    REQUIRE(rig.ready);
    const auto clip = rig.MovingClip();
    const MutableComposition data = rig.Following("DefaultSlot", 4.0f, 60.0f);
    REQUIRE(clip && data && rig.AddCombo(const_cast<AnimationClipShared&>(*clip), Base) &&
            rig.AddCombo(EditClip(data->clips[0]), Slot));
    data->blendIn.time = 4.0f * static_cast<float>(HalfBlend);
    REQUIRE(rig.PlayFollowing(clip) && rig.Apply(Attack, data) && !rig.Play(Attack).IsNull() &&
            rig.Tick(3.0 * HalfBlend));
    CHECK(rig.Combo() == Mixed);

    // 바꾸면 다음 계산부터 따른다. 적지 않은 이름은 그대로 섞는다.
    REQUIRE(rig.SetModes(R"({"AnimationAttributes": {"blendModes": [
        {"name": "Combo", "mode": "Override"}]}})") == ErrorCode::None &&
            rig.Tick(0.0));
    CHECK(rig.Combo() == Slot && rig.FollowsPose());
    REQUIRE(rig.SetModes(R"({"AnimationAttributes": {"defaultBlendMode": "Override",
        "blendModes": [{"name": "Combo", "mode": "Blend"}]}})") == ErrorCode::None &&
            rig.Tick(0.0));
    CHECK(rig.Combo() == Mixed && Near(rig.Shown(Arm), 60.0f, FollowTolerance));

    // 다시 읽지 않으면 할당하지 않는다.
    const uint64 before = rig.fixture.worldAllocator.Attempts();
    REQUIRE(rig.Tick(0.0) && rig.Tick(0.0));
    CHECK(rig.fixture.worldAllocator.Attempts() == before);

    REQUIRE(rig.SetModes("{}") == ErrorCode::None && rig.Tick(0.0));
    CHECK(rig.Combo() == Mixed && rig.FollowsPose());
}

// 이름이 없거나 겹치는 설정은 받지 않고 앞의 것을 쓴다.
TEST(SkeletalMeshAttribute_RejectsBadSettings) {
    SettingsRig rig;
    REQUIRE(rig.ready);
    const auto modes = [&]() noexcept {
        return AnimationAttributeSettings::Find(*rig.fixture.world)->blendModes.Size();
    };
    REQUIRE(rig.SetModes(R"({"AnimationAttributes": {"blendModes": [{"name": "Combo"}]}})") ==
                ErrorCode::None &&
            modes() == 1);
    // 거부한 글은 넣지 않으므로 앞의 것이 남는다.
    CHECK(
        rig.SetModes(R"({"AnimationAttributes": {"blendModes": [{"name": ""}, {"name": "A"}]}})") ==
        ErrorCode::InvalidArgument);
    REQUIRE(rig.settings.context->Sync());
    CHECK(modes() == 1);
    CHECK(rig.SetModes(
              R"({"AnimationAttributes": {"blendModes": [{"name": "A"}, {"name": "a"}]}})") ==
          ErrorCode::InvalidArgument);
    REQUIRE(rig.settings.context->Sync());
    CHECK(modes() == 1);
}

TEST(SkeletalMeshAttribute_ValidatesSettings) {
    skinned_mesh_component_tests_file::Fixture fixture;
    REQUIRE(fixture.registered);
    const auto check = [&](std::initializer_list<StringView> names) noexcept {
        AnimationAttributeSettings settings(fixture.allocator);
        for (const StringView name : names) {
            AnimationAttributeBlendModeSetup setup(fixture.allocator);
            if (!setup.name.TryAssign(name) || !settings.blendModes.TryPushBack(Move(setup))) {
                return ErrorCode::OutOfMemory;
            }
        }

        return ErrorOf(AnimationAttributeSettings::Validate(settings));
    };
    CHECK(check({}) == ErrorCode::None);
    CHECK((check({"Combo", "Step"}) == ErrorCode::None));
    CHECK(check({""}) == ErrorCode::InvalidArgument);
    CHECK(check({"none"}) == ErrorCode::InvalidArgument);
    CHECK((check({"Combo", "Step", "Combo"}) == ErrorCode::InvalidArgument));
    CHECK((check({"ComboStep", "combostep"}) == ErrorCode::InvalidArgument));
}

} // namespace skeletal_mesh_attribute_tests_file
} // namespace rocks::test
