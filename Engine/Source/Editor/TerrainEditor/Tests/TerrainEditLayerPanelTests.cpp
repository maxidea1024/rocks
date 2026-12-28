// 지형 패널의 Edit Layers 묶음 시험이다(Docs/Design/Terrain 8.11.3절 — 에디터 데이터 빌드): 보이는
// 도구, 줄의 차례와 칸, 더하기와 지우기, 이름과 알파, 메뉴, 끌어 옮기기, 안내, Inspector.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Base/InitializerList.h>
#include <Object/NativeClass.h>
#include <Terrain/EditLayers/TerrainSplineLayer.generated.h>
#include <Terrain/EditLayers/TerrainStandardLayer.generated.h>
#include <Terrain/TerrainSettings.h>
#include <TestSupport/Test.h>
#include <ToolElements/Controls/InlineEditableText.h>
#include <ToolElements/Controls/NoticeBox.h>
#include <UiCore/DragEvent.h>
#include <UiCore/Element.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Controls/NumericEntryBox.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Menus/MenuRow.h>
#include <UiFramework/Popups/MenuAnchor.h>

#include "../Private/EditLayers/TerrainEditLayerEditing.h"
#include "../Private/EditLayers/TerrainEditLayerEntry.h"
#include "../Private/EditLayers/TerrainEditLayerList.h"
#include "../Private/Panel/EditLayers/TerrainEditLayerCommands.h"
#include "../Private/Panel/EditLayers/TerrainEditLayerDragOperation.h"
#include "../Private/Panel/EditLayers/TerrainEditLayerListView.h"
#include "../Private/Panel/EditLayers/TerrainEditLayerRow.h"
#include "TerrainLayerRowsTestSupport.h"

namespace rocks::test::terrain_editor::edit_layer_panel_tests_file {

using namespace layer_rows_support;

namespace {

constexpr float EditPanelDragStep = 20.0f;
constexpr int32 EditPanelDragSteps = 3;

// 안내의 차례다(TerrainEditLayerSection::MakeList).
enum class EditLayerNotice : uint8 {
    Block,
    Refusal
};

// Edit Layers 묶음을 화면에 붙인 장면이다. 처음에는 "Layer" 하나뿐이고 Paint 도구다.
struct EditLayerPanelScene : LayerRowsScene {
    using LayerRowsScene::LayerRowsScene;

    bool StartPanel(AssetEnv& env) noexcept {
        return StartLayers(env) && MakePanel() && Update() && ShowRows();
    }

    bool ShowRows() noexcept {
        return LayerRowsScene::ShowRows("EditLayers", "EditLayerList");
    }

    TerrainEditLayerEditing& Edit() noexcept {
        return Mode()->EditLayers();
    }

    TerrainEditLayerListView& View() noexcept {
        auto* view = Part<TerrainEditLayerListView>(list);
        CHECK(view != nullptr);
        return *view;
    }

    ui::Button& AddButton() noexcept {
        auto* button = Part<ui::Button>(header);
        CHECK(button != nullptr);
        return *button;
    }

    // 이름이 name인 줄이다. 없으면 null이다.
    SharedPtr<TerrainEditLayerRow> Row(StringView name) noexcept {
        for (const SharedPtr<TerrainEditLayerRow>& row : View().Rows()) {
            if (row->NameText()->GetText() == name) {
                return row;
            }
        }

        return {};
    }

    // 표준 layer 하나를 맨 위에 만들고 화면에 보인다.
    bool AddLayer() noexcept {
        return Edit().Create(ObjectTypeIdOf<TerrainStandardLayer>()) != Guid{} && Show();
    }

    // 보이는 줄의 이름이 위부터 names인지다.
    bool ShowsLayers(Span<const StringView> names) noexcept {
        const Span<const SharedPtr<TerrainEditLayerRow>> rows = View().Rows();
        if (rows.Size() != names.Size()) {
            return false;
        }

        for (usize index = 0; index < names.Size(); ++index) {
            if (!(rows[index]->NameText()->GetText() == names[index])) {
                return false;
            }
        }

        return true;
    }

    const TerrainEditLayerEntry& Entry(const TerrainEditLayerRow& row) noexcept {
        const TerrainEditLayerEntry* entry = Mode()->EditLayerList().Find(row.Layer());
        CHECK(entry != nullptr);
        return *entry;
    }

    // cell에 올리면 보이는 툴팁이 text인지다.
    static bool Tips(ui::Element& cell, StringView text) noexcept {
        auto tip = cell.MakeToolTip();
        usize skip = 0;
        const auto* label = tip ? FindPart<ui::TextLabel>(tip.Value().Get(), skip) : nullptr;
        return label != nullptr && label->GetText() == text;
    }

