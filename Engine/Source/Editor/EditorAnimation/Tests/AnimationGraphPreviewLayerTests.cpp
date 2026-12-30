#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AnimationGraphLayerTestBench.h"

#include <Core/Optional.h>
#include <EditorAnimation/AnimationGraphEditorIds.h>
#include <Inspector/InspectorAssetEntryBox.h>
#include <TestSupport/Test.h>

#include <Base/InitializerList.h>

// 그래프 창의 미리 보기에서 레이어를 갈아 보는 시험이다(Docs/Design/AnimationGraph 27.4절): 고르기,
// 줄, 값, 거절, 순환, 후처리, 따라 하기.
namespace animation_graph_preview_layer_tests_file {

using namespace rocks;
using namespace rocks::editor;
using namespace rocks::editor::animation_graph_editor_test_support;

namespace {

using inspector_rows_test_support::HasText;
using inspector_rows_test_support::Part;
using inspector_rows_test_support::ShowsAs;
using Rows = AnimationGraphPreviewRows;
using Placement = AnimationLayerPlacement;

constexpr uint64 MissingGraphId = 0x7a21;

ui::PropertyGridItem ItemOf(LayerBench& bench, uint64 key) noexcept {
    ui::PropertyGridItem item;
    CHECK(key != 0 && bench.Lines().Describe(key, item));
    return item;
}

// 레이어 줄에 노란 까닭이 있는지다.
bool IsWarned(LayerBench& bench) noexcept {
    return !ItemOf(bench, bench.LayerKey()).nameWarning.text.IsEmpty();
}

} // namespace

// --- 줄 ---

// 레이어의 첫 줄이 그래프다. 고르면 그 그래프의 파라미터가 보이고, 비우면 돌아온다.
TEST(EditorAnimation_PreviewLayerRowChoosesTheGraph) {
    LayerBench bench;
    REQUIRE(bench.PlayLayered() && bench.Group() != nullptr);
    const uint64 group = bench.GroupKey();
    const uint64 key = bench.LayerKey();
    const usize undos = bench.UndoCount();
    REQUIRE(bench.Lines().ChildCount(group) == 2 && bench.Lines().ChildKey(group, 0) == key);
    ui::PropertyGridItem item = ItemOf(bench, key);
    CHECK(ShowsAs(item.displayName.text, "Graph") && !item.readOnly && !item.differsFromDefault);
    const auto cell = bench.Lines().MakeValueElement(item, bench.screen.allocator);
    REQUIRE(cell);
    // 비었으면 기본 그래프의 이름을 보인다.
    CHECK(HasText(cell.Value().Get(), "Idle"));

    REQUIRE(bench.ChooseLayer(bench.rifle) && bench.Group() != nullptr);
    CHECK(bench.Preview().ChosenLayer(bench.Place()) == bench.rifle);
    CHECK(bench.Group()->graph == bench.rifle && bench.Group()->defaultGraph == bench.idle);
    // 줄의 키가 같아 펼침이 남는다.
    CHECK(bench.GroupKey() == group && bench.LayerKey() == key);
    CHECK(ItemOf(bench, key).differsFromDefault && HasText(cell.Value().Get(), "Rifle"));
    REQUIRE(bench.Lines().ChildCount(group) == 2);
    CHECK(ShowsAs(ItemOf(bench, bench.Lines().ChildKey(group, 1)).displayName.text, "Recoil"));

    bench.Lines().OnResetToDefault(key);
    REQUIRE(bench.Settle());
    CHECK(bench.Preview().ChosenLayer(bench.Place()).IsNull());
    CHECK(bench.Group()->graph == bench.idle && !ItemOf(bench, key).differsFromDefault);
    // 에셋의 편집이 아니다.
    CHECK(bench.UndoCount() == undos);
}

// 파라미터가 없는 레이어의 묶음도 보인다.
TEST(EditorAnimation_PreviewLayerWithoutParametersIsShown) {
    LayerBench bench;
    REQUIRE(bench.OpenLayered());
    const AssetId main = bench.graphAsset;
    bench.CloseContent();
    const AssetId bare = bench.MakeGraph("/Game/Bare", {});
    REQUIRE(!bare.IsNull() && bench.Reopen(main));
    REQUIRE(bench.SetLayer(bench.layer, LayerBench::LayerName, bare) && bench.Settle());
    REQUIRE(bench.Group() != nullptr && bench.Group()->graph == bare);
    CHECK(bench.Lines().ChildCount(bench.GroupKey()) == 1);
    CHECK(bench.Lines().ChildKey(bench.GroupKey(), 0) == bench.LayerKey());
}

// --- 컴포넌트 ---

TEST(EditorAnimation_PreviewLayerPlaysTheChoice) {
    LayerBench bench;
    REQUIRE(bench.PlayLayered() && bench.GiveInside("Speed", 3.0f));
    CHECK(bench.Used("Upper/Speed") == Optional<float>(3.0f));
    const Name path = bench.Group()->path;
    CHECK(bench.Preview().PlayedLayer(path) == bench.idle);

    REQUIRE(bench.ChooseLayer(bench.rifle));
    CHECK(bench.Sent("Upper") == bench.rifle);
    CHECK(bench.StateOf("Upper").placement == Placement::Pending && !IsWarned(bench));
    REQUIRE(bench.GiveInside("Recoil", 5.0f) &&
            bench.LoadLayer("Upper", bench.MakeData(bench.rifle)));
    CHECK(bench.StateOf("Upper").placement == Placement::Playing);
    CHECK(bench.Preview().PlayedLayer(path) == bench.rifle);
    CHECK(bench.Used("Upper/Recoil") == Optional<float>(5.0f));
    CHECK(!bench.Used("Upper/Speed"));

    // 되돌리면 앞서 준 값도 돌아온다.
    REQUIRE(bench.ChooseLayer({}) && bench.Step());
    CHECK(bench.Sent("Upper").IsNull() && bench.Preview().PlayedLayer(path) == bench.idle);
    CHECK(bench.Used("Upper/Speed") == Optional<float>(3.0f));
    // 기본 그래프를 고른 것은 비운 것이다.
    REQUIRE(bench.ChooseLayer(bench.idle));
    CHECK(bench.Preview().ChosenLayer(bench.Place()).IsNull() && bench.Sent("Upper").IsNull());
}

// 열려 있지 않던 그래프는 고른 때 연다.
TEST(EditorAnimation_PreviewLayerOpensTheGraph) {
    LayerBench bench;
    REQUIRE(bench.OpenLayered() && bench.editing.ClosePackage(bench.rifle, true));
    REQUIRE(bench.assets.Packages().Find(bench.rifle) == nullptr);
    REQUIRE(bench.ChooseLayer(bench.rifle));
    CHECK(bench.assets.Packages().Find(bench.rifle) != nullptr);
    CHECK(bench.Group()->isReadable && bench.Group()->parameters.Size() == 1);

    REQUIRE(bench.ChooseLayer(FixedId(MissingGraphId)) && !bench.Group()->isReadable);
    const uint64 group = bench.GroupKey();
    REQUIRE(bench.Lines().ChildCount(group) == 2);
    const ui::PropertyGridItem item = ItemOf(bench, bench.Lines().ChildKey(group, 1));
    CHECK(ShowsAs(item.displayName.text, "This graph could not be read"));
}

// 이름을 바꾸면 새 판이 도는 때 새 이름으로 옮긴다. 옛 이름에는 남지 않는다.
TEST(EditorAnimation_PreviewLayerFollowsARename) {
    LayerBench bench;
    REQUIRE(bench.PlayLayered() && bench.ChooseLayer(bench.rifle) &&
            bench.LoadLayer("Upper", bench.MakeData(bench.rifle)));
    REQUIRE(bench.SetLayer(bench.layer, "Torso", bench.idle) && bench.Settle() && bench.Step());
    CHECK(bench.Sent("Upper") == bench.rifle);
    REQUIRE(bench.PlayDocument() && bench.Step());
    CHECK(bench.Sent("Torso") == bench.rifle && bench.Sent("Upper").IsNull());
    CHECK(bench.window.notices == 0);
}

// 후처리로 재생해도 같다. 메시를 다시 넣으면 다시 준다.
TEST(EditorAnimation_PreviewLayerOfAPostProcess) {
    LayerBench bench;
    REQUIRE(bench.OpenLayered() && bench.LoadMesh(bench.graphAsset) &&
            bench.Load(bench.MakeData(bench.graphAsset)));
    REQUIRE(bench.Preview().IsPostProcess() && bench.ChooseLayer(bench.rifle));
    CHECK(bench.Sent("Upper") == bench.rifle);
    REQUIRE(bench.LoadMesh(bench.graphAsset) && bench.Load(bench.MakeData(bench.graphAsset)) &&
            bench.Step());
    CHECK(bench.Sent("Upper") == bench.rifle);
}

// --- 거절 ---

// 맞지 않으면 까닭을 줄에 보이고 한 번 알린다. 앞의 그래프가 돈다. 고쳐지면 다시 넣는다.
TEST(EditorAnimation_PreviewLayerShowsWhyItWasRejected) {
    LayerBench bench;
    REQUIRE(bench.PlayLayered() && bench.GiveInside("Speed", 3.0f) &&
            bench.ChooseLayer(bench.rifle));
    auto foreign = bench.MakeData(bench.rifle);
    REQUIRE(foreign);
    // 방금 만든 자료라 아직 아무도 읽지 않는다.
    const_cast<AnimationGraphShared&>(*foreign).skeleton = FixedId(MissingGraphId);
    const int32 notices = bench.window.notices;
    REQUIRE(bench.LoadLayer("Upper", foreign) && bench.Settle());
    CHECK(bench.StateOf("Upper").placement == Placement::Rejected && IsWarned(bench));
    CHECK(ShowsAs(bench.Preview().LayerIssue(bench.Place()), "Rifle is for another skeleton"));
    CHECK(bench.window.notices == notices + 1);
    // 도는 것은 기본 그래프이므로 그 값이 간다.
    CHECK(bench.Used("Upper/Speed") == Optional<float>(3.0f));
    REQUIRE(bench.Step() && bench.Step() && bench.Settle());
    CHECK(bench.window.notices == notices + 1);
    CHECK(bench.Preview().ChosenLayer(bench.Place()) == bench.rifle);

    // 다시 고르면 다시 준다.
    REQUIRE(bench.ChooseLayer(bench.rifle));
    CHECK(!IsWarned(bench) && bench.StateOf("Upper").placement == Placement::Pending);
    REQUIRE(bench.LoadLayer("Upper", bench.MakeData(bench.rifle)) && bench.Settle());
    CHECK(bench.StateOf("Upper").placement == Placement::Playing && !IsWarned(bench));
}

// 거절된 뒤에 노드의 이름을 바꿔도 새 이름으로 다시 준다. 컴포넌트가 버린 옛 이름은 새 판에 없다.
TEST(EditorAnimation_PreviewLayerRenamedAfterARejection) {
    LayerBench bench;
    REQUIRE(bench.PlayLayered() && bench.ChooseLayer(bench.rifle));
    auto foreign = bench.MakeData(bench.rifle);
    REQUIRE(foreign);
    // 방금 만든 자료라 아직 아무도 읽지 않는다.
    const_cast<AnimationGraphShared&>(*foreign).skeleton = FixedId(MissingGraphId);
    REQUIRE(bench.LoadLayer("Upper", foreign) && bench.Settle());
    REQUIRE(bench.StateOf("Upper").placement == Placement::Rejected &&
            bench.Sent("Upper").IsNull());

    const int32 notices = bench.window.notices;
    REQUIRE(bench.SetLayer(bench.layer, "Torso", bench.idle) && bench.PlayDocument() &&
            bench.Step());
    CHECK(bench.Sent("Torso") == bench.rifle && bench.window.notices == notices);
    REQUIRE(bench.LoadLayer("Torso", bench.MakeData(bench.rifle)) && bench.Settle());
    CHECK(bench.StateOf("Torso").placement == Placement::Playing && !IsWarned(bench));
}

// 재생하고 있는 레이어가 다른 창의 편집으로 둘러싼 그래프를 부르게 되면 기본으로 돌아간다. 아직
// 저장하지 않은 편집도 같다.
TEST(EditorAnimation_PreviewLayerBecomesRecursive) {
    LayerBench bench;
    REQUIRE(bench.PlayLayered() && bench.ChooseLayer(bench.rifle) &&
            bench.LoadLayer("Upper", bench.MakeData(bench.rifle)));
    REQUIRE(bench.StateOf("Upper").placement == Placement::Playing);
    const AssetId main = bench.graphAsset;
    bench.SwapWindow();
    bench.graphAsset = bench.rifle;
    const bool isEdited = bench.Open() && bench.Attach() &&
                          !(bench.AddLayer("Back", main) == Guid{}) && bench.Settle() &&
                          bench.content.commands->Execute(AnimationGraphEditorCompileCommand) &&
                          bench.Settle();
    bench.SwapWindow();
    REQUIRE(isEdited && bench.Step(0.0) && bench.Settle() && bench.Step());
    REQUIRE(bench.Group() != nullptr);
    CHECK(bench.Group()->isRecursive && bench.Group()->graph == bench.idle && IsWarned(bench));
    CHECK(bench.Sent("Upper").IsNull());
    CHECK(bench.Preview().ChosenLayer(bench.Place()) == bench.rifle);
}

// 둘러싼 그래프를 부르는 그래프는 고를 수 없다. 다른 창의 편집으로 그렇게 되면 기본으로 돌아간다.
TEST(EditorAnimation_PreviewLayerRefusesRecursion) {
    LayerBench bench;
    REQUIRE(bench.OpenLayered());
    CHECK(bench.Preview().CanUseLayer(bench.Place(), bench.rifle));
    CHECK(!bench.Preview().CanUseLayer(bench.Place(), bench.graphAsset));
    CHECK(!bench.Preview().CanUseLayer(bench.Place(), FixedId(MissingGraphId)));

    const AssetId main = bench.graphAsset;
    bench.CloseContent();
    REQUIRE(bench.OpenMembers("/Game/Loop"));
    const AssetId loop = bench.graphAsset;
    REQUIRE(!(bench.AddLayer("Back", main) == Guid{}) && bench.Save());
    REQUIRE(bench.Reopen(main) && bench.PlayDocument());
    CHECK(!bench.Preview().CanUseLayer(bench.Place(), loop));

    REQUIRE(bench.ChooseLayer(loop) && bench.Group() != nullptr);
    CHECK(bench.Group()->isRecursive && bench.Group()->graph == bench.idle);
    CHECK(bench.Sent("Upper").IsNull() && IsWarned(bench));
    CHECK(ShowsAs(bench.Preview().LayerIssue(bench.Place()),
                  "Loop calls a graph that this node is in, so the layer cannot play it"));
}

// --- 따라 하기 ---

// 따라 하는 동안에는 그 캐릭터의 그래프를 보이고, 이 창의 것과 다르면 안쪽 줄을 숨긴다.
TEST(EditorAnimation_PreviewLayerWhileFollowing) {
    LayerBench bench;
    REQUIRE(bench.PlayLayered() && bench.games.Start());
    const auto data = bench.MakeData(bench.graphAsset);
    const ObjectHandle hero = bench.AddHero(0, "Hero", data);
    REQUIRE(!hero.IsNull() && bench.RunGames(2) && bench.Choose("Hero / Body") &&
            bench.RunGames(2) && bench.Settle());
    REQUIRE(bench.Preview().IsFollowing());
    const uint64 group = bench.GroupKey();
    CHECK(bench.Preview().PlayedLayer(bench.Group()->path) == bench.idle);
    CHECK(bench.Lines().ChildCount(group) == 2);
    const ui::PropertyGridItem item = ItemOf(bench, bench.LayerKey());
    CHECK(item.readOnly && item.toolTipNote != nullptr && !item.differsFromDefault);

    const auto rifle = bench.MakeData(bench.rifle);
    SoftObjectRef<AnimationGraph> reference(bench.host.allocator);
    const Name upper = bench.meshes.Intern("Upper");
    REQUIRE(rifle && reference.TryAssign(bench.rifle, {}));
    REQUIRE(bench.WithHero(hero, [&](SkeletalMeshComponent& mesh) noexcept {
        return mesh.SetAnimationLayer(upper, reference) &&
               mesh.ApplyLoadedAnimationLayer(upper, bench.rifle, rifle);
    }));
    REQUIRE(bench.RunGames(2) && bench.Settle());
    CHECK(bench.Preview().PlayedLayer(bench.Group()->path) == bench.rifle);
    CHECK(bench.Lines().ChildCount(group) == 1);
    const auto cell =
        bench.Lines().MakeValueElement(ItemOf(bench, bench.LayerKey()), bench.screen.allocator);
    REQUIRE(cell);
    CHECK(HasText(cell.Value().Get(), "Rifle"));
    // 이 창의 고름은 그대로다.
    CHECK(bench.Preview().ChosenLayer(bench.Place()).IsNull());
}

} // namespace animation_graph_preview_layer_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
