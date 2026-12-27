#include "AnimationPostProcessRig.h"
#include "MeshScriptTestSupport.h"

#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <World/Tests/ComponentEditTestSupport.h>

// 애니메이션 그래프와 후처리 그래프, 그래프와 블렌드의 시작 값을 편집한다(Docs/Design/EngineRuntime
// 38.15절). 값은 바로 쓰고 재생은 미룬 효과가 맞춘다. World에 에셋 loader가 없으므로 자료는 시험이
// 넣는다.
#if ROCKS_WITH_EDITOR_DATA
namespace rocks::test {
namespace skeletal_mesh_graph_edit_tests_file {

using namespace graph_component_fixture;
using component_edit_test_support::ComponentEditTarget;
using component_edit_test_support::EditRecorder;
using component_edit_test_support::NotifiedEdit;
using component_edit_test_support::Settles;
using mesh_script_fixture::UseWorldWithNames;

// 이벤트 step(0.25초)을 지난 시각이다.
constexpr double PastStep = 0.375;

struct GraphEditRig : PostRig {
    GraphEditRig() noexcept {
        target.world = fixture.world.Get();
        target.types = &fixture.types;
        target.allocator = &fixture.allocator;
        target.component = component;
        target.type = GeneratedType<SkeletalMeshComponent>::Id();
    }

    // 이름 pool이 World보다 먼저 사라지지 않게 한다.
    ~GraphEditRig() noexcept {
        fixture.world.Reset();
    }

    // Name 필드를 편집할 수 있는 World로 바꾼다.
    bool UseNames() noexcept {
        if (!UseWorldWithNames(*this)) {
            return false;
        }

        target.world = fixture.world.Get();
        target.component = component;
        return true;
    }

    void Flush() noexcept {
        fixture.world->FlushDeferredEditEffects();
    }

    // 재생과 상관없는 필드를 고치고 효과까지 낸다.
    bool EditOther() noexcept {
        isOn = !isOn;
        const bool edited = target.Edit("overrideMinLod", isOn);
        Flush();
        return edited;
    }

    bool HasGraph(AssetId asset) noexcept {
        return With([&](SkeletalMeshComponent& c) noexcept {
            return c.GetAnimationGraph().asset == asset;
        });
    }

    bool EditSeed(uint32 seed) noexcept {
        FieldValue value(fixture.allocator);
        value.kind = ValueKind::UInt32;
        value.unsignedInteger = seed;
        return target.Edit("animationRandomSeed", value);
    }

    // animationToPlay를 blend로 두고 단일 재생을 시작한다.
    bool PlayStoredBlend(const MutableBlend& blend) noexcept {
        const auto reference = Reference(BlendAsset);
        return With([&](SkeletalMeshComponent& c) noexcept {
                   const bool set = c.SetAnimationToPlay(reference).IsOk();
                   c.SetAnimationMode(AnimationMode::AnimationSingleNode);
                   return set;
               }) &&
               ApplyBlend(blend);
    }

