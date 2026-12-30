// 지형 패널의 스크립트 brush 목록 시험이다(Docs/Design/Terrain 18.10.2절 — 에디터 데이터 빌드):
// 줄과 토글, 고르기, 메뉴, 끌어서 차례와 edit layer 바꾸기, 붙지 않은 brush 붙이기, 안내, 도구의
// 칸.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Base/InitializerList.h>
#include <Terrain/EditLayers/TerrainSplineLayer.generated.h>
#include <TestSupport/Test.h>
#include <ToolElements/Controls/InlineEditableText.h>
#include <ToolElements/Controls/NoticeBox.h>
#include <UiCore/DragEvent.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Menus/MenuRow.h>
#include <UiFramework/Popups/MenuAnchor.h>
#include <UiFramework/Text/TextLabel.h>

#include "../Private/EditLayers/TerrainEditLayerEditing.h"
#include "../Private/Panel/EditLayers/TerrainEditLayerListView.h"
#include "../Private/Panel/EditLayers/TerrainEditLayerRow.h"
#include "../Private/Panel/ScriptBrush/TerrainScriptBrushDragOperation.h"
#include "../Private/Panel/ScriptBrush/TerrainScriptBrushListView.h"
#include "../Private/Panel/ScriptBrush/TerrainScriptBrushRow.h"
#include "TerrainScriptBrushTestSupport.h"

namespace rocks::test::terrain_editor::script_brush_panel_tests_file {

using namespace script_brush_support;

namespace {

// 안내의 차례다(TerrainScriptBrushSection::MakeList).
enum class BrushNotice : uint8 {
    List,
    Refusal
};

// 두 목록을 화면에 붙인 장면이다. 헤더 자리에 edit layer 목록을 둔다.
struct BrushPanelScene : ScriptBrushScene {
    using ScriptBrushScene::ScriptBrushScene;

    bool StartPanel(AssetEnv& env, ScriptBrushTypes& types) noexcept {
        return StartBrushes(env, types) && ShowLists();
    }

    // 도구가 바뀌면 줄을 새로 짓는다.
    bool ShowLists() noexcept {
        return ShowRows("EditLayerList", "ScriptBrushList");
    }

    TerrainScriptBrushListView& View() noexcept {
        auto* const view = Part<TerrainScriptBrushListView>(list);
        CHECK(view != nullptr);
        return *view;
    }

    SharedPtr<TerrainScriptBrushRow> Row(ObjectHandle brush) noexcept {
        for (const SharedPtr<TerrainScriptBrushRow>& row : View().Rows()) {
            if (row->Brush() == brush) {
                return row;
            }
        }

        return {};
    }

    TerrainEditLayerListView& LayerView() noexcept {
        auto* const view = Part<TerrainEditLayerListView>(header);
        CHECK(view != nullptr);
        return *view;
    }

    SharedPtr<TerrainEditLayerRow> LayerRow(const Guid& layer) noexcept {
        for (const SharedPtr<TerrainEditLayerRow>& row : LayerView().Rows()) {
            if (row->Layer() == layer) {
                return row;
            }
        }

        return {};
    }

    // 보이는 줄이 brushes와 같은 차례인지다.
    bool ShowsBrushes(Span<const ObjectHandle> brushes) noexcept {
        const Span<const SharedPtr<TerrainScriptBrushRow>> rows = View().Rows();
        bool isSame = rows.Size() == brushes.Size();
        for (usize index = 0; isSame && index < brushes.Size(); ++index) {
            isSame = rows[index]->Brush() == brushes[index];
        }

        return isSame;
    }

    // notice 상자가 text를 보이는지다. text가 비면 접혀 있어야 한다.
    bool Notices(BrushNotice notice, StringView text) noexcept {
        auto* const box = Part<ui::NoticeBox>(list, static_cast<usize>(notice));
        CHECK(box != nullptr);
        const bool isShown = box != nullptr && box->GetVisibility() == ui::Visibility::Visible;
        return isShown ? box->Message() == text : box != nullptr && text.IsEmpty();
    }

    // brush의 메뉴를 열어 text를 고른다. 켜진 항목이 없으면 거짓이다.
    bool ChooseFor(ObjectHandle brush, StringView text) noexcept {
        const SharedPtr<TerrainScriptBrushRow> row = Row(brush);
        CHECK(row);
        if (!row) {
            return false;
        }

        Click(*row, input::MouseButton::Right);
        ui::MenuAnchor& menu = *View().Menu();
        CHECK(menu.IsOpen());
        return Choose(menu, text);
    }

