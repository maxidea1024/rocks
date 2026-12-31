#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/Graph/AnimationGraphNodeActions.h"
#include "AnimationGraphOuterTestBench.h"

#include <AnimationGraph/AnimationGraph.generated.h>
#include <AnimationGraph/AnimationGraph.h>
#include <TestSupport/Test.h>
#include <UiFramework/Controls/NumericEntryBox.h>

// 창의 그래프를 끼워 볼 바깥 그래프와 Layer를 고르는 시험이다(Docs/Design/AnimationGraph 27.5절):
// 에셋에 적기, 실행 취소, 고를 수 있는 것, 하지 못하는 까닭.
namespace animation_graph_preview_outer_tests_file {

using namespace rocks;
using namespace rocks::editor;
using namespace rocks::editor::animation_graph_editor_test_support;
using State = AnimationGraphOuterState;
using Shown = AnimationGraphPreviewMessage;

namespace {

constexpr uint64 MissingGraphId = 0x7a31;

// 바깥 그래프에서 path인 묶음의 번호다. 없으면 0이다.
uint32 GroupOf(OuterBench& bench, StringView path) noexcept {
    const Name name = bench.DocumentName(path);
    const auto groups = bench.Outer().Current()->tree.Groups();
    for (uint32 index = 1; index < groups.Size(); ++index) {
        if (groups[index].path == name) {
            return index;
        }
    }

    return 0;
}

} // namespace

// 둘을 함께 적는다. 실행 취소 한 단계다.
TEST(EditorAnimation_PreviewOuterIsWrittenToTheGraph) {
    OuterBench bench;
    REQUIRE(bench.OpenAim());
    CHECK(bench.Outer().State() == State::Alone && bench.Outer().Current() == nullptr);
    const usize undos = bench.UndoCount();
    REQUIRE(bench.ChooseOuter(bench.hero));
    CHECK(bench.UndoCount() == undos + 1 && bench.window.notices == 0);
    CHECK(bench.Outer().State() == State::Ready && bench.Outer().Graph() == bench.hero);
    CHECK(bench.HasLayers("Upper", "Upper/Deep") && bench.HasOuterLayer("Upper"));
    bool isWritten = false;
    REQUIRE(bench.ReadGraph([&](const AnimationGraph& graph) noexcept {
        isWritten = graph.previewOuterGraph.asset == bench.hero &&
                    graph.previewLayer == bench.DocumentName("Upper");
    }));
    CHECK(isWritten);

    REQUIRE(bench.ChooseOuterLayer("Upper/Deep") && bench.UndoCount() == undos + 2);
    CHECK(bench.HasOuterLayer("Upper/Deep") && bench.Outer().State() == State::Ready);
    REQUIRE(bench.Undo());
    CHECK(bench.HasOuterLayer("Upper"));
    REQUIRE(bench.Undo());
    CHECK(bench.Outer().State() == State::Alone && bench.Outer().Graph().IsNull() &&
          bench.HasOuterLayer(""));
    REQUIRE(bench.Redo());
    CHECK(bench.Outer().State() == State::Ready && bench.HasOuterLayer("Upper"));

    // 비우면 둘 다 비운다.
    REQUIRE(bench.ChooseOuter({}));
    CHECK(bench.Outer().State() == State::Alone && bench.HasOuterLayer("") && bench.HasLayers());
}

// 지금 이름의 Layer가 새 그래프에도 있으면 둔다. 없으면 첫 것이다.
TEST(EditorAnimation_PreviewOuterKeepsTheLayerName) {
    OuterBench bench;
    REQUIRE(bench.OpenAim());
    const AssetId aim = bench.graphAsset;
    bench.CloseContent();
    const AssetId both = bench.MakeOuter("/Game/Both", "Mood", bench.idle, "Lower", "Upper");
    const AssetId bare = bench.MakeOuter("/Game/Bare", "Mood", bench.idle);
    REQUIRE(!both.IsNull() && !bare.IsNull() && bench.Reopen(aim));

    REQUIRE(bench.ChooseOuter(both) && bench.Outer().Layers().Size() == 2);
    CHECK(bench.Outer().Layer() == bench.Outer().Layers()[0]);
    REQUIRE(bench.ChooseOuterLayer("Upper") && bench.ChooseOuter(bench.hero));
    CHECK(bench.HasOuterLayer("Upper"));
    REQUIRE(bench.ChooseOuterLayer("Upper/Deep") && bench.ChooseOuter(both));
    CHECK(bench.Outer().Layer() == bench.Outer().Layers()[0]);

    // Layer가 하나도 없다.
    REQUIRE(bench.ChooseOuter(bare));
    CHECK(bench.Outer().State() == State::NoLayer && bench.HasOuterLayer(""));
    CHECK(bench.Preview().Message() == Shown::NoOuterLayer && !bench.Preview().UsesOuter());
}

// 이 그래프가 부르는 것과 자기 자신, 없는 것은 고를 수 없다.
TEST(EditorAnimation_PreviewOuterRefusesRecursion) {
    OuterBench bench;
    REQUIRE(bench.OpenAim());
    CHECK(bench.Outer().CanUse(bench.hero) && bench.Outer().CanUse(bench.idle));
    CHECK(!bench.Outer().CanUse(bench.graphAsset) && !bench.Outer().CanUse({}));
    CHECK(!bench.Outer().CanUse(FixedId(MissingGraphId)));
    // Aim이 Middle을 부르면 Middle 안에 넣을 수 없다. Hero의 Upper는 Middle을 대신하므로 된다.
    bench.layer = bench.AddLayer(OuterBench::OwnLayerName, bench.middle);
    REQUIRE(!(bench.layer == Guid{}) && bench.Settle());
    CHECK(!bench.Outer().CanUse(bench.middle) && !bench.Outer().CanUse(bench.idle));
    REQUIRE(bench.Outer().CanUse(bench.hero) && bench.ChooseOuter(bench.hero));
    CHECK(bench.HasLayers("Upper") && bench.Outer().State() == State::Ready);

    // 고른 뒤에 그렇게 되면 까닭을 말하고 혼자 재생한다.
    REQUIRE(bench.ChooseOuterLayer("Upper/Deep"));
    CHECK(bench.Outer().State() == State::Recursive && bench.Outer().LayerGroup() == 0);
    CHECK(bench.Preview().Message() == Shown::OuterRecursive && !bench.Preview().UsesOuter());
}

// 고른 Layer를 둘러싼 묶음과, 그 노드의 핀이 정하는 파라미터다.
TEST(EditorAnimation_PreviewOuterKnowsTheNode) {
    OuterBench bench;
    REQUIRE(bench.OpenAim() && bench.ChooseOuter(bench.hero));
    const uint32 upper = GroupOf(bench, "Upper");
    const uint32 deep = GroupOf(bench, "Upper/Deep");
    REQUIRE(upper != 0 && deep != 0);
    CHECK(bench.Outer().LayerGroup() == upper && !bench.Outer().IsAroundLayer(deep) &&
          !bench.Outer().IsAroundLayer(upper));
    REQUIRE(bench.ChooseOuterLayer("Upper/Deep"));
    CHECK(bench.Outer().LayerGroup() == deep && bench.Outer().IsAroundLayer(upper) &&
          !bench.Outer().IsAroundLayer(deep));
    CHECK(!bench.Outer().HasPin(bench.DocumentName("Speed")));

    // 바깥 그래프의 창에서 핀을 내면 저장하지 않아도 안다.
    const AssetId aim = bench.graphAsset;
    bench.CloseContent();
    REQUIRE(bench.Reopen(bench.middle));
    const Guid node = bench.FindNode(AnimationLayerNodeKey);
    REQUIRE(!(node == Guid{}));
    bench.graphWindow->NodeActions()->AddParameterPins(node, bench.DocumentName("Speed"));
    REQUIRE(bench.Save() && bench.Settle() && bench.Reopen(aim));
    CHECK(bench.Outer().State() == State::Ready &&
          bench.Outer().HasPin(bench.DocumentName("Speed")));

    // 핀이 정하는 이 그래프의 파라미터는 읽기만 하고, 도는 값을 보인다.
    REQUIRE(bench.AddParameter("Speed") != NoAnimationGraphMemberKey && bench.Save() &&
            bench.PlayInside("Upper/Deep"));
    const auto describe = [&](StringView parameter) noexcept {
        ui::PropertyGridItem item;
        CHECK(bench.Lines().Describe(
            bench.Lines().ParameterKey(AnimationGraphPreviewValues::MainScope,
                                       bench.DocumentName(parameter), AnimationValueType::Float),
            item));
        return item;
    };
    const ui::PropertyGridItem speed = describe("Speed");
    CHECK(speed.readOnly && speed.toolTipNote != nullptr);
    CHECK(!describe("Recoil").readOnly);
    const auto cell = bench.Lines().MakeValueElement(speed, bench.screen.allocator);
    REQUIRE(cell);
    ui::NumericEntryBox* const box =
        inspector_rows_test_support::Part<ui::NumericEntryBox>(cell.Value());
    REQUIRE(box != nullptr);
    CHECK(!box->IsEnabled() && box->Value());
}

// 읽을 수 없는 그래프는 고르지 못한다. 이미 적힌 것이면 까닭을 말한다.
TEST(EditorAnimation_PreviewOuterThatIsMissing) {
    OuterBench bench;
    REQUIRE(bench.OpenAim());
    const usize undos = bench.UndoCount();
    REQUIRE(bench.ChooseOuter(FixedId(MissingGraphId)));
    CHECK(bench.window.notices == 1 && bench.UndoCount() == undos);
    CHECK(bench.Outer().State() == State::Alone);

    REQUIRE(bench.EditGraph("previewOuterGraph", [](AnimationGraph& graph, ObjectHandle) noexcept {
        return graph.previewOuterGraph.TryAssign(FixedId(MissingGraphId), {}).IsOk();
    }));
    REQUIRE(bench.Step(0.0) && bench.Settle());
    CHECK(bench.Outer().State() == State::Unreadable && bench.HasLayers());
    CHECK(bench.Preview().Message() == Shown::OuterUnreadable);
    CHECK(!bench.Preview().UsesOuter() && bench.Preview().ShownOuter() == nullptr);
    // 열 수 없는 것을 프레임마다 다시 열지 않는다.
    CHECK(!bench.Outer().NeedsRead());
    REQUIRE(bench.ChooseOuter({}));
    CHECK(bench.Outer().State() == State::Alone);
}

// 저장하면 창을 다시 열어도 남아 있다. 바깥 그래프의 Layer가 사라졌다 돌아오면 저절로 따라간다.
TEST(EditorAnimation_PreviewOuterFollowsTheOuterGraph) {
    OuterBench bench;
    REQUIRE(bench.OpenAim() && bench.ChooseOuter(bench.hero) && bench.Save() && bench.Settle());
    const AssetId aim = bench.graphAsset;
    const AssetId middle = bench.middle;
    REQUIRE(bench.Reopen(aim) && bench.Settle());
    CHECK(bench.Outer().State() == State::Ready && bench.HasOuterLayer("Upper"));

    REQUIRE(bench.Reopen(bench.hero));
    const Guid node = bench.FindNode(AnimationLayerNodeKey);
    REQUIRE(!(node == Guid{}) && bench.SetLayer(node, "Torso", middle) && bench.Save() &&
            bench.Settle() && bench.Reopen(aim) && bench.Settle());
    CHECK(bench.Outer().State() == State::NoLayer && bench.HasOuterLayer("Upper") &&
          bench.HasLayers("Torso", "Torso/Deep"));
    CHECK(bench.Preview().Message() == Shown::NoOuterLayer);

    REQUIRE(bench.Reopen(bench.hero) && bench.SetLayer(node, "Upper", middle) && bench.Save() &&
            bench.Settle() && bench.Reopen(aim) && bench.Settle());
    CHECK(bench.Outer().State() == State::Ready);
}

// 준 값과 고른 레이어는 비웠다가 같은 그래프로 돌아오면 남아 있다. 다른 그래프면 새것이다.
TEST(EditorAnimation_PreviewOuterKeepsItsValues) {
    OuterBench bench;
    REQUIRE(bench.OpenAim() && bench.ChooseOuter(bench.hero));
    const Name mood = bench.DocumentName("Mood");
    AnimationGraphValue value;
    value.x = 2.0f;
    bench.Preview().GiveValue(AnimationGraphPreviewValues::MainScope, mood,
                              AnimationValueType::Float, value, AnimationGraphPreviewPart::Outer);
    const auto given = [&]() noexcept {
        const AnimationGraphPreviewValues* const values =
            bench.Preview().FindValues(AnimationGraphPreviewPart::Outer);
        return values != nullptr && values->Find(mood, AnimationValueType::Float) != nullptr;
    };
    REQUIRE(given() && bench.ChooseOuter({}) && bench.ChooseOuter(bench.hero));
    CHECK(given());
    REQUIRE(bench.ChooseOuter(bench.middle) && bench.ChooseOuter(bench.hero));
    CHECK(!given());
    // 이 그래프의 값이 아니다.
    CHECK(bench.Preview().Values().Find(mood, AnimationValueType::Float) == nullptr);
}

// --- 안내 글 ---

TEST(EditorAnimation_PreviewOuterMessages) {
    using animation_edits_test_support::ShowsAs;
    AnimationGraphPreviewStatus status;
    status.mesh = AnimationPreviewMeshChoice::Chosen;
    status.isPlaying = true;
    const auto choose = [&](State state) noexcept {
        status.outer = state;
        return ChooseAnimationGraphPreviewMessage(status);
    };
    CHECK(choose(State::Alone) == Shown::None && choose(State::Ready) == Shown::None);
    // 후처리의 글보다 먼저고, 이 그래프의 오류보다 나중이다.
    status.hasWrongInputs = true;
    CHECK(choose(State::Unreadable) == Shown::OuterUnreadable);
    CHECK(choose(State::NoProgram) == Shown::OuterErrors);
    CHECK(choose(State::NoLayer) == Shown::NoOuterLayer);
    CHECK(choose(State::Recursive) == Shown::OuterRecursive);
    status.isOuterRejected = true;
    CHECK(choose(State::Ready) == Shown::OuterRejected);
    CHECK(choose(State::NoLayer) == Shown::NoOuterLayer);
    status.unshown = UnshownEditsReason::MissingReference;
    CHECK(choose(State::Ready) == Shown::MissingAsset);
    status.hasErrors = true;
    CHECK(choose(State::Ready) == Shown::LastValid);

    AnimationGraphOuterNames names;
    names.graph = Text(Invariant("Hero"));
    CHECK(ShowsAs(AnimationGraphPreviewMessageText(Shown::NoOuterLayer, names),
                  "No layer of Hero is chosen; previewing this graph alone"));
    names.layer = Text(Invariant("Upper"));
    names.reason = Text(Invariant("Aim is for another skeleton"));
    CHECK(ShowsAs(AnimationGraphPreviewMessageText(Shown::OuterUnreadable, names),
                  "Hero could not be read; previewing this graph alone"));
    CHECK(ShowsAs(AnimationGraphPreviewMessageText(Shown::OuterErrors, names),
                  "Hero has errors; previewing this graph alone"));
    CHECK(ShowsAs(AnimationGraphPreviewMessageText(Shown::NoOuterLayer, names),
                  "Hero has no layer named Upper; previewing this graph alone"));
    CHECK(ShowsAs(AnimationGraphPreviewMessageText(Shown::OuterRecursive, names),
                  "Hero uses this graph around the layer Upper; previewing this graph alone"));
    CHECK(ShowsAs(AnimationGraphPreviewMessageText(Shown::OuterRejected, names),
                  "Hero cannot play this graph in the layer Upper: Aim is for another skeleton"));
    CHECK(!IsCenterMessage(Shown::OuterRejected) && NamesOuterGraph(Shown::OuterErrors) &&
          !NamesOuterGraph(Shown::LastValid));
}

} // namespace animation_graph_preview_outer_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