    ComponentEditTarget target;
    bool isOn = false;
};

// 그래프를 바꾸면 SetAnimationGraph처럼 준 값을 버리고 새로 로드한다. 다른 편집은 그래프를 다시
// 읽지 않는다.
TEST(SkeletalMeshGraphEdit_GraphReloadsAfterTheFlush) {
    GraphEditRig rig;
    const MutableGraph graph = rig.NewGraph();
    REQUIRE(rig.ready && rig.UseGraph(graph) && rig.Set("Speed", 1.0f) && rig.Tick(0.0));
    CHECK(rig.IsArm(FastestArm));
    EditRecorder recorder(rig.target);
    REQUIRE(recorder.ready && rig.target.EditAsset("animationGraph", OtherGraphAsset));
    CHECK(rig.HasGraph(OtherGraphAsset) && rig.IsGraphPlaying());
    // 효과 전에 끝난 옛 로드는 들어오지 않는다.
    CHECK(rig.ApplyGraphError(graph) == ErrorCode::InvalidArgument);
    rig.Flush();
    CHECK(!rig.IsGraphPlaying() && rig.Loaded() == nullptr);
    REQUIRE(rig.ApplyGraphError(rig.NewGraph(), OtherGraphAsset) == ErrorCode::None);
    CHECK(rig.IsArm(CalmArm));

    REQUIRE(recorder.Undo());
    rig.Flush();
    CHECK(rig.HasGraph(GraphAsset) && !rig.IsGraphPlaying());
    REQUIRE(rig.ApplyGraphError(graph) == ErrorCode::None && rig.EditOther());
    CHECK(rig.IsGraphPlaying() && rig.Loaded() == graph.Get());
}

// 그래프를 비우면 참조 pose로 돌아간다.
TEST(SkeletalMeshGraphEdit_EmptyGraphShowsTheReferencePose) {
    GraphEditRig rig;
    REQUIRE(rig.ready && rig.UseGraph() && rig.target.EditAsset("animationGraph", AssetId{}));
    CHECK(rig.IsArm(CalmArm));
    rig.Flush();
    CHECK(!rig.IsGraphPlaying() && rig.IsReference());
}

// 실행 중 함수와 모드 바꾸기가 미뤄 둔 일을 끝내면 효과가 그래프를 다시 닫지 않는다.
TEST(SkeletalMeshGraphEdit_RuntimeCallsTakeOverTheReload) {
    for (const bool switchesMode : {false, true}) {
        GraphEditRig rig;
        REQUIRE(rig.ready && rig.UseGraph() && rig.Set("Speed", 1.0f));
        REQUIRE(rig.target.EditAsset("animationGraph", OtherGraphAsset));
        if (switchesMode) {
            REQUIRE(rig.SetPlayMode(AnimationMode::AnimationSingleNode) &&
                    rig.SetPlayMode(AnimationMode::AnimationGraph));
        } else {
            // 편집한 값과 같아도 지금 바꾼다.
            REQUIRE(rig.SetGraph(OtherGraphAsset));
        }

        CHECK(rig.Loaded() == nullptr);
        REQUIRE(rig.ApplyGraphError(rig.NewGraph(), OtherGraphAsset) == ErrorCode::None);
        rig.Flush();
        CHECK(rig.IsGraphPlaying() && rig.IsArm(CalmArm));
    }
}

// 그래프를 열지 않았을 때의 편집은 앞 그래프에 준 값만 버린다. 뒤에 준 값은 새 그래프가 쓴다.
TEST(SkeletalMeshGraphEdit_ValuesAfterTheEditBelongToTheNewGraph) {
    GraphEditRig rig;
    REQUIRE(rig.ready && rig.UseGraph() && rig.SetPlayMode(AnimationMode::AnimationSingleNode));
    REQUIRE(rig.Set("Speed", 0.5f) && rig.target.EditAsset("animationGraph", OtherGraphAsset));
    CHECK(!rig.HasFloat("Speed", 0.5f));
    REQUIRE(rig.Set("Speed", 1.0f));
    rig.Flush();
    CHECK(rig.HasFloat("Speed", 1.0f));
    REQUIRE(rig.SetPlayMode(AnimationMode::AnimationGraph) &&
            rig.ApplyGraphError(rig.NewGraph(), OtherGraphAsset) == ErrorCode::None);
    CHECK(rig.IsArm(FastestArm));
}

// 꺼진 동안 메시가 다시 들어와 멈춘 그래프는 켤 때 새 시작 값으로 한 번만 시작한다.
TEST(SkeletalMeshGraphEdit_StoppedGraphStartsOnce) {
    GraphEditRig rig;
    REQUIRE(rig.ready && rig.SetInitialSpeed(0.0f) && rig.UseGraph());
    EditRecorder recorder(rig.target);
    REQUIRE(recorder.ready && rig.target.Edit("initialParameters[0].value.x", 1.0f));
    rig.Flush();
    REQUIRE(rig.Enable(false) && recorder.Undo());
    rig.Flush();
    const auto mesh = rig.assets.ReadWithLods(rig.fixture.allocator, 1, 0, SkeletonAsset);
    REQUIRE(mesh && rig.With([&](SkeletalMeshComponent& c) noexcept {
        return c.ApplyLoadedSkinnedMesh(HeroAsset, mesh).IsOk();
    }));
    CHECK(!rig.IsGraphPlaying());
    REQUIRE(rig.Enable(true));
    CHECK(rig.IsGraphPlaying() && rig.IsArm(CalmArm) && rig.HasFloat("Speed", 0.0f));
}

// 편집은 이름이 같은 시작 값을 둘 만들 수 있다. 재생과 읽기가 모두 뒤의 것을 쓴다.
TEST(SkeletalMeshGraphEdit_LastOfTheSameNameWins) {
    GraphEditRig rig;
    AnimationGraphParameterValue values[2];
    values[0].name = rig.N("Speed");
    values[1].name = rig.N("Other");
    values[1].value.x = 1.0f;
    REQUIRE(rig.ready && rig.UseNames() && rig.With([&](SkeletalMeshComponent& c) noexcept {
        return c.SetInitialAnimationParameters(values).IsOk();
    }));
    FieldValue name(rig.fixture.allocator);
    name.kind = ValueKind::Name;
    name.name = rig.N("Speed");
    REQUIRE(rig.target.Edit("initialParameters[1].name", name));
    rig.Flush();
    REQUIRE(rig.SetGraph(GraphAsset));
    CHECK(rig.HasFloat("Speed", 1.0f));
    REQUIRE(rig.ApplyGraphError(rig.NewGraph()) == ErrorCode::None);
    CHECK(rig.IsArm(FastestArm) && rig.HasFloat("Speed", 1.0f));
}

// 파라미터의 시작 값을 바꾸면 두 그래프를 다시 읽지 않고 새 값으로 다시 시작한다.
TEST(SkeletalMeshGraphEdit_ParametersRestartTheGraphs) {
    GraphEditRig rig;
    AnimationGraphParameterValue values[2];
    values[0].name = rig.N("Speed");
    values[0].value.x = 0.5f;
    values[1].name = rig.N(PostStrength);
    values[1].value.x = 0.5f;
    const MutableGraph graph = rig.NewGraph();
    REQUIRE(rig.ready && rig.With([&](SkeletalMeshComponent& c) noexcept {
        return c.SetInitialAnimationParameters(values).IsOk();
    }) && rig.UseGraph(graph) &&
            rig.UsePost());
    constexpr float HalfArm = (CalmArm + FastestArm) / 2.0f;
    CHECK(rig.IsArm(HalfArm + PostArm / 2.0f));

    EditRecorder recorder(rig.target);
    REQUIRE(recorder.ready && rig.target.Edit("initialParameters[1].value.x", 1.0f));
    rig.Flush();
    CHECK(rig.IsArm(HalfArm + PostArm));
    REQUIRE(rig.target.Edit("initialParameters[0].value.x", 1.0f));
    CHECK(rig.IsArm(HalfArm + PostArm));
    rig.Flush();
    CHECK(rig.IsArm(FastestArm + PostArm) && rig.Loaded() == graph.Get());
    REQUIRE(recorder.Undo());
    rig.Flush();
    CHECK(rig.IsArm(HalfArm + PostArm));

    // 게임이 준 값은 다시 시작해도 남고, 실행 중 함수는 저장 값만 바꾼다.
    REQUIRE(rig.Set("Speed", 0.0f) && rig.target.Edit("initialParameters[0].value.x", 1.0f));
    rig.Flush();
    CHECK(rig.IsArm(CalmArm + PostArm));
    REQUIRE(rig.With([&](SkeletalMeshComponent& c) noexcept {
        return c.SetInitialAnimationParameters({}).IsOk();
    }) && rig.EditOther());
    CHECK(rig.IsArm(CalmArm + PostArm) && rig.HasFloat("Speed", 0.0f));
}

TEST(SkeletalMeshGraphEdit_SeedRestartsTheGraph) {
    GraphEditRig rig;
    GraphSpec spec;
    spec.withEvents = true;
    REQUIRE(rig.ready && rig.UseGraph(spec) && rig.Tick(PastStep));
    CHECK(rig.CountOf(Phase::Triggered, "step") == 1);
    // 실행 중 함수는 다시 시작하지 않는다.
    REQUIRE(rig.With([](SkeletalMeshComponent& c) noexcept {
        c.SetAnimationRandomSeed(3);
        return c.AnimationRandomSeed() == 3;
    }) && rig.EditOther() &&
            rig.Tick(PastStep));
    CHECK(rig.CountOf(Phase::Triggered, "step") == 1);
    REQUIRE(rig.EditSeed(4));
    rig.Flush();
    REQUIRE(rig.Tick(PastStep));
    CHECK(rig.CountOf(Phase::Triggered, "step") == 2);
}

// 저장 값만 바꾸는 API의 통지 안에서 한 편집은 그래프를 다시 맞춘다.
TEST(SkeletalMeshGraphEdit_KeepsAGraphEditMadeInsideANotification) {
    GraphEditRig rig;
    REQUIRE(rig.ready && rig.UseGraph());
    {
        NotifiedEdit nested(rig.target, "animationRandomSeed", [&]() noexcept {
            return rig.target.EditAsset("animationGraph", OtherGraphAsset);
        });
        REQUIRE(rig.With([](SkeletalMeshComponent& c) noexcept {
            c.SetAnimationRandomSeed(3);
            return c.AnimationRandomSeed() == 3;
        }));
        CHECK(nested.Edited());
    }

    CHECK(rig.IsGraphPlaying());
    rig.Flush();
    CHECK(rig.HasGraph(OtherGraphAsset) && !rig.IsGraphPlaying() && rig.Loaded() == nullptr);
    REQUIRE(rig.ApplyGraphError(rig.NewGraph(), OtherGraphAsset) == ErrorCode::None);
    CHECK(rig.IsGraphPlaying());
}

// 같은 표지를 쓰는 시작 값의 편집도 통지 안에서 사라지지 않는다.
TEST(SkeletalMeshGraphEdit_KeepsAStartValueEditMadeInsideANotification) {
    GraphEditRig rig;
    GraphSpec spec;
    spec.withEvents = true;
    REQUIRE(rig.ready && rig.UseGraph(spec) && rig.Tick(PastStep));
    CHECK(rig.CountOf(Phase::Triggered, "step") == 1);
    {
        NotifiedEdit nested(rig.target, "initialParameters",
                            [&]() noexcept { return rig.EditSeed(4); });
        // 속도가 1이면 이벤트가 든 클립의 비중이 0이라 이벤트가 나오지 않는다.
        REQUIRE(rig.SetInitialSpeed(0.0f));
        CHECK(nested.Edited());
    }

    rig.Flush();
    REQUIRE(rig.Tick(PastStep));
    CHECK(rig.CountOf(Phase::Triggered, "step") == 2);
}

// 꺼진 동안의 undo는 다시 켤 때 맞춘다.
TEST(SkeletalMeshGraphEdit_DisabledGraphWaits) {
    GraphEditRig rig;
    REQUIRE(rig.ready && rig.SetInitialSpeed(0.0f) && rig.UseGraph());
    EditRecorder recorder(rig.target);
    REQUIRE(recorder.ready && rig.target.Edit("initialParameters[0].value.x", 1.0f));
    rig.Flush();
    CHECK(rig.IsArm(FastestArm));
    constexpr const char* Fields[] = {
        "animationGraph",   "initialParameters",  "animationRandomSeed", "initialBlendInput",
        "postProcessGraph", "postProcessEnabled", "postProcessMaxLod"};
    for (const char* field : Fields) {
        CHECK(rig.target.CanEdit(field));
    }

    REQUIRE(rig.Enable(false));
    for (const char* field : Fields) {
        CHECK(!rig.target.CanEdit(field));
    }

    REQUIRE(recorder.Undo());
    rig.Flush();
    CHECK(rig.IsArm(FastestArm));
    REQUIRE(rig.Enable(true));
    CHECK(rig.IsArm(CalmArm));
}

TEST(SkeletalMeshGraphEdit_PostProcessFollowsTheEdit) {
    GraphEditRig rig;
    const MutableGraph post = rig.NewPost();
    REQUIRE(rig.ready && rig.UseGraph() && rig.UsePost(post));
    CHECK(rig.IsArm(CalmArm + PostArm));
    EditRecorder recorder(rig.target);
    REQUIRE(recorder.ready && rig.target.Edit("postProcessEnabled", false));
    CHECK(rig.IsPostPlaying());
    rig.Flush();
    REQUIRE(!rig.IsPostPlaying() && rig.Tick(0.0));
    CHECK(rig.IsArm(CalmArm));
    REQUIRE(recorder.Undo());
    rig.Flush();
    REQUIRE(rig.ApplyPost(post));
    CHECK(rig.IsArm(CalmArm + PostArm));

    REQUIRE(rig.target.EditAsset("postProcessGraph", OtherPostAsset));
    CHECK(rig.IsPostPlaying());
    rig.Flush();
    CHECK(rig.LoadedPost() == nullptr);
    CHECK(rig.ApplyPostError(post) == ErrorCode::InvalidArgument);
    // 편집한 값과 같은 값을 주면 미룬 일이 그 자리에서 끝난다.
    REQUIRE(rig.target.EditAsset("postProcessGraph", PostAsset) && rig.SetPost(PostAsset));
    REQUIRE(rig.ApplyPost(post) && rig.target.EditAsset("postProcessGraph", OtherPostAsset) &&
            rig.SetPost(OtherPostAsset));
    PostSpec other;
    other.arm = OtherPostArm;
    REQUIRE(rig.ApplyPost(rig.NewPost(other, OtherPostAsset)));
    CHECK(rig.IsArm(CalmArm + OtherPostArm));

    REQUIRE(rig.target.Edit("postProcessMaxLod", 2));
    CHECK(Settles<SkeletalMeshComponent>(
        rig.target, "postProcessMaxLod", -4, -1,
        [](const SkeletalMeshComponent& c) noexcept { return c.PostProcessMaxLod(); }));
}

// 블렌드의 시작 입력을 바꾸면 읽어 둔 사본으로 다시 시작한다. 시작 위치의 끝은 1이다.
TEST(SkeletalMeshGraphEdit_BlendStartValues) {
    GraphEditRig rig;
    const MutableBlend blend = rig.NewBlend();
    REQUIRE(rig.ready && rig.PlayStoredBlend(blend));
    CHECK(rig.IsPose(0.0f, SlowArm));
    REQUIRE(rig.target.Edit("initialBlendInput.x", 1.0f));
    CHECK(rig.IsPose(0.0f, SlowArm));
    rig.Flush();
    CHECK(rig.IsPose(0.0f, FastArm) && rig.With([&](SkeletalMeshComponent& c) noexcept {
        return c.LoadedAnimationBlend() == blend.Get();
    }));

    REQUIRE(rig.target.Edit("initialPosition", 0.5f));
    rig.Flush();
    CHECK(rig.IsAtPosition(0.5f) && rig.IsPose(0.0f, FastArm));
    CHECK(Settles<SkeletalMeshComponent>(
        rig.target, "initialPosition", 9.0f, 1.0f,
        [](const SkeletalMeshComponent& c) noexcept { return c.InitialPosition(); }));
}

// 편집 미리 보기가 옮긴 본은 후처리 그래프가 고친 뒤에 더한다. 후처리가 다시 읽지 않는다.
TEST(SkeletalMeshGraphEdit_PreviewBonesComeAfterThePostProcess) {
    constexpr float Shift = 5.0f;
    GraphEditRig rig;
    const Name arm = rig.N("arm");
    const auto shift = [&]() noexcept {
        return rig.With([&](SkeletalMeshComponent& c) noexcept {
            return c
                .SetPreviewBoneOffset(
                    arm, Transform(Quatd::Identity(), Vec3d(Shift, 0.0, 0.0), Vec3d::One()))
                .IsOk();
        });
    };
    REQUIRE(rig.ready && rig.UseGraph() && rig.UsePost() && shift());
    CHECK(rig.IsArm(CalmArm + PostArm + Shift));
    REQUIRE(rig.Tick(ShortFrame) && rig.Tick(ShortFrame));
    CHECK(rig.IsArm(CalmArm + PostArm + Shift));
    // 재생하는 것이 없어지면 참조 pose 위에 더한다.
    REQUIRE(rig.EnablePost(false) && rig.SetGraph(AssetId{}));
    CHECK(rig.IsArm(ReferenceArm + Shift));
    REQUIRE(rig.With([](SkeletalMeshComponent& c) noexcept {
        c.ClearPreviewBoneOffsets();
        return true;
    }));
    CHECK(rig.IsReference());
}

} // namespace skeletal_mesh_graph_edit_tests_file
} // namespace rocks::test
#endif
