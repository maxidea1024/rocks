#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/Toolbox/EditSkinWeightsLayout.h"
#include "../Private/Toolbox/MeshToolGroups.h"
#include "SkeletalMeshModelingTestSupport.h"

#include <MeshModelingTools/Tools/EditSkinWeightsToolSettings.generated.h>
#include <MeshModelingTools/Tools/EditSkinWeightsToolSettings.h>
#include <ToolElements/Dialogs/MessageDialog.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Controls/CheckBox.h>
#include <UiFramework/Controls/SegmentedControl.h>
#include <UiFramework/Controls/TextComboBox.h>
#include <UiFramework/Layout/ExpandableArea.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiFramework/Layout/WrapStack.h>
#include <UiFramework/Popups/MenuAnchor.h>

// Toolbox 탭, viewport의 수락 단추, 도구를 켜고 끄는 단추의
// 시험이다(Docs/Design/MeshModeling 4.4절).
namespace mesh_toolbox_tests_file {

using namespace skeletal_mesh_modeling_test;

bool IsShown(const ui::Element& element) noexcept {
    return element.GetVisibility() != ui::Visibility::Collapsed;
}

// 묶음은 정한 차례로 나오고, 도구가 없는 묶음은 없고, 모르는 묶음은 뒤에 온다.
TEST(MeshToolbox_Groups) {
    SystemAllocator allocator;
    editor::MeshToolRegistry registry(allocator);
    MeshToolToken tokens[4];
    const StringView groups[] = {"Custom", "Model", "Skin", "Model"};
    const StringView ids[] = {"A", "B", "C", "D"};
    for (usize index = 0; index < 4; ++index) {
        editor::MeshToolDesc desc;
        desc.id = ids[index];
        desc.displayName = Text::FromValue(ids[index]);
        desc.group = groups[index];
        desc.make = Delegate<Result<UniquePtr<editor::MeshTool>>(Allocator&)>::CreateLambda(
            [](Allocator&) noexcept {
                return Result<UniquePtr<editor::MeshTool>>::Failure(ErrorCode::NotReady);
            });
        auto added = registry.Register(Move(desc));
        REQUIRE(added);
        tokens[index] = Move(added.Value());
    }

    Array<StringView> shown(allocator);
    REQUIRE(editor::CollectMeshToolGroups(registry, shown));
    REQUIRE(shown.Size() == 3u);
    CHECK(shown[0] == "Skin" && shown[1] == "Model" && shown[2] == "Custom");
    CHECK(ShowsAs(editor::LookOfMeshToolGroup("Skin").toolTip, "Edit Skin Weights"));
    CHECK(ShowsAs(editor::LookOfMeshToolGroup("Custom").name, "Custom"));
}

// 처음에는 Skin 묶음의 도구가 보이고, 묶음을 고르면 도구가 바뀐다.
TEST(MeshToolbox_SelectsGroup) {
    ModelingBench bench;
    REQUIRE(bench.ready);
    bench.Frame();
    editor::MeshToolbox& toolbox = *bench.modeling->Toolbox();
    CHECK(toolbox.Groups()->ChildCount() == 2u && toolbox.Tools()->ChildCount() == 1u &&
          bench.modeling->Group() == "Skin");

    // 고른 묶음이 비면 남은 첫 묶음으로 간다.
    bench.paintToken.Reset();
    CHECK(toolbox.Tools()->ChildCount() == 0u);
    bench.Frame();
    bench.Frame();
    CHECK(bench.modeling->Group() == "Deform" && toolbox.Groups()->ChildCount() == 1u &&
          toolbox.Tools()->ChildCount() == 1u);
}

// 도구를 켜면 이름과 설정이 보이고 에셋 편집 설정이 접힌다. 끝나면 설정을 놓고 다시 편다.
TEST(MeshToolbox_ActiveTool) {
    ModelingBench bench;
    REQUIRE(bench.ready);
    bench.Frame();
    editor::MeshToolbox& toolbox = *bench.modeling->Toolbox();
    editor::MeshToolAssetPanel& asset = *toolbox.AssetPanel();
    CHECK(!toolbox.Settings()->IsShowingGrid() && asset.Area()->IsExpanded() &&
          asset.Lods()->IsEnabled());

    bench.modeling->StartTool("Move");
    bench.Frame();
    CHECK(!bench.Session().Settings().IsNull() && toolbox.Settings()->IsShowingGrid());
    CHECK(!asset.Area()->IsExpanded() && !asset.Lods()->IsEnabled());

    bench.modeling->CancelTool();
    CHECK(!toolbox.Settings()->IsShowingGrid() && asset.Area()->IsExpanded());

    // 도구가 켜진 채 등록을 놓아도 놓인 글과 객체를 쥐지 않는다.
    bench.modeling->StartTool("Move");
    bench.Frame();
    bench.moveToken.Reset();
    CHECK(!bench.Session().IsActive() && !toolbox.Settings()->IsShowingGrid() &&
          !bench.modeling->Overlay()->IsShown());
    bench.Frame();
    CHECK(toolbox.Groups()->ChildCount() == 1u);
}

// 붓의 설정은 지금 통하는 방식의 것만 보인다. 막대로 고른 것과 되돌린 것이 서로 맞는다.
TEST(MeshToolbox_SkinWeightSettings) {
    ModelingBench bench;
    REQUIRE(bench.ready);
    ToolProbe probe;
    MeshToolToken token;
    REQUIRE(bench.AddTool("Weights", "Skin", TypeIdOf<editor::EditSkinWeightsToolSettings>(), probe,
                          token));
    bench.modeling->StartTool("Weights");
    bench.Frame();
    editor::MeshToolbox& toolbox = *bench.modeling->Toolbox();
    const auto settings = [&bench]() noexcept {
        ObjectRegistry& objects = bench.History().Registry();
        auto borrowed = objects.Resolve<editor::EditSkinWeightsToolSettings>(
            objects.OwnerAccess(), bench.Session().Settings());
        CHECK(borrowed);
        return borrowed.Value().Get().Value();
    };
    const auto shows = [&toolbox](StringView row) noexcept {
        SystemAllocator allocator;
        String id(allocator);
        CHECK(id.TryAssign("EditSkinWeightsToolSettings/") && id.TryAppend(row));
        return toolbox.Settings()->FindField(id.View()).IsValid();
    };
    const auto follow = [&bench, &toolbox]() noexcept {
        toolbox.ScheduleRefresh();
        bench.Frame();
        toolbox.Settings()->FlushPending();
        bench.Frame();
    };
    CHECK(shows("Brush/Radius") && shows("Brush/Strength") && shows("Brush/Falloff"));
    CHECK(!shows("Brush/Accumulate") && !shows("Mesh Display/ColorRamp"));

    using Layout = editor::EditSkinWeightsLayout;
    const SharedPtr<ui::SegmentedControl> modes = toolbox.SkinWeights()->BarOf(Layout::Bar::Mode);
    REQUIRE(modes && modes->SegmentCount() == 4u);
    CHECK(toolbox.SkinWeights()->BarOf(Layout::Bar::Falloff)->SegmentCount() == 2u);
    Press(*modes->Segment(1));
    CHECK(settings()->mode == editor::EditSkinWeightsMode::Replace);
    REQUIRE(bench.History().Undo());
    CHECK(settings()->mode == editor::EditSkinWeightsMode::Add);

    // Shift를 누르는 동안 Relax의 행이 보인다.
    settings()->shownMode = editor::EditSkinWeightsMode::Relax;
    follow();
    CHECK(shows("Brush/Accumulate"));
    CHECK(toolbox.SkinWeights()
              ->BarOf(Layout::Bar::Mode)
              ->HasValue(static_cast<uint64>(editor::EditSkinWeightsMode::Relax)));
    settings()->shownMode = editor::EditSkinWeightsMode::Add;
    follow();
    CHECK(!shows("Brush/Accumulate"));

    Press(*toolbox.SkinWeights()->BarOf(Layout::Bar::Color)->Segment(1));
    CHECK(settings()->colorMode == editor::EditSkinWeightsColor::Ramp);
    follow();
    CHECK(shows("Mesh Display/ColorRamp"));
}

// 도구가 포인터 옆에 쓰는 글은 도구와 함께 사라진다.
TEST(MeshToolOverlay_PointerText) {
    ModelingBench bench;
    REQUIRE(bench.ready);
    bench.modeling->StartTool("Move");
    bench.Frame();
    editor::MeshToolOverlay& overlay = *bench.modeling->Overlay();
    CHECK(!IsShown(*overlay.PointerText()));
    bench.modeling->Editing().ShowPointerText(Text(Invariant("Radius: 20")), {40.0, 30.0});
    bench.Frame();
    CHECK(IsShown(*overlay.PointerText()));
    bench.modeling->CancelTool();
    bench.Frame();
    CHECK(!IsShown(*overlay.PointerText()) && bench.modeling->Editing().PointerText().IsEmpty());
}

// 아래 판의 단추는 도구가 없고 적용할 것이 있을 때만 켜진다. 콤보는 원본이 있는 LOD만 보인다.
TEST(MeshToolbox_AssetPanel) {
    ModelingBench bench;
    REQUIRE(bench.ready);
    bench.Frame();
    editor::MeshToolAssetPanel& asset = *bench.modeling->Toolbox()->AssetPanel();
    CHECK(!asset.ApplyButton()->IsEnabled() && !asset.DiscardButton()->IsEnabled());
    CHECK(asset.Lods()->SelectedIndex() == 0 && asset.Lods()->OptionCount() == 2u);

    bench.modeling->StartTool("Move");
    bench.modeling->AcceptTool(false);
    bench.Frame();
    CHECK(asset.ApplyButton()->IsEnabled() && asset.DiscardButton()->IsEnabled());
    Press(*asset.ApplyButton());
    CHECK(bench.AssetX() == 10.0);
    bench.Frame();
    CHECK(!asset.ApplyButton()->IsEnabled());

    bench.Host().SetLod(1);
    bench.Frame();
    CHECK(asset.Lods()->SelectedIndex() == 1);
}

// 도구가 켜진 동안만 뜨고, 마지막에 고른 대로 나뉜 단추가 바뀐다. 수락할 수 없으면 꺼진다.
TEST(MeshToolOverlay_Buttons) {
    ModelingBench bench;
    REQUIRE(bench.ready);
    bench.Frame();
    editor::MeshToolOverlay& overlay = *bench.modeling->Overlay();
    CHECK(!overlay.IsShown() && overlay.Parent() != nullptr);

    bench.modeling->StartTool("Move");
    bench.Frame();
    CHECK(overlay.IsShown() && IsShown(*overlay.ApplyButton()) && !IsShown(*overlay.ExitButton()) &&
          IsShown(*overlay.CancelButton()) && overlay.ApplyButton()->IsEnabled());
    bench.modeling->AcceptTool(false);
    bench.Frame();
    CHECK(!overlay.IsShown());

    bench.move.canAccept = false;
    bench.modeling->StartTool("Move");
    bench.Frame();
    CHECK(!IsShown(*overlay.ApplyButton()) && IsShown(*overlay.ExitButton()) &&
          !overlay.ExitButton()->IsEnabled() && !overlay.MoreButton()->IsEnabled() &&
          overlay.CancelButton()->IsEnabled());
    Press(*overlay.CancelButton());
    CHECK(!bench.Session().IsActive());

    // 완료하는 도구는 취소가 없다.
    bench.move.canAccept = true;
    bench.move.hasAccept = false;
    bench.modeling->StartTool("Move");
    bench.Frame();
    CHECK(!IsShown(*overlay.CancelButton()) && overlay.ExitButton()->IsEnabled());
    Press(*overlay.ExitButton());
    CHECK(!bench.Session().IsActive());
}

// 끄면 도구를 끝내고 설정에 남긴다. 적용하지 않은 변경이 있으면 답을 기다린다.
TEST(MeshModeling_TogglesTools) {
    ModelingBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.modeling->AreToolsOn());
    bench.move.canAccept = false;
    bench.modeling->StartTool("Move");
    bench.modeling->SetToolsOn(false);
    CHECK(!bench.modeling->AreToolsOn() && !bench.preferences.EditingTools() &&
          !bench.Session().IsActive() && !bench.modeling->CanStartTool("Move"));
    bench.modeling->SetToolsOn(true);
    bench.Frame();
    CHECK(bench.modeling->AreToolsOn() && bench.preferences.EditingTools());

