#include "AnimationGraphNodeRig.h"
#include "AnimationPostProcessRig.h"

#include <AnimationGraph/Nodes/AnimationSavedPoseProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationSavedPoseProperties.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <Object/ObjectRegistry.h>
#include <TestSupport/NFailAllocator.h>
#include <WorldIntegration/Components/AnimationLayerChoice.h>
#include <stdio.h>

#include <Base/InitializerList.h>

// 컴포넌트가 재생하는 것을 글로 쓴다(Docs/Design/AnimationGraph 20.4절). World에 loader가 없어
// 에셋은 id로 나오고, 시험은 그것을 짧은 이름으로 바꿔 비교한다.
namespace rocks::test {
namespace skeletal_mesh_animation_text_tests_file {

using namespace graph_component_fixture;

using Parts = SkeletalMeshAnimationDescription;

constexpr usize TextBytes = 4096;
constexpr double Quarter = 0.25;

constexpr Parts NoParts{.states = false, .playbacks = false, .nodes = false, .compositions = false};
constexpr Parts OnlyStates{.playbacks = false, .nodes = false, .compositions = false};
constexpr Parts OnlyPlaybacks{.states = false, .nodes = false, .compositions = false};
constexpr Parts OnlyNodes{.states = false, .playbacks = false, .compositions = false};
constexpr Parts OnlyCompositions{.states = false, .playbacks = false, .nodes = false};

struct Label {
    AssetId asset;
    StringView text;
};

// PostRig를 이은 것과 NodeRig에서 함께 쓴다.
template <typename Base>
struct TextRig : Base {
    // id를 짧은 이름으로 바꾼 글이다.
    String Describe(const Parts& parts = {}) noexcept {
        StringBuilder<TextBytes> out(this->fixture.allocator);
        CHECK(this->With([&](SkeletalMeshComponent& c) noexcept {
            return c.DescribeAnimation(out, parts).IsOk();
        }));
        String text(this->fixture.allocator);
        CHECK(text.TryAssign(out.View()));
        const Label labels[] = {{GraphAsset, "Main"},
                                {OtherGraphAsset, "Other"},
                                {PostAsset, "Post"},
                                {IdleAsset, "Idle"},
                                {RifleAsset, "Rifle"},
                                {SwordAsset, "Sword"},
                                {BlendAsset, "Lean"},
                                {mesh_fixture::ClipAsset, "Walk"},
                                {CompositionId(Attack), "Attack"},
                                {CompositionId(Wave), "Wave"},
                                {AssetId{Base::ReferenceId(0)}, "Ref0"},
                                {AssetId{Base::ReferenceId(1)}, "Ref1"}};
        for (const Label& label : labels) {
            StringBuilder<64> id(this->fixture.allocator);
            id.AppendFormat("{}", label.asset);
            CHECK(id.Status() && text.TryReplace(id.View(), label.text));
        }

        return text;
    }

    // 다르면 나온 글을 보인다.
    bool Reads(StringView expected, const Parts& parts = {}) noexcept {
        const String text = Describe(parts);
        const bool isSame = text.View() == expected;
        if (!isSame) {
            printf("--- text\n%.*s--- expected\n%.*s", static_cast<int>(text.View().ByteCount()),
                   text.View().Data(), static_cast<int>(expected.ByteCount()), expected.Data());
        }

        return isSame;
    }

