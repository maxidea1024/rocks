#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/Graph/Preview/AnimationGraphOuterBox.h"
#include "AnimationGraphOuterTestBench.h"

#include <Core/Optional.h>
#include <Inspector/InspectorAssetEntryBox.h>
#include <TestSupport/Test.h>

// 창의 그래프를 다른 그래프의 Layer에 끼워 재생하는 시험이다(Docs/Design/AnimationGraph 27.5절):
// 끼우기, 값, 거절, 자리 옮기기, 후처리, 줄, 설정 탭의 칸, 다른 창의 대상.
namespace animation_graph_preview_outer_play_tests_file {

using namespace rocks;
using namespace rocks::editor;
using namespace rocks::editor::animation_graph_editor_test_support;
using Part = AnimationGraphPreviewPart;
using Placement = AnimationLayerPlacement;
using Rows = AnimationGraphPreviewRows;
using Shown = AnimationGraphPreviewMessage;
using inspector_rows_test_support::ShowsAs;

namespace {

constexpr uint32 MainScope = AnimationGraphPreviewValues::MainScope;
constexpr uint64 OtherSkeleton = 0x7a41;

// 바깥 그래프의 Float 파라미터에 값을 준다.
bool GiveOuter(OuterBench& bench, StringView parameter, float x) noexcept {
    AnimationGraphValue value;
    value.x = x;
    bench.Preview().GiveValue(MainScope, bench.DocumentName(parameter), AnimationValueType::Float,
                              value, Part::Outer);
    return bench.Step();
}

// 줄에 바깥 그래프의 범주가 있는지다.
bool HasOuterRoot(OuterBench& bench) noexcept {
    const Rows& lines = bench.Lines();
    for (uint32 index = 0; index < lines.RootCount(); ++index) {
        if (lines.RootKey(index) == Rows::GroupKey(MainScope, Part::Outer)) {
            return true;
        }
    }

    return false;
}

} // namespace

// --- 재생 ---

// 바깥 그래프를 재생하고 그 Layer에 이 그래프를 넣는다.
TEST(EditorAnimation_PreviewOuterPlaysThisGraphInside) {
    OuterBench bench;
    REQUIRE(bench.OpenAim() && bench.ChooseOuter(bench.hero));
    CHECK(bench.Preview().UsesOuter() && bench.Preview().OuterPath() == "Upper");
    CHECK(bench.Preview().PlayedAsset() == bench.hero);
    REQUIRE(bench.LoadOuter() && bench.Settle());
    // 바깥만 도는 동안에는 이 그래프가 돈다고 하지 않는다.
    CHECK(bench.StateOf("Upper").placement == Placement::Pending);
    CHECK(!bench.Preview().Values().Find(bench.DocumentName("Recoil"), AnimationValueType::Float));
    REQUIRE(bench.Give("Recoil", 3.0f) && GiveOuter(bench, "Mood", 2.0f));

    REQUIRE(bench.LoadLayer("Upper", bench.MakeOwn()) && bench.Settle());
    CHECK(bench.StateOf("Upper").placement == Placement::Playing);
    CHECK(bench.Preview().Message() == Shown::None && bench.window.notices == 0);
    CHECK(bench.Used("Upper/Recoil") == Optional<float>(3.0f));
    CHECK(bench.Used("Mood") == Optional<float>(2.0f));
    // Middle은 밀려났으므로 그 파라미터도 없다.
    CHECK(!bench.Used("Upper/Lean"));

    // 혼자로 돌아가면 이 그래프가 주 그래프다.
    REQUIRE(bench.ChooseOuter({}));
    CHECK(!bench.Preview().UsesOuter() && !(bench.Preview().PlayedAsset() == bench.hero));
    REQUIRE(bench.Load(bench.MakeData(bench.graphAsset)) && bench.Step());
    CHECK(bench.Used("Recoil") == Optional<float>(3.0f) && !bench.Used("Mood"));
}

// 두 그래프에 같은 이름의 파라미터가 있어도 값이 섞이지 않고, 노드의 실행 표시는 이 그래프의
// 것이다.
TEST(EditorAnimation_PreviewOuterKeepsTheGraphsApart) {
    OuterBench bench;
    REQUIRE(bench.OpenAim() && bench.AddParameter("Mood") != NoAnimationGraphMemberKey &&
            bench.Save() && bench.Settle() && bench.PlayInside("Upper"));
    REQUIRE(bench.Give("Mood", 5.0f) && GiveOuter(bench, "Mood", 2.0f));
    CHECK(bench.Used("Mood") == Optional<float>(2.0f));
    CHECK(bench.Used("Upper/Mood") == Optional<float>(5.0f));
    CHECK(bench.HasGiven("Mood", 5.0f));
    REQUIRE(bench.Step() && bench.Step());
    CHECK(bench.IsRunning(bench.clip));
}

// 이 그래프 안에서 고른 레이어는 끼운 자리의 안쪽에 준다.
TEST(EditorAnimation_PreviewOuterCarriesTheLayersOfThisGraph) {
    OuterBench bench;
    REQUIRE(bench.OpenAim() && bench.AddOwnLayer() && bench.PlayInside("Upper"));
    REQUIRE(bench.GiveInside("Speed", 4.0f));
    CHECK(bench.Used("Upper/In/Speed") == Optional<float>(4.0f));
    // 바깥 그래프가 부르는 것이라도 둘러싸지 않으면 된다. 둘러싼 Hero는 안 된다.
    CHECK(bench.Preview().CanUseLayer(bench.Place(), bench.middle));
    CHECK(!bench.Preview().CanUseLayer(bench.Place(), bench.hero));
    REQUIRE(bench.ChooseLayer(bench.middle));
    CHECK(bench.Sent("Upper/In") == bench.middle);
    REQUIRE(bench.ChooseLayer({}));
    CHECK(bench.Sent("Upper/In").IsNull());
}

// 거절되면 까닭을 띠로 말한다. 바깥은 계속 돌고, 다음 판에서 다시 넣는다.
TEST(EditorAnimation_PreviewOuterShowsWhyItWasRejected) {
    OuterBench bench;
    REQUIRE(bench.OpenAim() && bench.ChooseOuter(bench.hero) && bench.LoadOuter());
    const auto foreign = bench.MakeOwn();
    REQUIRE(foreign);
    // 방금 만든 자료라 아직 아무도 읽지 않는다.
    const_cast<AnimationGraphShared&>(*foreign).skeleton = FixedId(OtherSkeleton);
    REQUIRE(bench.LoadLayer("Upper", foreign) && bench.Settle());
    CHECK(bench.StateOf("Upper").placement == Placement::Rejected);
    CHECK(bench.Preview().Message() == Shown::OuterRejected && bench.window.notices == 0);
    CHECK(bench.Preview().CanRestart());

    // 고쳐서 저장하면 다시 준다.
    REQUIRE(bench.AddParameter("Extra") != NoAnimationGraphMemberKey && bench.Save() &&
            bench.Settle() && bench.Step() && bench.Step());
    CHECK(bench.StateOf("Upper").placement == Placement::Pending);
    REQUIRE(bench.LoadLayer("Upper", bench.MakeOwn()) && bench.Settle());
    CHECK(bench.StateOf("Upper").placement == Placement::Playing &&
          bench.Preview().Message() == Shown::None);
}

// 같은 바깥 그래프의 다른 Layer로 옮기면 앞의 자리를 비운다. 바깥 그래프는 이어서 돈다.
TEST(EditorAnimation_PreviewOuterMovesBetweenLayers) {
    OuterBench bench;
    REQUIRE(bench.OpenAim() && bench.AddOwnLayer() && bench.PlayInside("Upper"));
    REQUIRE(bench.ChooseLayer(bench.rifle));
    REQUIRE(bench.Sent("Upper/In") == bench.rifle && bench.Give("Recoil", 3.0f));
    REQUIRE(bench.ChooseOuterLayer("Upper/Deep"));
    CHECK(bench.Preview().OuterPath() == "Upper/Deep" &&
          bench.Preview().PlayedAsset() == bench.hero);
    CHECK(bench.Sent("Upper").IsNull() && bench.Sent("Upper/In").IsNull());
    CHECK(!bench.Sent("Upper/Deep").IsNull());
    REQUIRE(bench.LoadLayer("Upper/Deep", bench.MakeOwn()) && bench.Settle());
    CHECK(bench.Used("Upper/Deep/Recoil") == Optional<float>(3.0f));
    CHECK(bench.Sent("Upper/Deep/In") == bench.rifle);
}

// 메시의 후처리보다 먼저다. 비우면 후처리로 돌아간다.
TEST(EditorAnimation_PreviewOuterComesBeforePostProcess) {
    OuterBench bench;
    REQUIRE(bench.OpenAim() && bench.LoadMesh(bench.graphAsset) && bench.Step(0.0));
    REQUIRE(bench.Preview().IsPostProcess() && bench.ChooseOuter(bench.hero));
    CHECK(!bench.Preview().IsPostProcess() && bench.Preview().UsesOuter() &&
          bench.Preview().PlayedAsset() == bench.hero);
    REQUIRE(bench.ChooseOuter({}));
    CHECK(bench.Preview().IsPostProcess() && !bench.Preview().UsesOuter());
}

// 바깥 그래프가 메시의 후처리이기도 하면 두 번 돌지 않는다.
TEST(EditorAnimation_PreviewOuterThatIsThePostProcess) {
    OuterBench bench;
    REQUIRE(bench.OpenAim() && bench.LoadMesh(bench.hero) && bench.PlayInside("Upper"));
    CHECK(bench.Preview().PlayedAsset() == bench.hero && !bench.Preview().IsPostProcess());
    CHECK(bench.With([](SkeletalMeshComponent& mesh) noexcept {
        return mesh.IsAnimationGraphPlaying() && !mesh.IsPostProcessPlaying();
    }));
}

// --- 줄 ---

// 바깥 그래프의 파라미터는 맨 아래의 한 범주다. 이 그래프가 든 Layer는 없다.
TEST(EditorAnimation_PreviewOuterRows) {
    OuterBench bench;
    REQUIRE(bench.OpenAim() && !HasOuterRoot(bench) && bench.PlayInside("Upper"));
    Rows& lines = bench.Lines();
    const uint64 root = Rows::GroupKey(MainScope, Part::Outer);
    REQUIRE(HasOuterRoot(bench) && lines.RootKey(lines.RootCount() - 1) == root);
    ui::PropertyGridItem item;
    REQUIRE(lines.Describe(root, item));
    CHECK(ShowsAs(item.displayName.text, "Outer Graph: HeroGraph"));
    REQUIRE(lines.ChildCount(root) == 1);
    const uint64 mood = lines.ChildKey(root, 0);
    CHECK(mood == lines.ParameterKey(MainScope, bench.DocumentName("Mood"),
                                     AnimationValueType::Float, Part::Outer));
    REQUIRE(GiveOuter(bench, "Mood", 2.0f) && lines.Describe(mood, item));
    CHECK(item.differsFromDefault && !item.readOnly);
    lines.OnResetToDefault(mood);
    REQUIRE(bench.Step() && lines.Describe(mood, item));
    CHECK(!item.differsFromDefault && bench.Used("Mood") == Optional<float>(0.0f));

    // 안쪽 Layer로 옮기면 둘러싼 Upper의 줄이 생긴다. 바꾸면 자리가 사라지므로 읽기 전용이다.
    REQUIRE(bench.ChooseOuterLayer("Upper/Deep") && lines.ChildCount(root) == 2);
    const uint64 upper = lines.ChildKey(root, 1);
    REQUIRE(lines.ChildCount(upper) == 2 && lines.Describe(lines.ChildKey(upper, 0), item));
    CHECK(ShowsAs(item.displayName.text, "Graph") && item.readOnly && item.toolTipNote != nullptr);
    REQUIRE(lines.Describe(lines.ChildKey(upper, 1), item));
    CHECK(ShowsAs(item.displayName.text, "Lean") && !item.readOnly);

    REQUIRE(bench.ChooseOuter({}));
    CHECK(!HasOuterRoot(bench));
}

// 다른 캐릭터를 따라 하는 동안에는 바깥 그래프의 범주가 없다.
TEST(EditorAnimation_PreviewOuterRowsWhileFollowing) {
    OuterBench bench;
    REQUIRE(bench.OpenAim() && bench.PlayInside("Upper") && HasOuterRoot(bench) &&
            bench.games.Start());
    REQUIRE(!bench.AddHero(0, "Soldier", bench.MakeData(bench.graphAsset)).IsNull() &&
            bench.RunGames(2) && bench.Choose("Soldier / Body") && bench.RunGames(2) &&
            bench.Settle());
    REQUIRE(bench.Preview().IsFollowing());
    CHECK(!HasOuterRoot(bench) && bench.Preview().ShownOuter() == nullptr);
    bench.Control().ChooseTarget(AnimationGraphLiveTargetKind::Preview);
    REQUIRE(bench.Step() && bench.Settle());
    CHECK(HasOuterRoot(bench));
}

// --- 설정 탭의 칸 ---

TEST(EditorAnimation_PreviewOuterBox) {
    OuterBench bench;
    REQUIRE(bench.OpenAim());
    ui::DockManager& docks = *bench.content.docks;
    REQUIRE(docks.ActivateTab(AnimationGraphEditorPreviewSceneTab) && bench.Settle());
    const SharedPtr<AnimationGraphOuterBox> box = bench.graphWindow->OuterBox();
    REQUIRE(box && box->GraphBox() != nullptr);
    CHECK(ShowsAs(box->LayerToolTip(), "Choose the animation graph to preview in first."));
    CHECK(!box->LayerBox()->IsEnabled());

    REQUIRE(bench.ChooseOuter(bench.hero) && !box->NeedsUpdate());
    CHECK(ShowsAs(box->LayerToolTip(), "The Layer node that plays this graph in the preview."));
    CHECK(box->LayerBox()->IsEnabled());
    CHECK(inspector_rows_test_support::HasText(box.Get(), "HeroGraph") &&
          inspector_rows_test_support::HasText(box.Get(), "Upper"));

    REQUIRE(bench.ChooseOuterLayer("Upper/Deep"));
    CHECK(inspector_rows_test_support::HasText(box.Get(), "Upper/Deep"));
    // 창을 닫은 뒤에는 아무 일도 하지 않는다.
    bench.CloseContent();
    CHECK(!box->NeedsUpdate());
    box->Update();
}

// --- 다른 창 ---

// 바깥 그래프를 재생하는 창을 보면, 그 창이 자리를 옮겨도 같은 그래프를 계속 본다.
TEST(EditorAnimation_PreviewOuterOfAWatchedWindow) {
    OuterBench bench;
    REQUIRE(bench.OpenAim() && bench.AddOwnLayer() && bench.PlayInside("Upper"));
    const AssetId idle = bench.idle;
    const AssetId hero = bench.hero;
    bench.SwapWindow();
    bench.graphAsset = idle;
    REQUIRE(bench.Open() && bench.Attach() && bench.Watch() && bench.Frame());
    REQUIRE(bench.List().Size() == 1 && bench.Choose("Aim (in HeroGraph) / Upper / In") &&
            bench.Step());
    CHECK(bench.Kind() == AnimationGraphLiveTargetKind::Window);
    CHECK(bench.Control().Place().path == "Upper/In");

    bench.SwapWindow();
    REQUIRE(bench.ChooseOuterLayer("Upper/Deep") &&
            bench.LoadLayer("Upper/Deep", bench.MakeOwn()) && bench.Settle());
    bench.SwapWindow();
    REQUIRE(bench.Step() && bench.Step());
    CHECK(bench.Kind() == AnimationGraphLiveTargetKind::Window);
    CHECK(bench.Control().Place().path == "Upper/Deep/In");

    // Hero의 창에서는 가장 바깥의 것이다.
    bench.CloseContent();
    bench.graphAsset = hero;
    REQUIRE(bench.Open() && bench.Attach() && bench.Watch() && bench.Frame());
    REQUIRE(bench.List().Size() == 1 && bench.Choose("Aim (in HeroGraph)"));
    CHECK(bench.Control().Place().path.IsEmpty());
}

} // namespace animation_graph_preview_outer_play_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