    // layer의 메뉴에서 Assign Existing Brush의 text를 고른다. 켜진 항목이 없으면 거짓이다.
    bool AssignFor(const Guid& layer, StringView text) noexcept {
        const SharedPtr<TerrainEditLayerRow> row = LayerRow(layer);
        CHECK(row);
        if (!row) {
            return false;
        }

        Click(*row, input::MouseButton::Right);
        ui::MenuAnchor& menu = *LayerView().Menu();
        ui::MenuRow* const parent = MenuRowOf(menu, "Assign Existing Brush");
        CHECK(parent != nullptr && parent->HasSubMenu());
        if (parent == nullptr) {
            return false;
        }

        // 고르면 메뉴가 모두 닫히므로 항목을 쥐고 있는다.
        const SharedPtr<ui::Element> kept = parent->Parent()->FindChild(parent);
        const bool isChosen = Choose(*parent, text);
        menu.Close();
        return isChosen && Show();
    }
};

} // namespace

// 줄은 먼저 그리는 brush부터고, 값이 바뀌면 줄을 다시 쓴다. brush가 없으면 놓는 법을 알린다.
TEST(TerrainScriptBrushPanel_RowsShowBrushes) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ScriptBrushTypes types(env);
    BrushPanelScene scene(env);
    REQUIRE(scene.StartPanel(env, types));
    // 고른 클래스가 없으면 brush를 놓을 수 없는 layer를 고를 때 패널이 줄을 새로 짓는다.
    REQUIRE(scene.PickClass(ObjectTypeIdOf<TestTerrainBrush>()) && scene.ShowLists());
    CHECK((scene.ShowsBrushes({})));
    CHECK(scene.Notices(
        BrushNotice::List,
        "This edit layer has no script brushes. Use the Script Brush tool to place one."));
    const ObjectHandle first = scene.Place();
    const ObjectHandle second = scene.Place();
    REQUIRE(scene.Show());
    const ObjectHandle order[] = {first, second};
    CHECK(scene.ShowsBrushes(order) && scene.Notices(BrushNotice::List, ""));
    const SharedPtr<TerrainScriptBrushRow> row = scene.Row(first);
    REQUIRE(row);
    CHECK(row->NameLabel()->GetText() == scene.Entry(first).label.View());

    REQUIRE(scene.Level().Undo() && scene.Show());
    CHECK((scene.ShowsBrushes({order, 1}) && scene.Row(first) == row));

    // 다른 layer를 고르면 그 layer의 것을 보인다.
    const Guid base = scene.LayerOf(first);
    (void)scene.AddLayer();
    REQUIRE(scene.Show());
    CHECK((scene.ShowsBrushes({})));
    scene.Mode()->SetEditLayer(base);
    REQUIRE(scene.Show());
    CHECK((scene.ShowsBrushes({order, 1})));

    // spline layer는 까닭만 보인다.
    REQUIRE((scene.Mode()->EditLayers().Create(ObjectTypeIdOf<TerrainSplineLayer>()) != Guid{}));
    REQUIRE(scene.Show());
    CHECK((scene.ShowsBrushes({})));
    CHECK(scene.Notices(BrushNotice::List,
                        "This layer's type (Splines) doesn't support script brushes."));
    CHECK(scene.HasNoLogs());
}

// 눈과 세 토글은 누를 때마다 undo 하나다. 줄을 고르지는 않는다.
TEST(TerrainScriptBrushPanel_Toggles) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ScriptBrushTypes types(env);
    BrushPanelScene scene(env);
    REQUIRE(scene.StartPanel(env, types));
    const ObjectHandle brush = scene.Place();
    REQUIRE((scene.Select({}) && scene.Show()));
    const SharedPtr<TerrainScriptBrushRow> row = scene.Row(brush);
    REQUIRE(row);
    usize undo = scene.Undos();
    const auto press = [&](ui::Button& button) noexcept {
        PressElement(button);
        return scene.Show() && scene.Undos() == ++undo;
    };
    CHECK(press(*row->EyeButton()) && !scene.Entry(brush).isVisible);
    CHECK(press(*row->EyeButton()) && scene.Entry(brush).isVisible);
    CHECK(press(*row->AffectsButton(TerrainBrushTarget::Height)));
    CHECK(!scene.Entry(brush).affectsHeight);
    CHECK(press(*row->AffectsButton(TerrainBrushTarget::Weight)));
    CHECK(scene.Entry(brush).affectsWeights);
    CHECK(press(*row->AffectsButton(TerrainBrushTarget::Visibility)));
    CHECK(scene.Entry(brush).affectsVisibility);
    CHECK(scene.Selected().IsEmpty());
    REQUIRE(scene.Level().Undo() && scene.Show());
    CHECK(!scene.Entry(brush).affectsVisibility && scene.Entry(brush).affectsWeights);

    // 잠긴 layer에서도 바꿀 수 있다(UE).
    REQUIRE(scene.Mode()->EditLayers().SetLocked(scene.LayerOf(brush), true) && scene.Show());
    PressElement(*row->EyeButton());
    REQUIRE(scene.Show());
    CHECK(!scene.Entry(brush).isVisible);
    CHECK(scene.HasNoLogs());
}