    bool Contains(StringView expected, const Parts& parts = {}) noexcept {
        const String text = Describe(parts);
        const bool contains = text.View().Contains(expected, StringComparison::CaseSensitive);
        if (!contains) {
            printf("--- text\n%.*s", static_cast<int>(text.View().ByteCount()), text.View().Data());
        }

        return contains;
    }
};

// --- 그래프 ---

TEST(SkeletalMeshAnimationText_Graph) {
    TextRig<PostRig> rig;
    REQUIRE(rig.ready && rig.UseGraph() && rig.Set("Speed", 0.25f) && rig.Tick(Quarter));
    CHECK(rig.Reads("Animation graph: Main (playing)\n"
                    "Parameters:\n"
                    "  Speed: 0.25\n"
                    "  Flag: false\n"
                    "  Count: 3\n"
                    "  Direction: (0.00, 0.00)\n"
                    "  Aim: (0.00, 0.00, 0.00)\n"
                    "  Style: Calm\n"
                    "Playbacks:\n"
                    "  Clip Ref0 75% 0.25/1.00s\n"
                    "  Clip Ref1 25% 0.25/1.00s\n"
                    "Nodes:\n"
                    "  Output Pose 100%\n"
                    "    Slot 100%\n"
                    "      Blend Two Poses 100%\n"
                    "        Play Clip 75%\n"
                    "        Play Clip 25%\n"));

    // 다음 갱신에 쓸 값을 쓴다.
    REQUIRE(rig.Set("Flag", true) && rig.Set("Aim", Vec3(1.0f, -2.5f, 0.125f)) &&
            rig.Set("Direction", Vec2(0.5f, 1.0f)) && rig.Set("Count", int32{-7}) &&
            rig.Set("Style", rig.N("Bold")));
    CHECK(rig.Reads("Animation graph: Main (playing)\n"
                    "Parameters:\n"
                    "  Speed: 0.25\n"
                    "  Flag: true\n"
                    "  Count: -7\n"
                    "  Direction: (0.50, 1.00)\n"
                    "  Aim: (1.00, -2.50, 0.12)\n"
                    "  Style: Bold\n",
                    OnlyStates));
}

// 첫 줄은 재생 방식과 그 상태다.
TEST(SkeletalMeshAnimationText_GraphStatus) {
    TextRig<PostRig> rig;
    REQUIRE(rig.ready);
    CHECK(rig.Reads("Animation graph: none\n"));
    REQUIRE(rig.SetGraph());
    CHECK(rig.Reads("Animation graph: Main (not playing)\n"));
    // 자료가 있어도 enableAnimation이 꺼졌거나 메시가 없으면 로드를 기다리는 것이 아니다.
    REQUIRE(rig.Enable(false) && rig.UseGraph());
    CHECK(rig.Reads("Animation graph: Main (not playing)\n", NoParts));
    REQUIRE(rig.Enable(true) && rig.Tick(0.0));
    CHECK(rig.Reads("Animation graph: Main (playing)\n", NoParts));
    REQUIRE(rig.SetMesh(AssetId{}));
    CHECK(rig.Reads("Animation graph: Main (not playing)\n", NoParts));
    REQUIRE(rig.SetPlayMode(AnimationMode::AnimationCustomMode));
    CHECK(rig.Reads("Custom\n"));
}

// 스켈레톤이 달라 재생하지 않아도 선언한 파라미터와 줄 값은 안다.
TEST(SkeletalMeshAnimationText_GraphThatCannotPlay) {
    TextRig<PostRig> rig;
    GraphSpec foreign;
    foreign.skeleton = ForeignSkeleton;
    REQUIRE(rig.ready && rig.SetInitialSpeed(0.5f) && rig.UseGraph(foreign));
    REQUIRE(!rig.IsGraphPlaying());
    CHECK(rig.Reads("Animation graph: Main (not playing)\n"
                    "Parameters:\n"
                    "  Speed: 0.50\n"
                    "  Flag: false\n"
                    "  Count: 3\n"
                    "  Direction: (0.00, 0.00)\n"
                    "  Aim: (0.00, 0.00, 0.00)\n"
                    "  Style: Calm\n"));
}

// 부르는 노드의 핀이 정한 값에는 (given)이 붙고, 이름이면 글자를 모른다.
TEST(SkeletalMeshAnimationText_CalledGraph) {
    TextRig<PostRig> rig;
    GraphSpec inner;
    inner.slot = {};
    CallNode call{Upper, rig.NewNamed(inner, IdleAsset), false};
    call.givesSpeed = true;
    call.givesStyle = true;
    REQUIRE(rig.ready && rig.UseGraph(rig.NewCaller(call)) && rig.Tick(Quarter));
    CHECK(rig.Reads("Animation graph: Main (playing)\n"
                    "Parameters:\n"
                    "  Upper/Speed: 1.00 (given)\n"
                    "  Upper/Flag: false\n"
                    "  Upper/Count: 3\n"
                    "  Upper/Direction: (0.00, 0.00)\n"
                    "  Upper/Aim: (0.00, 0.00, 0.00)\n"
                    "  Upper/Style: (given)\n"
                    "Playbacks:\n"
                    "  Clip Ref1 100% 0.25/1.00s\n"
                    "Nodes:\n"
                    "  Output Pose 100%\n"
                    "    Call Graph \"Upper\" 100%\n"
                    "      Output Pose 100%\n"
                    "        Blend Two Poses 100%\n"
                    "          Play Clip 100%\n"));
}

TEST(SkeletalMeshAnimationText_Layers) {
    TextRig<PostRig> rig;
    const MutableGraph rifle = rig.NewArm(RifleArm, RifleAsset);
    const CallNode calls[] = {{Upper, rig.NewArm(IdleArm, IdleAsset)},
                              {Lower, rig.NewArm(IdleArm, IdleAsset)}};
    REQUIRE(rig.ready && rifle && rig.UseGraph(rig.NewCaller(calls)));
    REQUIRE(rig.ChooseLayer(Upper, RifleAsset) == ErrorCode::None);
    CHECK(rig.Reads("Animation graph: Main (playing)\n"
                    "Layers:\n"
                    "  Upper: Idle (loading Rifle)\n"
                    "  Lower: Idle\n",
                    OnlyStates));
    // 로드가 끝난 것은 다음 갱신에 끼운다. 그사이에 또 고르면 둘 다 쓴다.
    REQUIRE(rig.ApplyLayer(Upper, rifle) == ErrorCode::None);
    CHECK(rig.Reads("Animation graph: Main (playing)\n"
                    "Layers:\n"
                    "  Upper: Idle (next Rifle)\n"
                    "  Lower: Idle\n",
                    OnlyStates));
    REQUIRE(rig.ChooseLayer(Upper, SwordAsset) == ErrorCode::None);
    CHECK(rig.Contains("  Upper: Idle (next Rifle) (loading Sword)\n", OnlyStates));
    REQUIRE(rig.ChooseLayer(Upper, RifleAsset) == ErrorCode::None && rig.Tick(ShortFrame));
    CHECK(rig.Reads("Animation graph: Main (playing)\n"
                    "Layers:\n"
                    "  Upper: Rifle\n"
                    "  Lower: Idle\n",
                    OnlyStates));
    CHECK(rig.Reads("Animation graph: Main (playing)\n"
                    "Nodes:\n"
                    "  Output Pose 100%\n"
                    "    Blend Two Poses 100%\n"
                    "      Layer \"Upper\" 50%\n"
                    "        Output Pose 50%\n"
                    "          Play Clip 50%\n"
                    "      Layer \"Lower\" 50%\n"
                    "        Output Pose 50%\n"
                    "          Play Clip 50%\n",
                    OnlyNodes));

    // 함께 고른 것이 로드될 때까지 되돌리기도 기다린다.
    const auto sword = rig.GraphReference(SwordAsset);
    const AnimationLayerChoice both[] = {{rig.N(Upper), nullptr}, {rig.N(Lower), &sword}};
    REQUIRE(rig.With(
        [&](SkeletalMeshComponent& c) noexcept { return c.SetAnimationLayers(both).IsOk(); }));
    CHECK(rig.Reads("Animation graph: Main (playing)\n"
                    "Layers:\n"
                    "  Upper: Rifle (resetting)\n"
                    "  Lower: Idle (loading Sword)\n",
                    OnlyStates));
}

// 섞는 동안의 가중과 시간은 컴포넌트가 답하는 것과 같다.
TEST(SkeletalMeshAnimationText_StateMachine) {
    TextRig<PostRig> rig;
    REQUIRE(rig.ready && rig.UseGraph(rig.NewStateGraph()) && rig.Tick(Quarter) &&
            rig.Set("Run", true) && rig.Tick(ShortFrame) && rig.Tick(ShortFrame));
    constexpr float Whole = 100.0f;
    const float calm = rig.WeightOf("Calm") * Whole;
    const float fast = rig.WeightOf("Fast") * Whole;
    REQUIRE(calm > 1.0f && fast > 1.0f);
    StringBuilder<TextBytes> expected(rig.fixture.allocator);
    expected.AppendFormat("Animation graph: Main (playing)\n"
                          "Parameters:\n"
                          "  Run: true\n"
                          "  Rest: false\n"
                          "State machines:\n"
                          "  Main: Fast {:.2f}s [Calm {:.0f}%, Fast {:.0f}%]\n"
                          "    transition Calm -> Fast {:.2f}/{:.2f}s {:.0f}%\n",
                          rig.Seconds(), calm, fast, rig.Seconds(), BlendSeconds, fast);
    REQUIRE(expected.Status());
    CHECK(rig.Reads(expected.View(), OnlyStates));

    StringBuilder<TextBytes> nodes(rig.fixture.allocator);
    nodes.AppendFormat("Animation graph: Main (playing)\n"
                       "Nodes:\n"
                       "  Output Pose 100%\n"
                       "    State Machine \"Main\" 100%\n"
                       "      Play Clip {:.0f}%\n"
                       "      Play Clip {:.0f}%\n",
                       calm, fast);
    REQUIRE(nodes.Status());
    CHECK(rig.Reads(nodes.View(), OnlyNodes));
}

// 분기점에 머무는 동안에는 상태가 없다.
TEST(SkeletalMeshAnimationText_WaitingInAJunction) {
    TextRig<PostRig> rig;
    StateGraphSpec blocked;
    blocked.startsBlocked = true;
    REQUIRE(rig.ready && rig.UseGraph(rig.NewStateGraph(blocked)));
    CHECK(rig.Reads("Animation graph: Main (playing)\n"
                    "Parameters:\n"
                    "  Run: false\n"
                    "  Rest: false\n"
                    "State machines:\n"
                    "  Main: (junction) 0.00s\n",
                    OnlyStates));
}

// 저장한 pose의 입력은 처음 읽는 곳에만 편다.
TEST(SkeletalMeshAnimationText_SavedPose) {
    TextRig<NodeRig> rig;
    const float arms[] = {CalmArm};
    const MutableGraph graph = rig.NewNodeGraph(arms, [&](TableBuilder& t) noexcept {
        (void)t.Pose(AnimationTwoWayBlendNodeKey, {2, 3}, {t.Constant(0.25f)});
        (void)t.Pose(AnimationUsePoseNodeKey, {4});
        (void)t.Pose(AnimationUsePoseNodeKey, {4});
        (void)t.Pose(AnimationSavePoseNodeKey, {5});
        t.Properties<AnimationSavedPoseProperties>([](NodePropertyWriter& writer) noexcept {
            return writer.WriteText("name", "Shared").IsOk();
        });
        rig.AddClipNode(t, 0);
    });
    REQUIRE(rig.ready && rig.UseGraph(graph) && rig.Tick(Quarter));
    const String text = rig.Describe(OnlyNodes);
    constexpr StringView FirstUse = "      Use Saved Pose 75%\n"
                                    "        Save Pose ";
    constexpr StringView SecondUse = " (above)\n";
    CHECK(text.View().Contains(FirstUse, StringComparison::CaseSensitive));
    CHECK(text.View().EndsWith(SecondUse, StringComparison::CaseSensitive));
    // 클립은 한 번만 나온다.
    const usize clip = text.View().Find("Play Clip", StringComparison::CaseSensitive);
    REQUIRE(clip != StringView::NotFound);
    CHECK(!text.View()
               .SliceBytes(clip + 1, text.View().ByteCount() - clip - 1)
               .Contains("Play Clip", StringComparison::CaseSensitive));
}

// 들여쓰기는 32단에서 멈춘다.
TEST(SkeletalMeshAnimationText_DeepNodes) {
    constexpr uint32 ChainLength = 40;
    constexpr usize MaxIndent = 64;
    TextRig<NodeRig> rig;
    const float arms[] = {CalmArm};
    const MutableGraph graph = rig.NewNodeGraph(arms, [&](TableBuilder& t) noexcept {
        for (uint32 node = 1; node <= ChainLength; ++node) {
            (void)t.Pose(AnimationInertializeNodeKey, {node + 1});
            t.Properties<AnimationInertializeNodeProperties>(
                [](NodePropertyWriter& writer) noexcept {
                    return writer.WriteText("boneProfile", {}).IsOk();
                });
        }

        rig.AddClipNode(t, 0);
    });
    REQUIRE(rig.ready && rig.UseGraph(graph) && rig.Tick(Quarter));
    StringBuilder<128> last(rig.fixture.allocator);
    last.Append("\n");
    REQUIRE(last.TryAppendRepeated(' ', MaxIndent));
    last.Append("Play Clip 100%\n");
    const String text = rig.Describe(OnlyNodes);
    CHECK(text.View().EndsWith(last.View(), StringComparison::CaseSensitive));
}

// 이벤트의 처리기 안에서도 쓸 수 있다.
TEST(SkeletalMeshAnimationText_InsideAnEventHandler) {
    TextRig<PostRig> rig;
    GraphSpec spec;
    spec.withEvents = true;
    uint32 calls = 0;
    auto act = [&](SkeletalMeshComponent& c, const SkeletalMeshClipEvent&) noexcept {
        StringBuilder<TextBytes> out(rig.fixture.allocator);
        CHECK(c.DescribeAnimation(out).IsOk());
        CHECK(out.View().Contains("(playing)\nParameters:\n", StringComparison::CaseSensitive));
        ++calls;
    };
    REQUIRE(rig.ready && rig.OnEvent(act) && rig.UseGraph(spec) && rig.Tick(0.375));
    CHECK(calls > 0);
}

// --- 재생 ---

TEST(SkeletalMeshAnimationText_BlendPlayback) {
    TextRig<PostRig> rig;
    GraphSpec spec;
    spec.usesBlend = true;
    spec.slot = {};
    // 입력 0은 1초짜리 클립만 재생한다.
    REQUIRE(rig.ready && rig.UseGraph(spec) && rig.Tick(Quarter));
    CHECK(rig.Reads("Animation graph: Main (playing)\n"
                    "Playbacks:\n"
                    "  Blend Ref0 100% at 0.25\n",
                    OnlyPlaybacks));
    CHECK(rig.Contains("    Play Blend 100%\n"));
}

TEST(SkeletalMeshAnimationText_SyncGroup) {
    for (const bool isMismatched : {false, true}) {
        GraphLogCapture capture;
        TextRig<NodeRig> rig;
        REQUIRE(capture.ready && rig.ready && rig.UseGraph(rig.NewSyncGraph(isMismatched)) &&
                rig.Tick(0.125));
        CHECK(rig.Reads(isMismatched ? "Animation graph: Main (playing)\n"
                                       "Playbacks:\n"
                                       "  Clip Ref0 75% 0.12/1.00s [Feet, leader, markers]\n"
                                       "  Clip Ref1 25% 0.12/1.00s [Feet]\n"
                                     : "Animation graph: Main (playing)\n"
                                       "Playbacks:\n"
                                       "  Clip Ref0 75% 0.12/1.00s [Feet, leader, markers]\n"
                                       "  Clip Ref1 25% 0.12/1.00s [Feet, markers]\n",
                        OnlyPlaybacks));
    }
}

TEST(SkeletalMeshAnimationText_SingleAnimation) {
    TextRig<PostRig> rig;
    REQUIRE(rig.ready && rig.SetPlayMode(AnimationMode::AnimationSingleNode));
    CHECK(rig.Reads("Single animation: none\n"));
    const auto walk = rig.Reference(mesh_fixture::ClipAsset);
    REQUIRE(rig.With(
        [&](SkeletalMeshComponent& c) noexcept { return c.PlayAnimation(walk, false).IsOk(); }));
    // 자료를 받지 못했다.
    CHECK(rig.Reads("Single animation: Walk (not playing)\n"));

    REQUIRE(rig.HoldClip(0.5f));
    Optional<float> length;
    REQUIRE(rig.With([&](SkeletalMeshComponent& c) noexcept {
        length = c.AnimationLength();
        return length.HasValue();
    }));
    StringBuilder<128> expected(rig.fixture.allocator);
    expected.AppendFormat("Single animation: Walk 0.50/{:.2f}s\n", *length);
    CHECK(rig.Reads(expected.View()));

    REQUIRE(rig.PlayBlend(rig.NewBlend(), 0.0f) && rig.Tick(Quarter));
    CHECK(rig.Reads("Single animation: Lean at 0.25\n"));
}

// --- 컴포지션 ---

TEST(SkeletalMeshAnimationText_Compositions) {
    TextRig<PostRig> rig;
    REQUIRE(rig.ready && rig.Apply(Attack, rig.Make()) && rig.Apply(Wave, rig.Make("Face")));
    CHECK(rig.Reads("Animation graph: none\n"));
    const Handle attack = rig.Play(Attack);
    REQUIRE(!attack.IsNull() && rig.Tick(0.125) && !rig.Play(Wave).IsNull() && rig.Tick(0.125));
    // 시작한 순서다.
    CHECK(rig.Reads("Animation graph: none\n"
                    "Compositions:\n"
                    "  Attack A 0.25s 100%\n"
                    "  Wave A 0.12s 50%\n"));

    const auto pause = [&](bool value) noexcept {
        return rig.With([&](SkeletalMeshComponent& c) noexcept {
            return c.SetAnimationCompositionPaused(attack, value).IsOk();
        });
    };
    REQUIRE(pause(true));
    CHECK(rig.Reads("Animation graph: none\n"
                    "Compositions:\n"
                    "  Attack A 0.25s 100% [paused]\n"
                    "  Wave A 0.12s 50%\n",
                    OnlyCompositions));
    REQUIRE(pause(false) && rig.With([&](SkeletalMeshComponent& c) noexcept {
        return c.StopAnimationComposition(attack).IsOk();
    }) && rig.Tick(0.125));
    CHECK(rig.Reads("Animation graph: none\n"
                    "Compositions:\n"
                    "  Attack A 0.38s 50% [blending out]\n"
                    "  Wave A 0.25s 100%\n"));
    REQUIRE(rig.Tick(0.125));
    CHECK(rig.Reads("Animation graph: none\n"
                    "Compositions:\n"
                    "  Wave A 0.38s 100%\n"));
    CHECK(rig.Reads("Animation graph: none\n", NoParts));
}

// --- 후처리 ---

TEST(SkeletalMeshAnimationText_PostProcess) {
    TextRig<PostRig> rig;
    PostSpec spec;
    spec.hasStates = true;
    REQUIRE(rig.ready && rig.UsePost(spec) && rig.Set(PostStrength, 0.5f) && rig.Tick(ShortFrame));
    constexpr Parts StatesAndNodes{.playbacks = false};
    StringBuilder<TextBytes> expected(rig.fixture.allocator);
    const Name machine = rig.N(PostMachine);
    double seconds = -1.0;
    REQUIRE(rig.With([&](SkeletalMeshComponent& c) noexcept {
        seconds = c.AnimationStateSeconds(machine).ValueOr(seconds);
        return seconds >= 0.0;
    }));
    expected.AppendFormat("Animation graph: none\n"
                          "Post process graph: Post (playing)\n"
                          "Parameters:\n"
                          "  PostProcess/Strength: 0.50\n"
                          "  PostProcess/Flag: false\n"
                          "State machines:\n"
                          "  PostProcess/Main: Rest {:.2f}s [Rest 100%]\n"
                          "Nodes:\n"
                          "  Output Pose 100%\n"
                          "    Apply Additive 100%\n"
                          "      Input Pose \"Pose\" 100%\n"
                          "      Make Additive 50%\n"
                          "        Play Clip 50%\n"
                          "        State Machine \"Main\" 50%\n"
                          "          Play Clip 50%\n",
                          seconds);
    REQUIRE(expected.Status());
    CHECK(rig.Reads(expected.View(), StatesAndNodes));

    REQUIRE(rig.EnablePost(false));
    CHECK(rig.Reads("Animation graph: none\n"));
}

// 돌리지 않은 그래프의 앞 모습은 쓰지 않는다.
TEST(SkeletalMeshAnimationText_PostProcessSkippedByLod) {
    constexpr uint32 Lods = 3;
    constexpr int32 Detailed = 1;
    constexpr int32 Coarse = 2;
    TextRig<PostRig> rig;
    REQUIRE(rig.ready && rig.UseMeshPost({}, -1, Lods) && rig.UsePost() &&
            rig.SetPostMaxLod(Detailed) && rig.TickAtLod(Detailed, ShortFrame));
    CHECK(rig.Reads("Animation graph: none\n"
                    "Post process graph: Post (playing)\n",
                    NoParts));
    REQUIRE(rig.TickAtLod(Coarse, ShortFrame));
    CHECK(rig.Reads("Animation graph: none\n"
                    "Post process graph: Post (skipped at this LOD)\n"));
}

// LOD 때문에 쉬며 시작한 것은 아직 갱신한 적이 없을 뿐 실패한 것이 아니다.
TEST(SkeletalMeshAnimationText_PostProcessNotUpdatedYet) {
    constexpr uint32 Lods = 3;
    constexpr int32 Detailed = 1;
    constexpr int32 Coarse = 2;
    TextRig<PostRig> rig;
    REQUIRE(rig.ready && rig.UseMeshPost({}, -1, Lods) && rig.SetPostMaxLod(Detailed) &&
            rig.TickAtLod(Coarse, ShortFrame) && rig.UsePost() && rig.IsPostPlaying());
    CHECK(rig.Reads("Animation graph: none\n"
                    "Post process graph: Post (skipped at this LOD)\n"));
    REQUIRE(rig.SetPostMaxLod(Coarse));
    CHECK(rig.Reads("Animation graph: none\n"
                    "Post process graph: Post (playing)\n",
                    NoParts));
}

// 자료를 받지 않은 것과 주 그래프와 같은 것이다.
TEST(SkeletalMeshAnimationText_PostProcessThatDoesNotPlay) {
    TextRig<PostRig> rig;
    REQUIRE(rig.ready && rig.SetPost(PostAsset));
    CHECK(rig.Reads("Animation graph: none\n"
                    "Post process graph: Post (not playing)\n"));
    REQUIRE(rig.SetGraph(PostAsset));
    CHECK(rig.Reads("Animation graph: Post (not playing)\n"));
}

// --- 그 밖 ---

TEST(SkeletalMeshAnimationText_Curves) {
    TextRig<PostRig> rig;
    REQUIRE(rig.ready && rig.HoldClip(0.0f) && rig.Tick(0.0));
    constexpr Parts WithCurves{.curves = true};
    CHECK(rig.Contains("Curves:\n  m0: 0.75\n", WithCurves));
    CHECK(!rig.Describe().View().Contains("Curves", StringComparison::CaseSensitive));
}

TEST(SkeletalMeshAnimationText_FollowsALeader) {
    TextRig<PostRig> rig;
    REQUIRE(rig.ready && rig.UseGraph());
    const ObjectHandle leader = rig.fixture.AddMesh();
    REQUIRE(!leader.IsNull() && rig.With([&](SkeletalMeshComponent& c) noexcept {
        return c.SetLeaderPoseComponent(leader).IsOk();
    }));
    World& world = *rig.fixture.world;
    String path(rig.fixture.allocator);
    REQUIRE(world.Objects().GetObjectPath(world.Access(), leader, path));
    StringBuilder<TextBytes> expected(rig.fixture.allocator);
    if (path.IsEmpty()) {
        expected.AppendFormat("Follows: component #{}\n", leader.slot);
    } else {
        expected.AppendFormat("Follows: {}\n", path.View());
    }

    CHECK(rig.Reads(expected.View()));
}

// --- 줄의 종류 ---

using Line = SkeletalMeshAnimationLine;

// 줄마다 종류 한 글자를 이어 쓴다: 제목 T, 내용 I, 이끄는 것 L, 0% Z, 실패 F.
struct LineSummary {
    template <typename Rig>
    LineSummary(Rig& rig, const Parts& parts) noexcept
        : text(rig.fixture.allocator), lines(rig.fixture.allocator),
          summary(rig.fixture.allocator) {
        // 앞에 다른 글이 있어도 자리는 text 안의 것이다.
        text.Append("before\n> ");
        const usize start = text.ByteCount();
        CHECK(rig.With([&](SkeletalMeshComponent& c) noexcept {
            return c.DescribeAnimation(text, parts, &lines).IsOk();
        }));
        usize next = start;
        for (const Line& line : lines) {
            // 줄은 빈틈없이 이어지고 줄 바꿈은 들지 않는다.
            CHECK(line.begin == next && text.View().Data()[line.begin + line.size] == '\n');
            next = line.begin + line.size + 1;
            constexpr char Letters[] = {'T', 'I', 'L', 'Z', 'F'};
            summary.Append(StringView(&Letters[static_cast<usize>(line.kind)], 1));
        }

        CHECK(next == text.ByteCount());
    }