    // notice 상자가 text를 보이는지다. text가 비면 접혀 있어야 한다.
    bool Notices(EditLayerNotice notice, StringView text) noexcept {
        auto* box = Part<ui::NoticeBox>(list, static_cast<usize>(notice));
        CHECK(box != nullptr);
        const bool isShown = box != nullptr && box->GetVisibility() == ui::Visibility::Visible;
        return isShown ? box->Message() == text : box != nullptr && text.IsEmpty();
    }

    // row의 메뉴를 열어 text를 고른다. 켜진 항목이 없으면 거짓이다.
    bool ChooseFor(TerrainEditLayerRow& row, StringView text) noexcept {
        Click(row, input::MouseButton::Right);
        ui::MenuAnchor& menu = *View().Menu();
        CHECK(menu.IsOpen());
        return Choose(menu, text);
    }

    // row의 메뉴에 text가 있는지다. 메뉴는 닫는다.
    bool Offers(TerrainEditLayerRow& row, StringView text) noexcept {
        Click(row, input::MouseButton::Right);
        ui::MenuAnchor& menu = *View().Menu();
        const bool found = menu.IsOpen() && MenuRowOf(menu, text) != nullptr;
        menu.Close();
        return found;
    }

    // 마지막 물음이 text인지다.
    bool Asks(int32 count, StringView text) noexcept {
        return editLayerQuestion.askCount == count && PanelShowsAs(editLayerQuestion.message, text);
    }

    // 마지막 물음에 예라고 답한다.
    bool Accept() noexcept {
        editLayerQuestion.accept.Execute();
        return Show();
    }

