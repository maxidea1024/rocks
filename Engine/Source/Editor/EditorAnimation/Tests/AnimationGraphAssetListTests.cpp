#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/Graph/Assets/AnimationGraphAssetList.h"
#include "AnimationGraphEditorTestBench.h"

#include <Animation/AnimationClip.generated.h>
#include <Animation/AnimationClip.h>
#include <Animation/Blend/AnimationBlend.generated.h>
#include <Animation/Blend/AnimationBlend.h>
#include <Animation/Composition/AnimationComposition.generated.h>
#include <Animation/Composition/AnimationComposition.h>
#include <EditorAnimation/AnimationGraphEditorIds.h>
#include <ToolElements/Docking/DockManager.h>

// 그래프 창의 Asset Browser 탭 시험이다(Docs/Design/AnimationGraph 27.3절).
namespace rocks::editor::animation_graph_asset_list_tests {

using namespace animation_graph_editor_test_support;

constexpr uint64 HorseWalkId = ExtraId + 0x50;
constexpr uint64 AttackId = ExtraId + 0x51;
constexpr uint64 NewClipId = ExtraId + 0x52;
constexpr uint64 HorseGraphId = ExtraId + 0x53;
constexpr uint64 NextClipId = ExtraId + 0x54;

struct ListBench : GraphEditorBench {
    bool OpenList() noexcept {
        return ready && Register() && OpenNew();
    }

    bool SetSkeleton(uint64 id) noexcept {
        const auto object = OpenAssetObject(assets.Packages(), graphAsset);
        return object &&
               assets.Change<AnimationGraph>(object.Value(), [&](AnimationGraph& graph) noexcept {
                   return assets.Packages().Registry().SetReference(
                       assets.Packages().Access(), object.Value(), graph.skeleton,
                       id == 0 ? ObjectHandle{} : assets.Asset(id));
               });
    }

    bool Shows(uint64 id) const noexcept {
        return picked.filter.Execute(FixedId(id));
    }