    StringBuilder<TextBytes> text;
    Array<Line> lines;
    StringBuilder<64> summary;
};

TEST(SkeletalMeshAnimationText_LineKinds) {
    {
        TextRig<NodeRig> rig;
        REQUIRE(rig.ready && rig.UseGraph(rig.NewSyncGraph(false)) && rig.Tick(0.125));
        const LineSummary lines(rig, OnlyPlaybacks);
        CHECK(lines.summary.View() == StringView("TTLI"));
    }
    {
        TextRig<PostRig> rig;
        REQUIRE(rig.ready && rig.UseGraph() && rig.Tick(Quarter));
        // Speed가 0에 가까우면 둘째 클립의 가중이 0%로 보인다.
        REQUIRE(rig.Set("Speed", 0.001f) && rig.Tick(Quarter));
        CHECK(LineSummary(rig, OnlyPlaybacks).summary.View() == StringView("TTIZ"));
        CHECK(LineSummary(rig, OnlyNodes).summary.View() == StringView("TTIIIIZ"));
        CHECK(LineSummary(rig, OnlyStates).summary.View() == StringView("TTIIIIII"));
        // 막 시작해 가중이 0인 컴포지션과 로드를 기다리는 컴포지션이다.
        REQUIRE(rig.Apply(Attack, rig.Make()) && !rig.Play(Attack).IsNull());
        CHECK(LineSummary(rig, OnlyCompositions).summary.View() == StringView("TTZ"));
        REQUIRE(rig.SetGraph(AssetId{}) && rig.Tick(Quarter));
        CHECK(LineSummary(rig, NoParts).summary.View() == StringView("T"));
    }
}

// 앞에 있던 글 뒤에 붙인다. 길이가 정해진 builder에서 넘치면 잘렸다고만 알린다.
TEST(SkeletalMeshAnimationText_BoundedBuilder) {
    TextRig<PostRig> rig;
    REQUIRE(rig.ready && rig.UseGraph() && rig.Tick(Quarter));
    StringBuilder<TextBytes> whole(rig.fixture.allocator);
    whole.Append("> ");
    REQUIRE(rig.With(
        [&](SkeletalMeshComponent& c) noexcept { return c.DescribeAnimation(whole).IsOk(); }));
    CHECK(whole.View().StartsWith("> Animation graph: ", StringComparison::CaseSensitive));

    char buffer[TextBytes];
    for (usize bytes = 1; bytes < whole.View().ByteCount(); ++bytes) {
        FixedStringBuilder out(Span<char>(buffer, bytes));
        out.Append("> ");
        const usize start = out.ByteCount();
        Array<Line> lines(rig.fixture.allocator);
        CHECK(rig.With([&](SkeletalMeshComponent& c) noexcept {
            return c.DescribeAnimation(out, {}, &lines).IsOk();
        }));
        CHECK(out.Truncated());
        // 줄은 담긴 글만 덮고, 한 글자도 담지 못한 줄은 없다.
        usize next = start;
        for (const Line& line : lines) {
            CHECK(line.begin == next && line.size > 0);
            next = line.begin + line.size + 1;
        }

        CHECK(lines.IsEmpty() ? start == out.ByteCount()
                              : next == out.ByteCount() || next == out.ByteCount() + 1);
        CHECK(whole.View().StartsWith(out.View(), StringComparison::CaseSensitive));
    }
}

constexpr uint64 MaxTextAttempts = 4096;

// 글을 쓸 메모리나 모을 메모리가 모자라면 오류다. 컴포넌트는 그대로다.
TEST(SkeletalMeshAnimationText_AllocationFailures) {
    TextRig<PostRig> rig;
    REQUIRE(rig.ready && rig.UseGraph(rig.NewStateGraph()) && rig.UsePost() &&
            rig.Apply(Attack, rig.Make()) && !rig.Play(Attack).IsNull() && rig.Tick(Quarter));
    const String before = rig.Describe();
    StringBuilder<TextBytes> whole(rig.fixture.allocator);
    REQUIRE(rig.With(
        [&](SkeletalMeshComponent& c) noexcept { return c.DescribeAnimation(whole).IsOk(); }));
    NFailAllocator writing(rig.fixture.allocator);
    for (NFailAllocator* const failing : {&writing, &rig.fixture.worldAllocator}) {
        uint64 failures = 0;
        bool finished = false;
        for (uint64 attempt = 1; attempt <= MaxTextAttempts && !finished; ++attempt) {
            StringBuilder<16> out(writing);
            ErrorCode error = ErrorCode::None;
            REQUIRE(rig.With([&](SkeletalMeshComponent& c) noexcept {
                failing->FailOnAttempt(attempt);
                error = ErrorOf(c.DescribeAnimation(out));
                finished = failing->Attempts() < attempt;
                failing->DisableFailure();
                return true;
            }));
            CHECK(error == (finished ? ErrorCode::None : ErrorCode::OutOfMemory));
            // 남은 글은 늘 전체의 앞부분이다.
            CHECK(whole.View().StartsWith(out.View(), StringComparison::CaseSensitive));
            CHECK(!finished || out.View() == whole.View());
            failures += finished ? 0 : 1;
        }

        CHECK(finished && failures > 0);
        CHECK(rig.Reads(before.View()));
    }
}

// 줄의 목록을 잃어도 오류다. 남은 줄은 앞에서부터의 것이다.
TEST(SkeletalMeshAnimationText_LineAllocationFailures) {
    TextRig<PostRig> rig;
    REQUIRE(rig.ready && rig.UseGraph() && rig.Tick(Quarter));
    const LineSummary whole(rig, Parts{});
    NFailAllocator failing(rig.fixture.allocator);
    uint64 failures = 0;
    bool finished = false;
    for (uint64 attempt = 1; attempt <= MaxTextAttempts && !finished; ++attempt) {
        StringBuilder<TextBytes> out(rig.fixture.allocator);
        Array<Line> lines(failing);
        failing.FailOnAttempt(attempt);
        ErrorCode error = ErrorCode::None;
        REQUIRE(rig.With([&](SkeletalMeshComponent& c) noexcept {
            error = ErrorOf(c.DescribeAnimation(out, Parts{}, &lines));
            return true;
        }));
        finished = failing.Attempts() < attempt;
        failing.DisableFailure();
        CHECK(error == (finished ? ErrorCode::None : ErrorCode::OutOfMemory));
        CHECK(finished ? lines.Size() == whole.lines.Size() : lines.Size() < whole.lines.Size());
        failures += finished ? 0 : 1;
    }

    CHECK(finished && failures > 0);
}

// 마지막 갱신이 실패했으면 그래프의 앞 모습을 쓰지 않는다. 다음에 성공하면 다시 나온다.
TEST(SkeletalMeshAnimationText_FailedUpdate) {
    uint64 failures = 0;
    bool finished = false;
    for (uint64 attempt = 1; attempt <= MaxTextAttempts && !finished; ++attempt) {
        TextRig<PostRig> rig;
        // Slot 노드의 몫을 적는 배열은 둘을 번갈아 쓴다. 둘째 배열은 시작한 뒤의 첫 Tick에 잡는다.
        REQUIRE(rig.ready && rig.UseGraph());
        NFailAllocator& allocator = rig.fixture.worldAllocator;
        allocator.FailOnAttempt(attempt);
        const bool ticked = rig.Tick(ShortFrame);
        finished = allocator.Attempts() < attempt;
        allocator.DisableFailure();
        REQUIRE(ticked && rig.IsGraphPlaying());
        const String text = rig.Describe(OnlyPlaybacks);
        if (text.View() == StringView("Animation graph: Main (update failed)\n")) {
            ++failures;
            CHECK(LineSummary(rig, OnlyPlaybacks).summary.View() == StringView("F"));
        } else {
            CHECK(text.View().StartsWith("Animation graph: Main (playing)\nPlaybacks:\n",
                                         StringComparison::CaseSensitive));
        }

        REQUIRE(rig.Tick(ShortFrame));
        CHECK(rig.Contains("Animation graph: Main (playing)\nPlaybacks:\n", OnlyPlaybacks));
    }

    CHECK(finished && failures > 0);
}

} // namespace skeletal_mesh_animation_text_tests_file
} // namespace rocks::test