// 줄을 누르면 어느 도구에서든 Script Brush 도구가 되고 그 brush만 고른다.
TEST(TerrainScriptBrushPanel_SelectsRow) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ScriptBrushTypes types(env);
    BrushPanelScene scene(env);
    REQUIRE(scene.StartPanel(env, types));
    const ObjectHandle first = scene.Place();
    const ObjectHandle second = scene.Place();
    REQUIRE(scene.Mode()->SetToolMode(TerrainToolMode::Sculpt) && scene.Update());
    REQUIRE(scene.ShowLists() && scene.Selected().IsEmpty());
    const SharedPtr<TerrainScriptBrushRow> row = scene.Row(first);
    REQUIRE(row);
    BrushPanelScene::Click(*row, input::MouseButton::Left);
    REQUIRE(scene.Update() && scene.ShowLists());
    CHECK(scene.Mode()->Tool() == TerrainToolKind::ScriptBrush && scene.SelectsOnly(first));
    CHECK(scene.Mode()->IsScriptBrushSelected(first));
    CHECK(!scene.Mode()->IsScriptBrushSelected(second));
}

TEST(TerrainScriptBrushPanel_Menu) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ScriptBrushTypes types(env);
    BrushPanelScene scene(env);
    REQUIRE(scene.StartPanel(env, types));
    const ObjectHandle first = scene.Place();
    const ObjectHandle second = scene.Place();
    REQUIRE(scene.Show());
    const usize undo = scene.Undos();
    REQUIRE(scene.ChooseFor(second, "Show Only Selected"));
    CHECK(!scene.Entry(first).isVisible && scene.Entry(second).isVisible);
    CHECK(scene.Undos() == undo + 1);
    REQUIRE(scene.ChooseFor(first, "Show Selected"));
    REQUIRE(scene.ChooseFor(second, "Hide Selected"));
    CHECK(scene.Entry(first).isVisible && !scene.Entry(second).isVisible);
    CHECK(scene.Undos() == undo + 3);
    // 다시 그리기는 undo에 남지 않는다.
    REQUIRE(scene.ChooseFor(first, "Update"));
    CHECK(scene.Undos() == undo + 3);

    // 떼어도 Actor는 남는다. 숨긴 것도 다시 붙일 수 있다.
    REQUIRE(scene.ChooseFor(second, "Remove"));
    CHECK((scene.ShowsBrushes({&first, 1}) && scene.IsAlive(second)));
    CHECK((scene.LayerOf(second) == Guid{} && scene.Undos() == undo + 4));
    REQUIRE(scene.Level().Undo() && scene.Show());
    const ObjectHandle both[] = {first, second};
    CHECK(scene.ShowsBrushes(both));

    REQUIRE(scene.ChooseFor(first, "Duplicate") && scene.Show());
    CHECK(scene.Undos() == undo + 4 && !scene.ShowsBrushes(both));
    REQUIRE(scene.Level().Undo() && scene.Show());
    CHECK(scene.ShowsBrushes(both));

    REQUIRE(scene.Mode()->EditLayers().SetLocked(scene.LayerOf(first), true) && scene.Show());
    CHECK(!scene.ChooseFor(first, "Remove") && !scene.ChooseFor(first, "Duplicate"));
    CHECK(scene.ShowsBrushes(both));
    REQUIRE(scene.ChooseFor(first, "Hide Selected"));
    CHECK(scene.HasNoLogs());
}