    bench.move.canAccept = true;
    bench.modeling->StartTool("Move");
    bench.modeling->SetToolsOn(false);
    CHECK(bench.modeling->AreToolsOn() && !bench.Session().IsActive() &&
          bench.modeling->Editing().UnappliedCount() == 1u);
    bench.modeling->TakeAnswer(ui::AppReturnType::Cancel);
    CHECK(bench.modeling->AreToolsOn() && bench.AssetX() == 0.0);
    bench.modeling->TakeAnswer(ui::AppReturnType::Yes);
    CHECK(!bench.modeling->AreToolsOn() && bench.AssetX() == 10.0);

    bench.modeling->SetToolsOn(true);
    bench.Frame();
    bench.move.x = 30.0;
    bench.modeling->StartTool("Move");
    bench.modeling->AcceptTool(false);
    bench.modeling->TakeAnswer(ui::AppReturnType::No);
    CHECK(!bench.modeling->AreToolsOn() && bench.AssetX() == 10.0);
}

// 꺼 둔 설정이면 꺼진 채 열린다.
TEST(MeshModeling_OpensOff) {
    ModelingBench bench(false);
    REQUIRE(bench.ready);
    bench.Frame();
    CHECK(!bench.modeling->AreToolsOn() && bench.modeling->CanToggleTools() &&
          !IsShown(*bench.modeling->Toolbox()->Groups()));
    bench.modeling->SetToolsOn(true);
    bench.Frame();
    CHECK(bench.modeling->CanStartTool("Move") && IsShown(*bench.modeling->Toolbox()->Groups()));
}

// 창이 사라진 뒤에도 남은 단추는 아무 일도 하지 않는다.
TEST(MeshModeling_OutlivedByItsElements) {
    ModelingBench bench;
    REQUIRE(bench.ready);
    bench.modeling->StartTool("Move");
    bench.Frame();
    const ui::DockManager* const docks = &bench.Host().Docks();
    CHECK(bench.windows.Find(docks).Get() != nullptr);
    ui::Button* const button = bench.modeling->Overlay()->CancelButton();
    const SharedPtr<ui::Element> cancel = button->Parent()->FindChild(button);
    REQUIRE(cancel);
    bench.screen->window->window->Release();
    bench.modeling = nullptr;
    CHECK(bench.windows.IsEmpty() && bench.windows.Find(docks).Get() == nullptr &&
          bench.move.alive == 0u);
    Press(*cancel);
}

} // namespace mesh_toolbox_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
