// 지형 패널의 Target Layers 묶음 시험이다(Docs/Design/Terrain 8.10.5절 — 에디터 데이터 빌드):
// 헤더의 단추, 차례와 거르기, 줄의 칸과 고르기, 이름 고치기, 끌어 옮기기, 메뉴, 안내.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Base/InitializerList.h>
#include <Base/NumericLimits.h>
#include <Localization/Text.h>
#include <Terrain/Layers/TerrainTargetLayerOrder.h>
#include <TestSupport/Test.h>
#include <ToolElements/Controls/InlineEditableText.h>
#include <ToolElements/Controls/NoticeBox.h>
#include <UiCore/DragEvent.h>
#include <UiCore/Element.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Controls/CheckBox.h>
#include <UiFramework/Controls/ComboButton.h>
#include <UiFramework/Controls/EditableTextBox.h>
#include <UiFramework/Controls/SearchBox.h>
#include <UiFramework/Controls/SegmentedControl.h>
#include <UiFramework/Menus/MenuRow.h>
#include <UiFramework/Popups/MenuAnchor.h>
#include <UiFramework/Text/TextLabel.h>

#include "../Private/Layers/TerrainAutoFillOptions.h"
#include "../Private/Layers/TerrainLayerList.h"
#include "../Private/Layers/TerrainPaintLayerEditing.h"
#include "../Private/Panel/Layers/TerrainLayerCommands.h"
#include "../Private/Panel/Layers/TerrainLayerDragOperation.h"
#include "../Private/Panel/Layers/TerrainLayerListView.h"
#include "../Private/Panel/Layers/TerrainLayerRow.h"
#include "../Private/Panel/Layers/TerrainLayerSection.h"
#include "../Private/Panel/Layers/TerrainLayerThumbnail.h"
#include "TerrainHoleMaterialTestSupport.h"
#include "TerrainPaintLayersTestSupport.h"
#include "TerrainPanelTestSupport.h"

namespace rocks::test::terrain_editor::layer_panel_tests_file {

using namespace hole_material_support;
using namespace panel_support;
using namespace paint_layers_support;

namespace {

// 안내의 차례다(TerrainLayerSection::MakeList).
enum class LayerNotice : uint8 {
    Empty,
    Missing,
    Filtered,
    Refusal
};

// Target Layers 묶음을 화면에 붙인 장면이다.
struct LayerPanelScene : PanelSceneOf<LayersScene> {
    using PanelSceneOf::PanelSceneOf;

    ~LayerPanelScene() {
        app.SetRoot({});
        list.Reset();
        header.Reset();
        host.Reset();
    }

    bool StartPanel(AssetEnv& env) noexcept {
        assets.assets = &Session();
        return StartLayers(env) && MakePanel() && Update() && ShowRows();
    }

    // 지금 도구의 헤더와 목록 칸을 새로 만들어 화면에 붙인다.
    bool ShowRows() noexcept {
        header = MakeCell("Layers");
        list = MakeCell("LayerList");
        return header && list && host->TryAddChild(header) && host->TryAddChild(list) && Frame();
    }

    bool Frame() noexcept {
        clock.Advance(1.0 / 60.0);
        app.BeginFrame();
        return app.UpdatePaintCache(ui::Geometry::Root(ModeTestViewport, {}), 1).IsOk();
    }

    // 할 일을 끝내고 화면을 두 번 그린다. 이름 고치기는 배치된 다음 프레임에 시작한다.
    bool Show() noexcept {
        return Update() && Frame() && Frame();
    }

    TerrainLayerListView& View() noexcept {
        auto* view = Part<TerrainLayerListView>(list);
        CHECK(view != nullptr);
        return *view;
    }

    SharedPtr<TerrainLayerRow> Row(StringView name) noexcept {
        return View().FindRow(Layer(name));
    }