    ui::DockManager& Docks() noexcept {
        return *content.docks;
    }
};

// 이 그래프와 스켈레톤이 같은 애니메이션 에셋을 보이고, 끌 수 있다.
TEST(EditorAnimation_GraphAssetListShowsUsableAssets) {
    ListBench bench;
    const int32 before = bench.pickers;
    REQUIRE(bench.OpenList());
    CHECK(bench.pickers == before + 1);
    CHECK(bench.Docks().IsOpen(AnimationGraphEditorAssetBrowserTab) &&
          bench.Docks().IsActive(AnimationGraphEditorPreviewParametersTab));
    const AssetPickerConfig& config = bench.picked;
    CHECK(config.allowDragging && !config.focusSearch && config.view == AssetPickerViewMode::List);
    CHECK(config.selection == AssetPickerSelectionMode::Multi);
    CHECK(bench.pickedTypes.Size() == 4 &&
          bench.pickedTypes.Contains(ObjectTypeIdOf<AnimationClip>()) &&
          bench.pickedTypes.Contains(ObjectTypeIdOf<AnimationBlend>()) &&
          bench.pickedTypes.Contains(ObjectTypeIdOf<AnimationComposition>()) &&
          bench.pickedTypes.Contains(ObjectTypeIdOf<AnimationGraph>()));

    REQUIRE(bench.assets.MakeClip("/Game/HorseWalk", HorseWalkId, OtherSkeletonId) &&
            bench.assets.Create<AnimationComposition>("/Game/Attack", AttackId) &&
            bench.assets.Create<AnimationGraph>("/Game/AG_Horse", HorseGraphId));
    CHECK(bench.Shows(WalkId) && bench.Shows(BlendId) && !bench.Shows(HorseWalkId));
    // 스켈레톤을 고르지 않은 것이다.
    CHECK(!bench.Shows(AttackId) && !bench.Shows(HorseGraphId));
    // 열린 컴포지션의 스켈레톤은 저장하지 않아도 본다.
    REQUIRE(bench.assets.Change<AnimationComposition>(
        bench.assets.Asset(AttackId), [&](AnimationComposition& composition) noexcept {
            return bench.assets.Packages().Registry().SetReference(
                bench.assets.Packages().Access(), bench.assets.Asset(AttackId),
                composition.skeleton, bench.assets.Asset(SkeletonId));
        }));
    CHECK(bench.Shows(AttackId));
    CHECK(!config.filter.Execute(bench.graphAsset));
}

// 가려진 동안에는 다시 거르지 않고, 보일 때 한 번 한다.
TEST(EditorAnimation_GraphAssetListRefreshesWhenShown) {
    ListBench bench;
    REQUIRE(bench.OpenList());
    const int32 made = bench.pickers;
    int32 refreshes = bench.pickerRefreshes;
    REQUIRE(bench.assets.MakeClip("/Game/NewClip", NewClipId, SkeletonId) && bench.Frame());
    CHECK(bench.pickerRefreshes == refreshes);

    REQUIRE(bench.Docks().ActivateTab(AnimationGraphEditorAssetBrowserTab) && bench.Frame());
    CHECK(bench.pickerRefreshes == refreshes + 1);
    refreshes = bench.pickerRefreshes;
    REQUIRE(bench.Frame());
    CHECK(bench.pickerRefreshes == refreshes);
    REQUIRE(bench.assets.MakeClip("/Game/NextClip", NextClipId, SkeletonId) && bench.Frame());
    CHECK(bench.pickerRefreshes == refreshes + 1);

    // 그래프의 스켈레톤을 바꾸면 그 스켈레톤의 것을, 비우면 모두 보인다.
    refreshes = bench.pickerRefreshes;
    REQUIRE(bench.SetSkeleton(OtherSkeletonId) && bench.Frame());
    CHECK(bench.pickerRefreshes == refreshes + 1 && !bench.Shows(WalkId));
    REQUIRE(bench.SetSkeleton(0) && bench.Frame());
    CHECK(bench.pickerRefreshes == refreshes + 2 && bench.Shows(WalkId));

    // 닫았다 다시 열어도 같은 목록이다.
    REQUIRE(bench.Docks().CloseTab(AnimationGraphEditorAssetBrowserTab) && bench.Frame() &&
            bench.Docks().OpenTab(AnimationGraphEditorAssetBrowserTab) && bench.Frame());
    CHECK(bench.pickers == made);
}

TEST(EditorAnimation_GraphAssetListOpensAndStops) {
    ListBench bench;
    REQUIRE(bench.OpenList());
    // 클립의 편집기가 없어 알린다.
    const AssetId chosen[] = {FixedId(WalkId)};
    bench.picked.onConfirmed.Execute(chosen);
    CHECK(bench.window.notices == 1 && ShowsAs(bench.window.notice, "Walk could not be opened"));

    // 놓은 창은 아무것도 보이지 않고 열지 않는다.
    bench.graphWindow->Release();
    CHECK(!bench.picked.filter.Execute(FixedId(WalkId)));
    bench.picked.onConfirmed.ExecuteIfBound(chosen);
    CHECK(bench.window.notices == 1);

    AnimationGraphAssetListArgs none;
    auto list = SharedPtr<AnimationGraphAssetList>::TryMake(bench.screen.allocator);
    REQUIRE(list);
    CHECK(list.Value()->Start(Move(none)).Error() == ErrorCode::InvalidArgument);
    auto docks =
        SharedPtr<ui::DockManager>::TryMake(bench.screen.allocator, bench.screen.allocator);
    REQUIRE(docks);
    CHECK(list.Value()->AddTab(*docks.Value()).Error() == ErrorCode::NotReady);
}

// 선택기가 없는 셸에서는 탭 없이 연다.
TEST(EditorAnimation_GraphAssetListNeedsAPicker) {
    ListBench bench;
    REQUIRE(bench.ready && bench.Register());
    bench.browsing.SetPickerSource(nullptr, {});
    REQUIRE(bench.OpenNew());
    CHECK(!bench.Docks().FindTabInfo(AnimationGraphEditorAssetBrowserTab));
    CHECK(bench.Docks().IsActive(AnimationGraphEditorPreviewParametersTab));
}

} // namespace rocks::editor::animation_graph_asset_list_tests

#endif // ROCKS_WITH_EDITOR_DATA