    usize Undos() noexcept {
        return Level().UndoCount();
    }
};

} // namespace

// New와 영역을 칠하는 도구를 뺀 모든 도구에서, 대상 지형이 있을 때 보인다.
TEST(TerrainEditLayerPanel_ShownByTool) {
    AssetEnv env;
    REQUIRE(env.Ready());
    PanelScene scene(env);
    REQUIRE(scene.Start(env) && scene.MakePanel());
    using Kind = TerrainToolKind;
    for (usize index = 0; index < TerrainToolKindCount; ++index) {
        const Kind tool = static_cast<Kind>(index);
        REQUIRE(scene.Mode()->SetTool(tool) && scene.Update());
        const bool isShown = tool != Kind::New && tool != Kind::Mask && tool != Kind::PaintMask;
        CHECK(scene.Mode()->ShowsEditLayers() == isShown);
        CHECK((scene.RowKey("EditLayers") != 0) == isShown);
        CHECK((scene.RowKey("EditLayerList") != 0) == isShown);
    }
}

TEST(TerrainEditLayerPanel_NeedsTerrain) {
    AssetEnv env;
    REQUIRE(env.Ready());
    PanelScene scene(env);
    REQUIRE(scene.Start(env, false) && scene.MakePanel());
    for (const TerrainToolKind tool : {TerrainToolKind::New, TerrainToolKind::Sculpt}) {
        (void)scene.Mode()->SetTool(tool);
        REQUIRE(scene.Update());
        CHECK(!scene.Mode()->ShowsEditLayers() && scene.RowKey("EditLayers") == 0);
    }
}

// 줄은 위 layer부터고, 값만 바뀌면 줄을 다시 쓴다.
TEST(TerrainEditLayerPanel_RowsShowLayers) {
    AssetEnv env;
    REQUIRE(env.Ready());
    EditLayerPanelScene scene(env);
    REQUIRE(scene.StartPanel(env));
    CHECK(scene.HeaderText() == "1 Edit Layer" && scene.ShowsLayers({{"Layer"}}));
    const SharedPtr<TerrainEditLayerRow> bottom = scene.Row("Layer");
    REQUIRE(bottom);
    CHECK(!bottom->DeleteButton()->IsEnabled());
    REQUIRE(scene.AddLayer());
    CHECK(scene.HeaderText() == "2 Edit Layers" && scene.ShowsLayers({{"Layer1", "Layer"}}));
    CHECK(scene.Row("Layer") == bottom && bottom->DeleteButton()->IsEnabled());

    // Paint 도구의 알파는 weight의 것이고, Sculpt 도구로 바꾸면 높이의 것이다.
    REQUIRE(scene.Edit().SetAlpha(bottom->Layer(), 0.25f) && scene.Show());
    CHECK(bottom->AlphaBox()->Value() == Optional<double>(0.25));
    REQUIRE(scene.Mode()->SetToolMode(TerrainToolMode::Sculpt) && scene.Update());
    REQUIRE(scene.ShowRows());
    CHECK(scene.Row("Layer")->AlphaBox()->Value() == Optional<double>(1.0));
    // 구멍에는 알파가 없다. 자리는 남는다.
    REQUIRE(scene.Mode()->SetTool(TerrainToolKind::Visibility) && scene.Update());
    REQUIRE(scene.ShowRows());
    CHECK(scene.Row("Layer")->AlphaCell()->GetVisibility() == ui::Visibility::Hidden);

    REQUIRE(scene.Level().Undo() && scene.Level().Undo() && scene.Show());
    CHECK(scene.HeaderText() == "1 Edit Layer" && scene.ShowsLayers({{"Layer"}}));
    CHECK(scene.HasNoLogs());
}

TEST(TerrainEditLayerPanel_SelectsRow) {
    AssetEnv env;
    REQUIRE(env.Ready());
    EditLayerPanelScene scene(env);
    REQUIRE(scene.StartPanel(env) && scene.AddLayer());
    const SharedPtr<TerrainEditLayerRow> bottom = scene.Row("Layer");
    const SharedPtr<TerrainEditLayerRow> upper = scene.Row("Layer1");
    REQUIRE(bottom && upper);
    TerrainEditLayerCommands& commands = *scene.View().Commands();
    CHECK(commands.IsSelected(upper->Layer()) && !commands.IsSelected(bottom->Layer()));
    EditLayerPanelScene::Click(*bottom, input::MouseButton::Left);
    CHECK(scene.Mode()->EditLayer() == bottom->Layer());
    CHECK(commands.IsSelected(bottom->Layer()) && !commands.IsSelected(upper->Layer()));
}

// 눈과 잠금은 누를 때마다 undo 하나다. 잠근 줄은 잠금과 보기 말고는 꺼진다.
TEST(TerrainEditLayerPanel_TogglesState) {
    AssetEnv env;
    REQUIRE(env.Ready());
    EditLayerPanelScene scene(env);
    REQUIRE(scene.StartPanel(env) && scene.AddLayer());
    const SharedPtr<TerrainEditLayerRow> row = scene.Row("Layer1");
    REQUIRE(row);
    const usize undo = scene.Undos();
    PressElement(*row->EyeButton());
    REQUIRE(scene.Show());
    CHECK(!scene.Entry(*row).isVisible && scene.Undos() == undo + 1);
    PressElement(*row->EyeButton());
    REQUIRE(scene.Show());
    CHECK(scene.Entry(*row).isVisible && scene.Undos() == undo + 2);

    PressElement(*row->LockButton());
    REQUIRE(scene.Show());
    CHECK(scene.Entry(*row).isLocked && scene.Undos() == undo + 3);
    CHECK(!row->EyeButton()->IsEnabled() && !row->DeleteButton()->IsEnabled());
    CHECK(!row->AlphaCell()->IsEnabled() && row->NameText()->IsReadOnly());
    CHECK(row->LockButton()->IsEnabled() && row->InspectButton()->IsEnabled());
    CHECK(scene.Tips(*row->NameText(), "Cannot rename a locked edit layer"));
    // 숫자 칸에 올려도 값이 아니라 까닭이다.
    CHECK(!row->AlphaBox()->IsEnabled());
    CHECK(scene.Tips(*row->AlphaBox(), "Cannot change the alpha of a locked edit layer"));
    PressElement(*row->LockButton());
    REQUIRE(scene.Show());
    CHECK(!scene.Entry(*row).isLocked && row->EyeButton()->IsEnabled());
    CHECK(row->AlphaCell()->IsEnabled() && !row->NameText()->IsReadOnly());
    CHECK(scene.Tips(*row->NameText(), "Rename the edit layer"));
    CHECK(scene.Tips(*row->AlphaBox(), "Set the edit layer's alpha"));
    CHECK(scene.HasNoLogs());
}

// 더하기는 종류를 고르고 나서 만든다. 만들 수 없으면 까닭을 창으로 보인다.
TEST(TerrainEditLayerPanel_AddsKind) {
    AssetEnv env;
    REQUIRE(env.Ready());
    EditLayerPanelScene scene(env);
    REQUIRE(scene.StartPanel(env));
    const usize undo = scene.Undos();
    PressElement(scene.AddButton());
    REQUIRE(scene.Show());
    CHECK(scene.editLayerQuestion.kindCount == 1 && scene.Undos() == undo);
    scene.editLayerQuestion.kind.Execute(ObjectTypeIdOf<TerrainSplineLayer>());
    REQUIRE(scene.Show());
    CHECK(scene.ShowsLayers({{"Splines", "Layer"}}) && scene.Undos() == undo + 1);
    CHECK(scene.Mode()->EditLayer() == scene.Row("Splines")->Layer());
    CHECK(scene.editLayerQuestion.refusalCount == 0);

    PressElement(scene.AddButton());
    REQUIRE(scene.editLayerQuestion.kindCount == 2);
    scene.editLayerQuestion.kind.Execute(ObjectTypeIdOf<TerrainSplineLayer>());
    REQUIRE(scene.Show());
    CHECK(scene.editLayerQuestion.refusalCount == 1);
    CHECK(PanelShowsAs(
        scene.editLayerQuestion.refusal,
        "Cannot create layer of type Splines : 1 layer of this type already exists and only 1 is "
        "allowed"));
    // 창으로 보였으므로 목록 아래에는 남지 않는다.
    CHECK(scene.Notices(EditLayerNotice::Refusal, "") && scene.Undos() == undo + 1);

    const int32 limit = TerrainSettings(env.allocator).maxNumberOfLayers;
    for (int32 count = 2; count < limit; ++count) {
        CHECK(scene.AddButton().IsEnabled());
        REQUIRE(scene.AddLayer());
    }

    CHECK(!scene.AddButton().IsEnabled());
}

TEST(TerrainEditLayerPanel_AsksBeforeDeleting) {
    AssetEnv env;
    REQUIRE(env.Ready());
    EditLayerPanelScene scene(env);
    REQUIRE(scene.StartPanel(env) && scene.AddLayer());
    PressElement(*scene.Row("Layer1")->DeleteButton());
    CHECK(scene.Asks(1, "The layer Layer1 will be deleted. Continue?"));
    // 답하지 않으면 그대로다.
    CHECK(scene.Show() && scene.ShowsLayers({{"Layer1", "Layer"}}));
    REQUIRE(scene.Accept());
    CHECK(scene.ShowsLayers({{"Layer"}}));
    REQUIRE(scene.Level().Undo() && scene.Show());
    CHECK(scene.ShowsLayers({{"Layer1", "Layer"}}));

    // 창이 열린 동안 잠기면 지우지 않고 까닭을 남긴다.
    PressElement(*scene.Row("Layer1")->DeleteButton());
    REQUIRE(scene.Edit().SetLocked(scene.Row("Layer1")->Layer(), true));
    REQUIRE(scene.Accept());
    CHECK(scene.ShowsLayers({{"Layer1", "Layer"}}));
    CHECK(scene.Notices(EditLayerNotice::Refusal, "Cannot delete a locked edit layer"));
}

// 이름은 메뉴에서 고치기 시작한다. 쓸 수 없는 이름은 확정되지 않는다.
TEST(TerrainEditLayerPanel_Renames) {
    AssetEnv env;
    REQUIRE(env.Ready());
    EditLayerPanelScene scene(env);
    REQUIRE(scene.StartPanel(env) && scene.AddLayer());
    const SharedPtr<TerrainEditLayerRow> row = scene.Row("Layer1");
    REQUIRE(row && scene.ChooseFor(*row, "Rename"));
    ui::InlineEditableText& name = *row->NameText();
    REQUIRE(name.IsInEditMode());
    CHECK(scene.View().Commands()->PendingRename() == Guid{});
    Text problem;
    CHECK(!scene.View().Commands()->CheckName(row->Layer(), "layer", problem));
    CHECK(PanelShowsAs(problem, "This edit layer name already exists"));

    // 고치는 동안 목록을 다시 읽어도 친 글은 그대로다.
    REQUIRE(name.Box()->Editor().SetText("Ridge"));
    REQUIRE(scene.Edit().SetVisible(row->Layer(), false) && scene.Show());
    REQUIRE(name.IsInEditMode());
    CHECK(name.Box()->Editor().GetText() == "Ridge");
    const usize undo = scene.Undos();
    CHECK(scene.TypeName(name, "Ridges v1.0"));
    CHECK(scene.ShowsLayers({{"Ridges v1.0", "Layer"}}) && scene.Undos() == undo + 1);
    CHECK(scene.HasNoLogs());
}

// 알파는 쳐서 확정하면 undo 하나, 끌어도 undo 하나다. 끄는 동안 줄은 다시 쓰인다.
TEST(TerrainEditLayerPanel_EditsAlpha) {
    AssetEnv env;
    REQUIRE(env.Ready());
    EditLayerPanelScene scene(env);
    REQUIRE(scene.StartPanel(env) && scene.AddLayer());
    const SharedPtr<TerrainEditLayerRow> row = scene.Row("Layer1");
    REQUIRE(row);
    ui::NumericEntryBox& alpha = *row->AlphaBox();
    const usize undo = scene.Undos();
    REQUIRE(TypeNumber(alpha, "0.5") && scene.Show());
    CHECK(scene.Entry(*row).alpha == Optional<float>(0.5f) && scene.Undos() == undo + 1);

    DragSpin(*alpha.Spin(), -EditPanelDragStep, EditPanelDragSteps);
    CHECK(!scene.Level().IsOpen());
    REQUIRE(scene.Show());
    CHECK(*scene.Entry(*row).alpha < 0.5f && *scene.Entry(*row).alpha >= 0.0f);
    CHECK(scene.Undos() == undo + 2);
    REQUIRE(scene.Level().Undo() && scene.Show());
    CHECK(alpha.Value() == Optional<double>(0.5));

    // 그대로 확정하면 명령이 아니다.
    const usize committed = scene.Undos();
    REQUIRE(TypeNumber(alpha, "0.5") && scene.Show());
    CHECK(scene.Undos() == committed);

    // 끄는 도중 모드가 끝나면 그 값으로 끝낸다. 늦게 온 놓기는 아무 일도 아니다.
    (void)alpha.Spin()->OnPointerEvent(
        {.type = ui::PointerEventType::Down, .position = {0.0f, 4.0f}});
    (void)alpha.Spin()->OnPointerEvent(
        {.type = ui::PointerEventType::Move, .position = {EditPanelDragStep, 4.0f}});
    CHECK(scene.Level().IsOpen() && scene.Edit().IsDraggingAlpha());
    REQUIRE(scene.modes.Activate(editor::SelectionModeId));
    CHECK(!scene.Level().IsOpen());
    (void)alpha.Spin()->OnPointerEvent(
        {.type = ui::PointerEventType::Up, .position = {EditPanelDragStep, 4.0f}});
    CHECK(scene.HasNoLogs());
}

// 알파를 끄는 도중 도구가 바뀌면 줄이 새로 지어진다. 끌기는 그 값에서 끝나고, 새 줄의 칸은 바로
// 쓸 수 있다.
TEST(TerrainEditLayerPanel_ToolChangeEndsAlphaDrag) {
    AssetEnv env;
    REQUIRE(env.Ready());
    EditLayerPanelScene scene(env);
    REQUIRE(scene.StartPanel(env));
    const usize undo = scene.Undos();
    {
        ui::SpinBox& spin = *scene.Row("Layer")->AlphaBox()->Spin();
        (void)spin.OnPointerEvent({.type = ui::PointerEventType::Down, .position = {0.0f, 4.0f}});
        for (int32 step = 1; step <= EditPanelDragSteps; ++step) {
            (void)spin.OnPointerEvent(
                {.type = ui::PointerEventType::Move,
                 .position = {-EditPanelDragStep * static_cast<float>(step), 4.0f}});
        }
    }

    REQUIRE(scene.Edit().IsDraggingAlpha());
    REQUIRE(scene.Mode()->SetToolMode(TerrainToolMode::Sculpt));
    CHECK(!scene.Level().IsOpen() && scene.Undos() == undo + 1);
    REQUIRE(scene.Update() && scene.ShowRows());
    const SharedPtr<TerrainEditLayerRow> row = scene.Row("Layer");
    REQUIRE(row && TypeNumber(*row->AlphaBox(), "0.5") && scene.Show());
    CHECK(scene.Entry(*row).alpha == Optional<float>(0.5f));
    CHECK(scene.Undos() == undo + 2 && scene.HasNoLogs());
}

// 메뉴는 고르지 않은 줄에도 그 줄의 일을 하고, 고른 layer는 그대로다.
TEST(TerrainEditLayerPanel_RowMenu) {
    AssetEnv env;
    REQUIRE(env.Ready());
    EditLayerPanelScene scene(env);
    REQUIRE(scene.StartPanel(env) && scene.AddLayer() && scene.AddLayer());
    const SharedPtr<TerrainEditLayerRow> bottom = scene.Row("Layer");
    const SharedPtr<TerrainEditLayerRow> middle = scene.Row("Layer1");
    const SharedPtr<TerrainEditLayerRow> top = scene.Row("Layer2");
    REQUIRE(bottom && middle && top);
    REQUIRE(scene.ChooseFor(*middle, "Hide Selected"));
    CHECK(!scene.Entry(*middle).isVisible && scene.Mode()->EditLayer() == top->Layer());
    CHECK(!scene.Offers(*middle, "Hide Selected"));
    REQUIRE(scene.ChooseFor(*middle, "Show Only Selected"));
    CHECK(scene.Entry(*middle).isVisible && !scene.Entry(*top).isVisible);
    CHECK(!scene.Entry(*bottom).isVisible);
    REQUIRE(scene.ChooseFor(*middle, "Show All Layers"));
    CHECK(scene.Entry(*top).isVisible && scene.Entry(*bottom).isVisible);

    // 맨 아래 layer는 합칠 곳이 없다.
    CHECK(!scene.ChooseFor(*bottom, "Collapse"));
    REQUIRE(scene.ChooseFor(*top, "Collapse"));
    CHECK(scene.Asks(1, "The layer 'Layer2' will be collapsed into layer 'Layer1'. Continue?"));
    REQUIRE(scene.Accept());
    CHECK(scene.ShowsLayers({{"Layer1", "Layer"}}));
    REQUIRE(scene.ChooseFor(*middle, "Collapse All Layers"));
    CHECK(scene.Asks(2, "All edit layer data will be collapsed into layer 'Layer'. Script brushes "
                        "and hidden edit layer data will be removed. Continue?"));
    REQUIRE(scene.Accept());
    CHECK(scene.ShowsLayers({{"Layer"}}));
    // 하나뿐이면 지우거나 합칠 수 없다.
    CHECK(!scene.ChooseFor(*bottom, "Delete"));
    CHECK(!scene.ChooseFor(*bottom, "Collapse All Layers"));
    REQUIRE(scene.Edit().SetLocked(bottom->Layer(), true) && scene.Show());
    CHECK(!scene.ChooseFor(*bottom, "Rename") && !scene.ChooseFor(*bottom, "Hide Selected"));
    CHECK(scene.HasNoLogs());
}

// spline layer의 메뉴와 두 번 누르기는 Splines 도구와 마지막 편집 도구 사이를 오간다.
TEST(TerrainEditLayerPanel_TogglesSplines) {
    AssetEnv env;
    REQUIRE(env.Ready());
    EditLayerPanelScene scene(env);
    REQUIRE(scene.StartPanel(env));
    REQUIRE(scene.Edit().Create(ObjectTypeIdOf<TerrainSplineLayer>()) != Guid{} && scene.Show());
    TerrainEditMode& mode = *scene.Mode();
    SharedPtr<TerrainEditLayerRow> splines = scene.Row("Splines");
    SharedPtr<TerrainEditLayerRow> layer = scene.Row("Layer");
    REQUIRE(splines && layer);
    CHECK(!scene.Offers(*layer, "Toggle Splines Tool"));
    REQUIRE(scene.ChooseFor(*splines, "Toggle Splines Tool"));
    CHECK(mode.Tool() == TerrainToolKind::Splines);

    // 도구가 바뀌면 줄을 새로 만든다.
    const auto press = [&](StringView name, int32 count) noexcept {
        REQUIRE(scene.ShowRows());
        const SharedPtr<TerrainEditLayerRow> row = scene.Row(name);
        REQUIRE(row);
        for (int32 click = 1; click <= count; ++click) {
            ui::PointerEvent down = EditLayerPanelScene::PointerAt(*row, ui::PointerEventType::Down,
                                                                   input::MouseButton::Left);
            down.clickCount = click;
            CHECK(row->OnPointerEvent(down).handled);
            CHECK(row->OnPointerEvent(EditLayerPanelScene::PointerAt(*row, ui::PointerEventType::Up,
                                                                     input::MouseButton::Left))
                      .handled);
        }

        REQUIRE(scene.Show());
    };
    press("Splines", 1);
    CHECK(mode.Tool() == TerrainToolKind::Splines);
    press("Splines", 2);
    CHECK(mode.ToolMode() == TerrainToolMode::Paint);
    press("Splines", 2);
    CHECK(mode.Tool() == TerrainToolKind::Splines);
    // 보통 layer는 편집 도구로 간다.
    press("Layer", 2);
    CHECK(mode.ToolMode() == TerrainToolMode::Paint);
    CHECK(scene.HasNoLogs());
}

// 비우는 항목은 도구의 대상을 따르고, edit layer를 고치지 않는 도구에는 없다.
TEST(TerrainEditLayerPanel_ClearsTarget) {
    AssetEnv env;
    REQUIRE(env.Ready());
    EditLayerPanelScene scene(env);
    REQUIRE(scene.StartPanel(env));
    REQUIRE(scene.Layers().Fill(scene.Layer("Rock")) && scene.Show());
    REQUIRE(scene.Weight(OpsRock) > 0);
    REQUIRE(scene.ChooseFor(*scene.Row("Layer"), "Clear All Target Layers"));
    CHECK(scene.Asks(1, "Edit layer Layer's Weightmap data will be completely cleared. Continue?"));
    CHECK(scene.Weight(OpsRock) > 0);
    REQUIRE(scene.Accept());
    CHECK(scene.Weight(OpsRock) == 0);

    REQUIRE(scene.Mode()->SetToolMode(TerrainToolMode::Sculpt) && scene.Update());
    REQUIRE(scene.ShowRows());
    CHECK(scene.Offers(*scene.Row("Layer"), "Clear Sculpt Layer"));
    REQUIRE(scene.Mode()->SetTool(TerrainToolKind::Visibility) && scene.Update());
    REQUIRE(scene.ShowRows());
    CHECK(scene.Offers(*scene.Row("Layer"), "Clear Visibility Layer"));
    CHECK(!scene.Offers(*scene.Row("Layer"), "Clear Sculpt Layer"));

    REQUIRE(scene.Mode()->SetTool(TerrainToolKind::Select) && scene.Update());
    REQUIRE(scene.ShowRows());
    CHECK(scene.Offers(*scene.Row("Layer"), "Rename"));
    for (const StringView name :
         {StringView("Clear Sculpt Layer"), StringView("Clear Visibility Layer"),
          StringView("Clear All Target Layers")}) {
        CHECK(!scene.Offers(*scene.Row("Layer"), name));
    }
}

// 놓은 줄의 자리로 간다. 선은 layer가 정말 들어갈 쪽에 있다.
TEST(TerrainEditLayerPanel_DragsRows) {
    AssetEnv env;
    REQUIRE(env.Ready());
    EditLayerPanelScene scene(env);
    REQUIRE(scene.StartPanel(env) && scene.AddLayer() && scene.AddLayer());
    const SharedPtr<TerrainEditLayerRow> bottom = scene.Row("Layer");
    const SharedPtr<TerrainEditLayerRow> top = scene.Row("Layer2");
    REQUIRE(bottom && top);
    const usize undo = scene.Undos();
    const ui::DragEvent down = EditLayerPanelScene::DragOver(*top, *bottom);
    CHECK(bottom->DropsBelow() == Optional<bool>(true));
    CHECK(top->OnDragOver(down) == ui::DragOverReply::Accept && !top->DropsBelow());
    CHECK(bottom->OnDrop(down) && scene.Show());
    CHECK(scene.ShowsLayers({{"Layer1", "Layer", "Layer2"}}) && scene.Undos() == undo + 1);
    CHECK(scene.Mode()->EditLayer() == top->Layer());

    ui::DragEvent up = EditLayerPanelScene::DragOver(*top, *scene.Row("Layer1"));
    CHECK(scene.Row("Layer1")->DropsBelow() == Optional<bool>(false));
    CHECK(scene.Row("Layer1")->OnDrop(up) && scene.Show());
    CHECK(scene.ShowsLayers({{"Layer2", "Layer1", "Layer"}}) && scene.Undos() == undo + 2);

    // 다른 지형의 layer는 받지 않는다.
    auto foreign = SharedPtr<TerrainEditLayerDragOperation>::TryMake(env.allocator, scene.shaper,
                                                                     Guid{1, 2}, top->Layer());
    REQUIRE(foreign);
    up.operation = foreign.Value();
    CHECK(bottom->OnDragOver(up) == ui::DragOverReply::Unhandled && !bottom->OnDrop(up));

    // 잠긴 줄은 끌 수 없지만, 그 자리로 갈 수는 있다.
    REQUIRE(scene.Edit().SetLocked(bottom->Layer(), true) && scene.Show());
    const ui::PointerEvent press = EditLayerPanelScene::PointerAt(
        *bottom, ui::PointerEventType::Down, input::MouseButton::Left);
    CHECK(!bottom->OnPointerEvent(press).detectDrag);
    (void)EditLayerPanelScene::DragOver(*top, *bottom);

    // edit layer를 고치지 않는 도구에서는 차례를 바꿀 수 없다.
    REQUIRE(scene.Mode()->SetTool(TerrainToolKind::Select) && scene.Update());
    REQUIRE(scene.ShowRows());
    const SharedPtr<TerrainEditLayerRow> still = scene.Row("Layer2");
    REQUIRE(still);
    CHECK(!still
               ->OnPointerEvent(EditLayerPanelScene::PointerAt(*still, ui::PointerEventType::Down,
                                                               input::MouseButton::Left))
               .detectDrag);
}

// 고른 layer를 고칠 수 없는 까닭은 목록 아래에만 보인다. 고치지 않는 도구에서는 보이지 않는다.
TEST(TerrainEditLayerPanel_ShowsNotices) {
    AssetEnv env;
    REQUIRE(env.Ready());
    EditLayerPanelScene scene(env);
    REQUIRE(scene.StartPanel(env));
    CHECK(scene.Notices(EditLayerNotice::Block, "") && scene.Notices(EditLayerNotice::Refusal, ""));
    const Guid layer = scene.Mode()->EditLayer();
    REQUIRE(scene.Edit().SetLocked(layer, true) && scene.Show());
    CHECK(!scene.Notices(EditLayerNotice::Block, ""));
    CHECK(scene.Mode()->Block() == TerrainEditBlock::LayerLocked);
    CHECK(scene.panel->BlockNotice()->GetVisibility() == ui::Visibility::Collapsed);

    // 마지막 명령의 까닭은 다음 명령이 지운다.
    CHECK(!scene.Edit().Delete(layer) && scene.Show());
    CHECK(scene.Notices(EditLayerNotice::Refusal, "The last layer cannot be deleted"));
    REQUIRE(scene.Edit().SetLocked(layer, false) && scene.Show());
    CHECK(scene.Notices(EditLayerNotice::Block, "") && scene.Notices(EditLayerNotice::Refusal, ""));

    REQUIRE(scene.Edit().SetLocked(layer, true) && scene.Mode()->SetTool(TerrainToolKind::Select) &&
            scene.Update());
    REQUIRE(scene.ShowRows());
    CHECK(scene.Notices(EditLayerNotice::Block, ""));
}

// 보기 단추는 layer 객체를 Inspector에 보인다. 레벨 선택은 그대로다.
TEST(TerrainEditLayerPanel_Inspects) {
    AssetEnv env;
    REQUIRE(env.Ready());
    EditLayerPanelScene scene(env);
    REQUIRE(scene.StartPanel(env) && scene.AddLayer());
    editor::EditorLevelSession& levels = *scene.tools.setup.level.levels;
    InspectRequests requests(env.allocator);
    REQUIRE(levels.AddListener(requests));
    const SharedPtr<TerrainEditLayerRow> bottom = scene.Row("Layer");
    REQUIRE(bottom);
    const ObjectHandle object = scene.Entry(*bottom).object;
    PressElement(*bottom->InspectButton());
    REQUIRE(scene.Show());
    CHECK(requests.count == 1 && requests.Has(Span<const ObjectHandle>(&object, 1)));
    CHECK(levels.Document()->Selection().Elements().IsEmpty());
    // 보기만 하고 고른 layer는 그대로다.
    CHECK(!(scene.Mode()->EditLayer() == bottom->Layer()));

    // 모드가 끝나면 레벨 선택으로 돌아간다.
    REQUIRE(scene.modes.Activate(editor::SelectionModeId));
    CHECK(requests.count == 2 && requests.last.IsEmpty());
    levels.RemoveListener(requests);
}

// 모드가 끝난 뒤에 남은 줄은 아무 일도 하지 않는다.
TEST(TerrainEditLayerPanel_SurvivesMode) {
    AssetEnv env;
    REQUIRE(env.Ready());
    EditLayerPanelScene scene(env);
    REQUIRE(scene.StartPanel(env) && scene.AddLayer());
    const SharedPtr<TerrainEditLayerRow> row = scene.Row("Layer1");
    REQUIRE(row);
    PressElement(*row->DeleteButton());
    PressElement(scene.AddButton());
    REQUIRE(scene.modes.Activate(editor::SelectionModeId));
    CHECK(scene.View().Commands()->Mode() == nullptr);
    const usize undo = scene.Undos();
    EditLayerPanelScene::Click(*row, input::MouseButton::Left);
    for (const SharedPtr<ui::Button>& button :
         {row->LockButton(), row->EyeButton(), row->InspectButton(), row->DeleteButton()}) {
        PressElement(*button);
    }

    PressElement(scene.AddButton());
    (void)TypeNumber(*row->AlphaBox(), "0.5");
    scene.editLayerQuestion.accept.ExecuteIfBound();
    scene.editLayerQuestion.kind.ExecuteIfBound(ObjectTypeIdOf<TerrainStandardLayer>());
    REQUIRE(scene.Frame());
    CHECK(scene.Undos() == undo && scene.editLayerQuestion.askCount == 1);
    CHECK(scene.editLayerQuestion.kindCount == 1 && scene.HasNoLogs());
}

} // namespace rocks::test::terrain_editor::edit_layer_panel_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