    // 보이는 줄의 이름이 names와 같은 차례인지다.
    bool ShowsLayers(Span<const StringView> names) noexcept {
        const Span<const SharedPtr<TerrainLayerRow>> rows = View().Rows();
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

    bool ShowsNotice(LayerNotice notice) noexcept {
        auto* box = Part<ui::NoticeBox>(list, static_cast<usize>(notice));
        CHECK(box != nullptr);
        return box != nullptr && box->GetVisibility() == ui::Visibility::Visible;
    }

    StringView HeaderText() noexcept {
        auto* label = Part<ui::TextLabel>(header);
        CHECK(label != nullptr);
        return label != nullptr ? label->GetText() : StringView();
    }

    // combo를 열어 text 줄을 고른다. 켜진 줄이 없으면 거짓이다.
    bool Choose(ui::MenuAnchor& anchor, StringView text) noexcept {
        if (!anchor.IsOpen() && !anchor.Open()) {
            return false;
        }

        ui::MenuRow* row = MenuRowOf(anchor, text);
        const bool isEnabled = row != nullptr && row->IsEnabled();
        if (isEnabled) {
            row->Invoke();
        }

        anchor.Close();
        return isEnabled && Show();
    }

    static ui::MenuRow* MenuRowOf(ui::MenuAnchor& anchor, StringView text) noexcept {
        for (usize index = 0;; ++index) {
            usize skip = index;
            ui::MenuRow* row = FindPart<ui::MenuRow>(anchor.MenuContent(), skip);
            if (row == nullptr || row->LabelText() == text) {
                return row;
            }
        }
    }

    ui::ComboButton& Combo(usize index) noexcept {
        auto* combo = Part<ui::ComboButton>(list, index);
        CHECK(combo != nullptr);
        return *combo;
    }

    static ui::PointerEvent PointerAt(const ui::Element& element, ui::PointerEventType type,
                                      input::MouseButton button) noexcept {
        ui::PointerEvent event;
        event.type = type;
        event.button = button;
        const ui::Geometry& geometry = element.GetGeometry();
        event.position = geometry.render.Apply(geometry.size * 0.5f);
        return event;
    }

    // 줄 가운데를 누르고 뗀다.
    static void Click(TerrainLayerRow& row, input::MouseButton button) noexcept {
        CHECK(row.OnPointerEvent(PointerAt(row, ui::PointerEventType::Down, button)).handled);
        CHECK(row.OnPointerEvent(PointerAt(row, ui::PointerEventType::Up, button)).handled);
    }

    // from 줄을 끌어 to 줄 위에 둔다. 놓지는 않는다.
    static ui::DragEvent DragOver(TerrainLayerRow& from, TerrainLayerRow& to) noexcept {
        ui::DragEvent event;
        event.pointer = PointerAt(from, ui::PointerEventType::Down, input::MouseButton::Left);
        CHECK(from.OnPointerEvent(event.pointer).detectDrag);
        event.operation = from.OnDragDetected(event.pointer).beginDrag;
        CHECK(event.operation);
        CHECK(to.OnDragOver(event) == ui::DragOverReply::Accept);
        return event;
    }

    // 이름 칸에 text를 쳐서 확정한다.
    bool TypeName(ui::InlineEditableText& name, StringView text) noexcept {
        if (!name.IsInEditMode() || !name.Box()->Editor().SetText(text)) {
            return false;
        }

        input::InputEvent event;
        event.type = input::InputEventType::KeyDown;
        event.key = input::Key::Enter;
        (void)name.Box()->Editor().OnKeyEvent({.user = PanelTestUser, .input = event});
        return Show();
    }

    // 찾기 칸의 글자를 모두 지우고 text를 친다. 치는 동안 늦춘 알림까지 받는다.
    bool TypeFilter(StringView text) noexcept {
        constexpr double FilterDelaySeconds = 0.3;
        auto* filter = Part<ui::SearchBox>(list);
        if (filter == nullptr ||
            !app.SetFocus(PanelTestUser, filter->Box()->Editor(), ui::FocusCause::Pointer)) {
            return false;
        }

        filter->Box()->Editor().SelectAllText();
        if (text.IsEmpty()) {
            (void)app.RouteKey(PanelTestUser, input::InputEvent::KeyDown(input::Key::Backspace));
        }

        for (const char letter : text) {
            (void)app.RouteKey(PanelTestUser, input::InputEvent::Text(static_cast<uint32>(letter)));
        }

        clock.Advance(FilterDelaySeconds);
        return filter->GetText() == text && Frame() && Show();
    }

    SharedPtr<ui::Element> header;
    SharedPtr<ui::Element> list;
};

} // namespace

TEST(TerrainLayerPanel_TargetsFollowTool) {
    using Kind = TerrainToolKind;
    using Target = TerrainLayerTarget;
    for (const Kind tool : {Kind::Paint, Kind::PaintSmooth, Kind::PaintFlatten, Kind::PaintNoise}) {
        CHECK(TerrainLayerSection::TargetOf(tool) == Optional<Target>(Target::Weight));
    }

    for (const Kind tool : {Kind::Sculpt, Kind::Erase, Kind::Ramp, Kind::Mirror, Kind::CopyPaste}) {
        CHECK(TerrainLayerSection::TargetOf(tool) == Optional<Target>(Target::Height));
    }

    CHECK(TerrainLayerSection::TargetOf(Kind::Visibility) == Optional<Target>(Target::Visibility));
    for (const Kind tool : {Kind::Mask, Kind::PaintMask, Kind::Select, Kind::New, Kind::Resize}) {
        CHECK(!TerrainLayerSection::TargetOf(tool));
    }
}

// 줄은 지형의 layer를 그 차례로 보이고, 값은 지형을 따른다.
TEST(TerrainLayerPanel_RowsShowLayers) {
    AssetEnv env;
    REQUIRE(env.Ready());
    LayerPanelScene scene(env);
    REQUIRE(scene.StartPanel(env));
    CHECK(scene.ShowsLayers({{"Grass", "Rock", "Bare"}}));
    CHECK(scene.HeaderText() == "3 Target Layers");
    const SharedPtr<TerrainLayerRow> grass = scene.Row("Grass");
    const SharedPtr<TerrainLayerRow> rock = scene.Row("Rock");
    const SharedPtr<TerrainLayerRow> bare = scene.Row("Bare");
    REQUIRE(grass && rock && bare);

    // layer info가 없는 줄은 만들기 단추만 켜지고 빼기 상자가 없다.
    CHECK(!grass->CreateButton()->IsEnabled() && bare->CreateButton()->IsEnabled());
    CHECK(grass->SubtractiveBox()->GetVisibility() == ui::Visibility::Visible);
    CHECK(bare->SubtractiveBox()->GetVisibility() == ui::Visibility::Collapsed);
    // 그림은 머티리얼이 쓰는 layer인지를 보인다.
    CHECK(grass->Thumbnail()->Icon() == ui::VectorImageKey::FromPath("Terrain/TargetUnknown"));
    REQUIRE(MakeHoleMaterial(scene.tools.setup, HoleMaskedPath, HoleMaskedId, true));
    REQUIRE(scene.AddLayerNode(HoleMaskedId, 1, "Grass"));
    REQUIRE(SetGroundMaterial(scene.tools.setup, scene.Info().Owner(), HoleMaskedId));
    REQUIRE(scene.Show());
    CHECK(grass->Thumbnail()->Icon() == ui::VectorImageKey::FromPath("Terrain/TargetWeight"));
    CHECK(rock->Thumbnail()->Icon() == ui::VectorImageKey::FromPath("Terrain/TargetUnknown"));
    CHECK(!grass->BlendLabel()->GetText().IsEmpty());
    CHECK(!(grass->BlendLabel()->GetText() == rock->BlendLabel()->GetText()));

    CHECK(scene.ShowsNotice(LayerNotice::Missing));
    CHECK(!scene.ShowsNotice(LayerNotice::Empty) && !scene.ShowsNotice(LayerNotice::Filtered));
    CHECK(!scene.ShowsNotice(LayerNotice::Refusal));

    // 빼기 상자는 undo 하나로 바꾸고, 되돌리면 상자도 돌아온다.
    const usize undo = scene.Level().UndoCount();
    PressElement(*rock->SubtractiveBox());
    REQUIRE(scene.Show());
    CHECK(scene.Level().UndoCount() == undo + 1);
    CHECK(rock->SubtractiveBox()->GetState() == ui::CheckState::Checked);
    REQUIRE(scene.Level().Undo() && scene.Show());
    CHECK(rock->SubtractiveBox()->GetState() == ui::CheckState::Unchecked);
    // 값만 바뀌면 줄을 다시 쓴다.
    CHECK(scene.Row("Rock") == rock);
}

// 줄을 누르면 칠할 layer가 된다. 밖에서 떼면 고르지 않는다.
TEST(TerrainLayerPanel_SelectsRow) {
    AssetEnv env;
    REQUIRE(env.Ready());
    LayerPanelScene scene(env);
    REQUIRE(scene.StartPanel(env));
    const SharedPtr<TerrainLayerRow> rock = scene.Row("Rock");
    const SharedPtr<TerrainLayerRow> bare = scene.Row("Bare");
    REQUIRE(rock && bare);
    LayerPanelScene::Click(*rock, input::MouseButton::Left);
    CHECK(scene.Mode()->PaintLayer() == scene.Layer("Rock"));

    CHECK(bare->OnPointerEvent(LayerPanelScene::PointerAt(*bare, ui::PointerEventType::Down,
                                                          input::MouseButton::Left))
              .handled);
    ui::PointerEvent outside =
        LayerPanelScene::PointerAt(*bare, ui::PointerEventType::Up, input::MouseButton::Left);
    outside.position = Vec2{-100, -100};
    CHECK(bare->OnPointerEvent(outside).releaseCapture);
    CHECK(scene.Mode()->PaintLayer() == scene.Layer("Rock"));
}

// 더하기 단추는 layer를 만들고 그 이름을 고치기 시작한다. 쓸 수 없는 이름은 확정되지 않는다.
TEST(TerrainLayerPanel_AddsAndRenames) {
    AssetEnv env;
    REQUIRE(env.Ready());
    LayerPanelScene scene(env);
    REQUIRE(scene.StartPanel(env));
    auto* add = Part<ui::Button>(scene.header, 0);
    REQUIRE(add != nullptr);
    const usize undo = scene.Level().UndoCount();
    PressElement(*add);
    REQUIRE(scene.Show());
    CHECK(scene.Level().UndoCount() == undo + 1);
    REQUIRE(scene.View().Rows().Size() == 4);
    CHECK(scene.HeaderText() == "4 Target Layers");
    const SharedPtr<TerrainLayerRow> added = scene.View().Rows()[3];
    CHECK(scene.Mode()->PaintLayer() == added->Layer());
    ui::InlineEditableText& name = *added->NameText();
    REQUIRE(name.IsInEditMode());
    CHECK(scene.View().Commands()->PendingRename().IsNone());

    // 있는 이름이다.
    Text problem;
    CHECK(!scene.View().Commands()->CheckName(added->Layer(), "Rock", problem));
    CHECK(!problem.IsEmpty());
    CHECK(scene.TypeName(name, "Mud"));
    CHECK(scene.HasLayer("Mud") && scene.ShowsLayers({{"Grass", "Rock", "Bare", "Mud"}}));
    CHECK(scene.Mode()->PaintLayer() == scene.Layer("Mud"));
    CHECK(scene.Level().UndoCount() == undo + 2);
}

TEST(TerrainLayerPanel_AsksBeforeRemoving) {
    AssetEnv env;
    REQUIRE(env.Ready());
    LayerPanelScene scene(env);
    REQUIRE(scene.StartPanel(env));
    PressElement(*scene.Row("Rock")->RemoveButton());
    CHECK(scene.layerQuestion.removeCount == 1);
    CHECK(scene.Show() && scene.HasLayer("Rock"));
    scene.layerQuestion.remove.Execute();
    REQUIRE(scene.Show());
    CHECK(!scene.HasLayer("Rock") && scene.ShowsLayers({{"Grass", "Bare"}}));
    REQUIRE(scene.Level().Undo() && scene.Show());
    CHECK(scene.ShowsLayers({{"Grass", "Rock", "Bare"}}));
}

// Auto-Fill은 묻고 나서 layer info를 채운다. 채우면 경고가 사라진다.
TEST(TerrainLayerPanel_FillsInfos) {
    AssetEnv env;
    REQUIRE(env.Ready());
    LayerPanelScene scene(env);
    REQUIRE(scene.StartPanel(env));
    REQUIRE(scene.Mode()->Settings().SetLayerInfoFolder(true, "/Game/Layers"));
    REQUIRE(scene.Show());
    const SharedPtr<ui::Element> folderCell = scene.MakeCell("layerInfoFolder");
    auto* folder = Part<ui::EditableTextBox>(folderCell);
    REQUIRE(folder != nullptr);
    CHECK(folder->Editor().GetText() == "/Game/Layers" && folder->Editor().IsReadOnly());

    auto* fill = Part<ui::Button>(scene.header, 2);
    REQUIRE(fill != nullptr && fill->IsEnabled());
    PressElement(*fill);
    REQUIRE(scene.layerQuestion.fillCount == 1);
    // 이름이 맞는 에셋이 없고 만들지도 않으면 그대로다.
    scene.layerQuestion.fill.Execute(TerrainAutoFillOptions{});
    REQUIRE(scene.Show());
    CHECK(scene.InfoOf("Bare").IsNull() && scene.ShowsNotice(LayerNotice::Missing));

    PressElement(*fill);
    REQUIRE(scene.layerQuestion.fillCount == 2);
    scene.layerQuestion.fill.Execute(TerrainAutoFillOptions{.createsMissing = true});
    REQUIRE(scene.Show());
    CHECK(!scene.InfoOf("Bare").IsNull());
    CHECK(!scene.ShowsNotice(LayerNotice::Missing));
    CHECK(!scene.Row("Bare")->CreateButton()->IsEnabled());
}

// 차례를 고르면 줄이 옮겨지고 지형에 남는다. 사용자 차례에서는 방향을 고를 수 없다.
TEST(TerrainLayerPanel_Sorts) {
    AssetEnv env;
    REQUIRE(env.Ready());
    LayerPanelScene scene(env);
    REQUIRE(scene.StartPanel(env));
    ui::ComboButton& sort = scene.Combo(0);
    REQUIRE(scene.Choose(sort, "Alphabetical"));
    CHECK(scene.ShowsLayers({{"Bare", "Grass", "Rock"}}));
    REQUIRE(scene.Choose(sort, "Descending"));
    CHECK(scene.ShowsLayers({{"Rock", "Grass", "Bare"}}));
    REQUIRE(sort.Open());
    CHECK(LayerPanelScene::MenuRowOf(sort, "Alphabetical")->IsChecked());
    CHECK(!LayerPanelScene::MenuRowOf(sort, "Default")->IsChecked());
    CHECK(LayerPanelScene::MenuRowOf(sort, "Descending")->IsChecked());
    sort.Close();
    REQUIRE(scene.Level().Undo() && scene.Level().Undo() && scene.Show());
    CHECK(scene.ShowsLayers({{"Grass", "Rock", "Bare"}}));

    REQUIRE(scene.Choose(sort, "Custom"));
    CHECK(!scene.Choose(sort, "Descending"));
}

// 낱말로 거르고, 모두 걸러지면 알린다. 쓰지 않는 layer도 숨길 수 있다.
TEST(TerrainLayerPanel_Filters) {
    AssetEnv env;
    REQUIRE(env.Ready());
    LayerPanelScene scene(env);
    REQUIRE(scene.StartPanel(env));
    REQUIRE(scene.TypeFilter("ro"));
    CHECK(scene.ShowsLayers({{"Rock"}}));
    CHECK(scene.HeaderText() == "3 Target Layers");
    REQUIRE(scene.TypeFilter("nothing"));
    CHECK(scene.View().Rows().IsEmpty() && scene.ShowsNotice(LayerNotice::Filtered));
    REQUIRE(scene.TypeFilter(""));
    CHECK(scene.View().Rows().Size() == 3 && !scene.ShowsNotice(LayerNotice::Filtered));

    (void)scene.Layers().Clear(scene.Layer("Grass"));
    REQUIRE(scene.Layers().Fill(scene.Layer("Rock")));
    REQUIRE(scene.Show());
    ui::ComboButton& unused = scene.Combo(1);
    REQUIRE(scene.Choose(unused, "Hide unused layers"));
    CHECK(scene.ShowsLayers({{"Rock"}}));
    REQUIRE(scene.Choose(unused, "Show all layers"));
    CHECK(scene.View().Rows().Size() == 3);
}

// layer가 없으면 알리고, 고를 것이 없는 단추는 꺼진다.
TEST(TerrainLayerPanel_ShowsEmpty) {
    AssetEnv env;
    REQUIRE(env.Ready());
    LayerPanelScene scene(env);
    REQUIRE(scene.StartPanel(env));
    for (const StringView name : {StringView("Grass"), StringView("Rock")}) {
        REQUIRE(scene.Layers().Remove(scene.Layer(name)));
    }

    REQUIRE(scene.Show());
    CHECK(scene.HeaderText() == "1 Target Layer");
    REQUIRE(scene.Layers().Remove(scene.Layer("Bare")) && scene.Show());
    CHECK(scene.View().Rows().IsEmpty() && scene.ShowsNotice(LayerNotice::Empty));
    CHECK(!scene.ShowsNotice(LayerNotice::Missing) && !scene.ShowsNotice(LayerNotice::Filtered));
    CHECK(!scene.Combo(0).IsEnabled() && !scene.Combo(1).IsEnabled());
    CHECK(!Part<ui::Button>(scene.header, 2)->IsEnabled());
    CHECK(Part<ui::SearchBox>(scene.list)->GetVisibility() == ui::Visibility::Hidden);
}

// 끌어 놓을 자리의 선은 layer가 정말 들어갈 쪽에 있다.
TEST(TerrainLayerPanel_DragsRows) {
    AssetEnv env;
    REQUIRE(env.Ready());
    LayerPanelScene scene(env);
    REQUIRE(scene.StartPanel(env));
    const SharedPtr<TerrainLayerRow> grass = scene.Row("Grass");
    const SharedPtr<TerrainLayerRow> bare = scene.Row("Bare");
    REQUIRE(grass && bare);

    // 고른 줄의 이름을 누르면 이름 고치기를 기다리고, 끌기가 시작되면 그만둔다.
    LayerPanelScene::Click(*grass, input::MouseButton::Left);
    ui::InlineEditableText& name = *grass->NameText();
    (void)name.OnPointerEvent(
        LayerPanelScene::PointerAt(name, ui::PointerEventType::Down, input::MouseButton::Left));
    CHECK(name.HasPendingEnter());
    ui::DragEvent down = LayerPanelScene::DragOver(*grass, *bare);
    CHECK(!name.HasPendingEnter());
    CHECK(bare->DropsBelow() == Optional<bool>(true));
    bare->OnDragLeave(down);
    CHECK(!bare->DropsBelow());
    CHECK(grass->OnDragOver(down) == ui::DragOverReply::Accept && !grass->DropsBelow());
    CHECK(bare->OnDragOver(down) == ui::DragOverReply::Accept);
    const usize undo = scene.Level().UndoCount();
    CHECK(bare->OnDrop(down) && !bare->DropsBelow());
    REQUIRE(scene.Show());
    CHECK(scene.ShowsLayers({{"Rock", "Bare", "Grass"}}));
    CHECK(scene.Level().UndoCount() == undo + 1);
    CHECK(scene.Mode()->LayerList().Ordering().order == TerrainTargetLayerOrder::Custom);

    ui::DragEvent up = LayerPanelScene::DragOver(*grass, *scene.Row("Rock"));
    CHECK(scene.Row("Rock")->DropsBelow() == Optional<bool>(false));
    CHECK(scene.Row("Rock")->OnDrop(up) && scene.Show());
    CHECK(scene.ShowsLayers({{"Grass", "Rock", "Bare"}}));

    // 다른 지형의 layer는 받지 않는다.
    auto foreign = SharedPtr<TerrainLayerDragOperation>::TryMake(env.allocator, scene.shaper,
                                                                 Guid{1, 2}, scene.Layer("Rock"));
    REQUIRE(foreign);
    up.operation = foreign.Value();
    CHECK(grass->OnDragOver(up) == ui::DragOverReply::Unhandled && !grass->OnDrop(up));
}

// 오른쪽 단추의 메뉴는 고르지 않은 줄에도 그 줄의 일을 한다.
TEST(TerrainLayerPanel_RowMenu) {
    AssetEnv env;
    REQUIRE(env.Ready());
    LayerPanelScene scene(env);
    REQUIRE(scene.StartPanel(env));
    const SharedPtr<TerrainLayerRow> rock = scene.Row("Rock");
    REQUIRE(rock);
    ui::MenuAnchor& menu = *scene.View().Menu();
    const Name selected = scene.Mode()->PaintLayer();
    LayerPanelScene::Click(*rock, input::MouseButton::Right);
    REQUIRE(menu.IsOpen());
    CHECK(scene.View().MenuLayer() == scene.Layer("Rock"));
    CHECK(scene.Mode()->PaintLayer() == selected);
    CHECK(scene.Choose(menu, "Fill Layer"));
    CHECK(scene.Weight(scene.InfoOf("Rock")) == NumericLimits<uint8>::Max());
    LayerPanelScene::Click(*rock, input::MouseButton::Right);
    CHECK(scene.Choose(menu, "Clear Weightmap Layer"));
    CHECK(scene.Weight(scene.InfoOf("Rock")) == 0);
    LayerPanelScene::Click(*rock, input::MouseButton::Right);
    CHECK(scene.Choose(menu, "Rename Layer"));
    CHECK(rock->NameText()->IsInEditMode());
    rock->NameText()->CancelEditMode();

    // layer info가 없으면 채우거나 비울 수 없다.
    LayerPanelScene::Click(*scene.Row("Bare"), input::MouseButton::Right);
    CHECK(!scene.Choose(menu, "Fill Layer"));
    LayerPanelScene::Click(*scene.Row("Bare"), input::MouseButton::Right);
    CHECK(!scene.Choose(menu, "Clear Weightmap Layer"));

    LayerPanelScene::Click(*rock, input::MouseButton::Right);
    REQUIRE(menu.IsOpen());
    ui::MenuRow* transfer = LayerPanelScene::MenuRowOf(menu, "Import From/Export To File...");
    REQUIRE(transfer != nullptr);
    transfer->Invoke();
    menu.Close();
    CHECK(scene.Mode()->Tool() == TerrainToolKind::ImportExport);
}

// 높이와 구멍의 줄은 하나이고, 메뉴에는 파일 도구와 비우기만 있다.
TEST(TerrainLayerPanel_HeightRow) {
    AssetEnv env;
    REQUIRE(env.Ready());
    LayerPanelScene scene(env);
    REQUIRE(scene.StartPanel(env));
    REQUIRE(scene.Mode()->SetToolMode(TerrainToolMode::Sculpt) && scene.Update());
    REQUIRE(scene.ShowRows());
    CHECK(scene.HeaderText() == "Layers");
    REQUIRE(scene.View().Rows().Size() == 1);
    const SharedPtr<TerrainLayerRow> row = scene.View().Rows()[0];
    CHECK(row->Target() == TerrainLayerTarget::Height && row->Layer().IsNone());
    CHECK(!row->NameText() && !row->RemoveButton());
    LayerPanelScene::Click(*row, input::MouseButton::Right);
    ui::MenuAnchor& menu = *scene.View().Menu();
    REQUIRE(menu.IsOpen());
    CHECK(LayerPanelScene::MenuRowOf(menu, "Fill Layer") == nullptr);
    CHECK(LayerPanelScene::MenuRowOf(menu, "Rename Layer") == nullptr);
    CHECK(LayerPanelScene::MenuRowOf(menu, "Clear Heightmap Layer") != nullptr);
    menu.Close();
}

// Layer Debug의 색 하나는 layer 하나에만 있다.
TEST(TerrainLayerPanel_DebugChannels) {
    AssetEnv env;
    REQUIRE(env.Ready());
    LayerPanelScene scene(env);
    REQUIRE(scene.StartPanel(env));
    TerrainLayerCommands& commands = *scene.View().Commands();
    REQUIRE(scene.Mode()->Display() != nullptr);
    const Name grass = scene.Layer("Grass");
    const Name rock = scene.Layer("Rock");
    commands.SetDebugChannel(grass, 1);
    REQUIRE(scene.Show());
    CHECK(commands.DebugChannel(grass) == 1 && commands.DebugChannel(rock) == 0);
    commands.SetDebugChannel(rock, 1);
    REQUIRE(scene.Show());
    CHECK(commands.DebugChannel(grass) == 0 && commands.DebugChannel(rock) == 1);
    CHECK(scene.Row("Rock")->ChannelSwitch()->HasValue(1));
    CHECK(scene.Row("Grass")->ChannelSwitch()->HasValue(0));
    commands.SetDebugChannel(rock, 0);
    CHECK(commands.DebugChannel(rock) == 0);
}

// 모드가 끝난 뒤에 남은 줄은 아무 일도 하지 않는다.
TEST(TerrainLayerPanel_SurvivesMode) {
    AssetEnv env;
    REQUIRE(env.Ready());
    LayerPanelScene scene(env);
    REQUIRE(scene.StartPanel(env));
    const SharedPtr<TerrainLayerRow> rock = scene.Row("Rock");
    REQUIRE(rock);
    PressElement(*rock->RemoveButton());
    REQUIRE(scene.modes.Activate(editor::SelectionModeId));
    CHECK(scene.View().Commands()->Mode() == nullptr);
    const usize undo = scene.Level().UndoCount();
    LayerPanelScene::Click(*rock, input::MouseButton::Left);
    PressElement(*rock->SubtractiveBox());
    PressElement(*Part<ui::Button>(scene.header, 0));
    PressElement(*Part<ui::Button>(scene.header, 1));
    scene.layerQuestion.remove.ExecuteIfBound();
    REQUIRE(scene.Frame());
    CHECK(scene.Level().UndoCount() == undo && scene.HasLayer("Rock"));
}

} // namespace rocks::test::terrain_editor::layer_panel_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