// 줄에 놓으면 그 자리로 가고, 선은 brush가 정말 들어갈 쪽에 있다.
TEST(TerrainScriptBrushPanel_DragsOrder) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ScriptBrushTypes types(env);
    BrushPanelScene scene(env);
    REQUIRE(scene.StartPanel(env, types));
    const ObjectHandle first = scene.Place();
    const ObjectHandle second = scene.Place();
    const ObjectHandle third = scene.Place();
    REQUIRE(scene.Show());
    const usize undo = scene.Undos();
    SharedPtr<TerrainScriptBrushRow> top = scene.Row(first);
    SharedPtr<TerrainScriptBrushRow> bottom = scene.Row(third);
    REQUIRE(top && bottom);
    ui::DragEvent drag = BrushPanelScene::DragOver(*top, *bottom);
    CHECK(bottom->DropsBelow() == Optional<bool>(true));
    CHECK(top->OnDragOver(drag) == ui::DragOverReply::Accept && !top->DropsBelow());
    CHECK(bottom->OnDrop(drag) && scene.Show());
    const ObjectHandle down[] = {second, third, first};
    CHECK(scene.ShowsBrushes(down) && scene.Undos() == undo + 1);
    drag = BrushPanelScene::DragOver(*scene.Row(first), *scene.Row(second));
    CHECK(scene.Row(second)->DropsBelow() == Optional<bool>(false));
    CHECK(scene.Row(second)->OnDrop(drag) && scene.Show());
    const ObjectHandle up[] = {first, second, third};
    CHECK(scene.ShowsBrushes(up) && scene.Undos() == undo + 2);
    // 제자리에 놓으면 아무것도 남지 않는다.
    drag = BrushPanelScene::DragOver(*scene.Row(first), *scene.Row(first));
    CHECK(scene.Row(first)->OnDrop(drag) && scene.Show());
    CHECK(scene.ShowsBrushes(up) && scene.Undos() == undo + 2);

    // 끄는 동안 다른 layer를 고르면 이 목록의 것이 아니다.
    drag = BrushPanelScene::DragOver(*scene.Row(first), *scene.Row(second));
    (void)scene.AddLayer();
    const ObjectHandle other = scene.Place();
    REQUIRE(scene.Show() && scene.Row(other));
    CHECK(scene.Row(other)->OnDragOver(drag) == ui::DragOverReply::Unhandled);
    CHECK(!scene.Row(other)->OnDrop(drag));

    // 잠긴 layer의 brush는 끌 수 없다.
    REQUIRE(scene.Mode()->EditLayers().SetLocked(scene.LayerOf(other), true) && scene.Show());
    CHECK(!scene.Row(other)
               ->OnPointerEvent(BrushPanelScene::PointerAt(
                   *scene.Row(other), ui::PointerEventType::Down, input::MouseButton::Left))
               .detectDrag);
    CHECK(scene.HasNoLogs());
}

// edit layer의 줄에 놓으면 그 layer의 끝으로 가고 그 layer를 고른다. 같은 layer, 받지 않는 layer,
// 잠긴 layer, 다른 지형의 brush는 받지 않는다.
TEST(TerrainScriptBrushPanel_DragsToLayer) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ScriptBrushTypes types(env);
    BrushPanelScene scene(env);
    REQUIRE(scene.StartPanel(env, types));
    TerrainEditMode& mode = *scene.Mode();
    const Guid base = mode.EditLayer();
    const Guid splines = mode.EditLayers().Create(ObjectTypeIdOf<TerrainSplineLayer>());
    const Guid upper = scene.AddLayer();
    const ObjectHandle there = scene.Place();
    mode.SetEditLayer(base);
    const ObjectHandle brush = scene.Place();
    REQUIRE(scene.Show());
    const SharedPtr<TerrainScriptBrushRow> row = scene.Row(brush);
    const SharedPtr<TerrainEditLayerRow> target = scene.LayerRow(upper);
    REQUIRE(row && target);
    const usize undo = scene.Undos();
    ui::DragEvent drag = BrushPanelScene::DragOver(*row, *target);
    CHECK(target->DropsInto() && !target->DropsBelow());
    for (const Guid& refused : {base, splines}) {
        CHECK(scene.LayerRow(refused)->OnDragOver(drag) == ui::DragOverReply::Unhandled);
        CHECK(!scene.LayerRow(refused)->DropsInto() && !scene.LayerRow(refused)->OnDrop(drag));
    }

    REQUIRE(mode.EditLayers().SetLocked(upper, true) && scene.Show());
    CHECK(target->OnDragOver(drag) == ui::DragOverReply::Unhandled && !target->DropsInto());
    REQUIRE(mode.EditLayers().SetLocked(upper, false) && scene.Show());
    CHECK(target->OnDragOver(drag) == ui::DragOverReply::Accept);
    CHECK(target->OnDrop(drag) && !target->DropsInto() && scene.Show());
    CHECK(mode.EditLayer() == upper && scene.LayerOf(brush) == upper);
    const ObjectHandle moved[] = {there, brush};
    CHECK(scene.ShowsBrushes(moved) && scene.Undos() == undo + 3);

    auto foreign = SharedPtr<TerrainScriptBrushDragOperation>::TryMake(env.allocator, scene.shaper,
                                                                       Guid{1, 2}, base, brush);
    REQUIRE(foreign);
    drag.operation = foreign.Value();
    CHECK(scene.LayerRow(base)->OnDragOver(drag) == ui::DragOverReply::Unhandled);
    CHECK(scene.HasNoLogs());
}

// edit layer의 메뉴는 붙지 않은 brush를 그 layer에 붙인다. 붙일 것이 없거나 받지 않으면 꺼진 None
// 하나다.
TEST(TerrainScriptBrushPanel_AssignsFromMenu) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ScriptBrushTypes types(env);
    BrushPanelScene scene(env);
    REQUIRE(scene.StartPanel(env, types));
    // 고른 클래스가 없으면 brush를 놓을 수 없는 layer를 고를 때 패널이 줄을 새로 짓는다.
    REQUIRE(scene.PickClass(ObjectTypeIdOf<TestTerrainBrush>()) && scene.ShowLists());
    TerrainEditMode& mode = *scene.Mode();
    const Guid base = mode.EditLayer();
    const Guid upper = scene.AddLayer();
    const Guid splines = mode.EditLayers().Create(ObjectTypeIdOf<TerrainSplineLayer>());
    REQUIRE(scene.Show());
    CHECK(!scene.AssignFor(base, "None"));
    const ObjectHandle crater = scene.AddLoose("Crater");
    const ObjectHandle ridge = scene.AddLoose("Ridge");
    CHECK(!scene.AssignFor(splines, "Crater") && !scene.AssignFor(splines, "None"));
    REQUIRE(mode.EditLayers().SetLocked(upper, true) && scene.Show());
    CHECK(!scene.AssignFor(upper, "Crater"));

    const usize undo = scene.Undos();
    REQUIRE(scene.AssignFor(base, "Crater"));
    CHECK(mode.EditLayer() == base && scene.LayerOf(crater) == base);
    CHECK((scene.ShowsBrushes({&crater, 1}) && scene.Undos() == undo + 1));
    CHECK(!scene.AssignFor(base, "Crater"));
    REQUIRE(scene.AssignFor(base, "Ridge"));
    const ObjectHandle both[] = {crater, ridge};
    CHECK(scene.ShowsBrushes(both));
    CHECK(scene.HasNoLogs());
}

// 놓을 수 없는 layer면 클래스 칸이 꺼진다. 잠긴 까닭은 edit layer 목록이, 종류의 까닭은 brush
// 목록이 보인다.
TEST(TerrainScriptBrushPanel_ToolRows) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ScriptBrushTypes types(env);
    BrushPanelScene scene(env);
    REQUIRE(scene.StartPanel(env, types));
    TerrainEditMode& mode = *scene.Mode();
    CHECK((scene.HasCategory(0, "Script Brush", {{"scriptBrush"}}) && scene.HasEditLayers(1)));
    const auto isEnabled = [&]() noexcept {
        ui::PropertyGridItem item;
        CHECK(scene.Rows().Describe(scene.RowKey("scriptBrush"), item));
        return item.enabled;
    };
    const auto blocks = [&](StringView text) noexcept {
        auto* const box = Part<ui::NoticeBox>(scene.header);
        REQUIRE(box != nullptr);
        const bool isShown = box->GetVisibility() == ui::Visibility::Visible;
        CHECK(isShown ? box->Message() == text : text.IsEmpty());
    };
    CHECK(isEnabled());
    blocks("");
    REQUIRE(mode.EditLayers().SetLocked(mode.EditLayer(), true) && scene.Update());
    CHECK(!isEnabled() && scene.ShowLists());
    // 고른 클래스가 있으면 비울 수 있다.
    REQUIRE(scene.PickClass(ObjectTypeIdOf<TestTerrainBrush>()) && scene.Update());
    CHECK(isEnabled());
    REQUIRE((scene.PickClass(TypeId{}) && scene.Update()));
    CHECK(!isEnabled() && scene.ShowLists());
    CHECK(scene.panel->BlockNotice()->GetVisibility() == ui::Visibility::Collapsed);
    REQUIRE(Part<ui::NoticeBox>(scene.header) != nullptr);
    CHECK(Part<ui::NoticeBox>(scene.header)->GetVisibility() == ui::Visibility::Visible);
    REQUIRE(mode.EditLayers().SetLocked(mode.EditLayer(), false) && scene.Update());
    CHECK(isEnabled());
    REQUIRE((mode.EditLayers().Create(ObjectTypeIdOf<TerrainSplineLayer>()) != Guid{}));
    REQUIRE(scene.Update() && scene.ShowLists());
    CHECK(!isEnabled());
    blocks("");
}

} // namespace rocks::test::terrain_editor::script_brush_panel_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
