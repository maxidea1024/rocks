// 식생 팔레트의 화면 시험이다(Docs/Design/Foliage 11.9절, 11.14절 FL3a6b).
#include "FoliagePalettePanelTestSupport.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include "../Private/Panel/FoliagePaletteText.h"

#include <Base/InitializerList.h>
#include <World/Primitives/TriggerSphere.generated.h>
#include <World/Primitives/TriggerSphere.h>

namespace rocks::test::foliage_palette_panel_tests_file {

namespace {

using namespace rocks::test::foliage_palette_panel_support;

const AssetId Bush = FixedId(BushAsset);
constexpr StringView OakPath = "/Game/Trees/Oak";
constexpr StringView PinePath = "/Game/Trees/pine";
constexpr StringView RockPath = "/Game/Rocks/Rock";

struct CountCase {
    usize count;
    StringView text;
};

} // namespace

// 1000부터 유효 숫자 셋으로 줄이고, 반올림이 단위를 넘으면 다음 단위로 적는다.
TEST(FoliageEditor_PaletteShortensCounts) {
    AssetEnv env;
    REQUIRE(env.Ready());
    constexpr CountCase Cases[] = {{0, "0"},        {999, "999"},        {1000, "1K"},
                                   {1234, "1.23K"}, {45678, "45.7K"},    {999499, "999K"},
                                   {999999, "1M"},  {12345678, "12.3M"}, {2500000000ull, "2.5B"},
                                   {1999999, "2M"}};
    for (const CountCase& each : Cases) {
        CHECK(SaysText(FoliageShortCount(each.count), each.text));
    }
}

// 이름의 차례로 보이고(대소문자 무시), 머리줄로 뒤집고, 이름으로 거른다. 걸러진 것은 고른 것에서
// 빠지고 전체 수는 그대로다.
TEST(FoliageEditor_PaletteSortsAndSearches) {
    AssetEnv env;
    REQUIRE(env.Ready());
    PaletteScene scene(env);
    REQUIRE(scene.Start() && scene.SetLook(true));
    const AssetId pine = scene.AddType(PinePath);
    const AssetId oak = scene.AddType(OakPath);
    const FoliagePaletteItems& items = scene.Views().Items();
    REQUIRE(items.Shown().Size() == 3);
    CHECK(items.Shown()[0].type == Bush && items.Shown()[1].type == oak &&
          items.Shown()[2].type == pine);

    scene.Views().Header()->RequestSort(FoliagePaletteViews::NameColumn);
    REQUIRE(scene.Update());
    CHECK(items.Shown()[0].type == pine && items.Shown()[2].type == Bush);
    CHECK(scene.Views().Header()->GetSortMode(FoliagePaletteViews::NameColumn) ==
          ui::ColumnSortMode::Descending);

    scene.Views().Active().ClearSelection();
    REQUIRE(scene.Choose(oak) && scene.Choose(pine));
    CHECK(scene.HasChosen(Span<const AssetId>({pine, oak})));
    REQUIRE(scene.Views().SetSearch("PIN") && scene.Views().Refresh() && scene.Update());
    CHECK(items.Shown().Size() == 1 && items.Shown()[0].type == pine);
    CHECK(items.TypeCount() == 3 && scene.HasChosen(Span<const AssetId>(&pine, 1)));
    REQUIRE(scene.Views().SetSearch("nothing") && scene.Pane().Refresh());
    CHECK(scene.Commands().Chosen().IsEmpty() && IsShown(scene.Pane().EmptyHint()));
}

// 상자는 그 타입만, 고른 줄의 상자는 고른 것 모두를 바꾼다. 머리줄은 보이는 것 모두를 바꾼다.
// 레벨은 바뀌지 않는다.
TEST(FoliageEditor_PaletteTogglesTypes) {
    AssetEnv env;
    REQUIRE(env.Ready());
    PaletteScene scene(env);
    REQUIRE(scene.Start() && scene.SetLook(true));
    const AssetId pine = scene.AddType(PinePath);
    const AssetId oak = scene.AddType(OakPath);
    REQUIRE(scene.Document().History().Reset() && scene.Entry(oak) != nullptr);
    scene.Views().Active().ClearSelection();
    PressKey(*scene.Entry(oak)->Check());
    REQUIRE(scene.Update());
    CHECK(!scene.IsEnabled(oak) && scene.IsEnabled(pine) && scene.IsEnabled(Bush));
    CHECK(scene.Entry(oak)->Check()->GetState() == ui::CheckState::Unchecked);
    CHECK(scene.Views().AllCheck()->GetState() == ui::CheckState::Indeterminate);

    REQUIRE(scene.Choose(oak) && scene.Choose(pine));
    PressKey(*scene.Entry(pine)->Check());
    REQUIRE(scene.Update());
    CHECK(!scene.IsEnabled(oak) && !scene.IsEnabled(pine) && scene.IsEnabled(Bush));
    REQUIRE(scene.Update());
    PressKey(*scene.Views().AllCheck());
    REQUIRE(scene.Update());
    CHECK(scene.IsEnabled(oak) && scene.IsEnabled(pine) && scene.IsEnabled(Bush));
    PressKey(*scene.Views().AllCheck());
    CHECK(!scene.IsEnabled(oak) && !scene.IsEnabled(pine) && !scene.IsEnabled(Bush));
    CHECK(scene.Document().History().UndoCount() == 0);
}

// 고른 줄은 보기를 바꿔도 남는다. 보기는 모드를 껐다 켜도 남는다.
TEST(FoliageEditor_PaletteKeepsTheSelectionAcrossViews) {
    AssetEnv env;
    REQUIRE(env.Ready());
    PaletteScene scene(env);
    REQUIRE(scene.Start());
    const AssetId oak = scene.AddType(OakPath);
    CHECK(!scene.Views().Look().showsList);
    CHECK(ui::ElementCast<FoliagePaletteTile>(scene.Entry(oak)) != nullptr);
    scene.Views().Active().ClearSelection();
    REQUIRE(scene.Choose(oak) && scene.SetLook(true));
    CHECK(ui::ElementCast<FoliagePaletteRow>(scene.Entry(oak)) != nullptr);
    CHECK(scene.HasChosen(Span<const AssetId>(&oak, 1)));
    CHECK(scene.Views().Active().SelectedKeys().Size() == 1);
    REQUIRE(scene.Choose(Bush) && scene.SetLook(false));
    CHECK(scene.HasChosen(Span<const AssetId>({Bush, oak})));

    FoliagePaletteLook look = scene.Mode()->PaletteLook();
    look.showsList = true;
    look.showsToolTips = false;
    look.thumbnailScale = 7.0f;
    scene.Mode()->SetPaletteLook(look);
    CHECK(scene.Mode()->PaletteLook().thumbnailScale == 1.0f);
    REQUIRE(scene.modes.Activate(editor::SelectionModeId) && scene.Enter());
    CHECK(scene.Mode()->PaletteLook() == look.Clamped());
}

// 작은 썸네일에는 상자와 수가 없다. 상자는 마우스가 있거나, 고른 것 가운데 하나에 마우스가 있을 때
// 보인다.
TEST(FoliageEditor_PaletteTilesShowOverlays) {
    AssetEnv env;
    REQUIRE(env.Ready());
    PaletteScene scene(env);
    REQUIRE(scene.Start());
    const AssetId oak = scene.AddType(OakPath);
    const AssetId pine = scene.AddType(PinePath);
    scene.Views().Active().ClearSelection();
    auto* const oakTile = ui::ElementCast<FoliagePaletteTile>(scene.Entry(oak));
    auto* const pineTile = ui::ElementCast<FoliagePaletteTile>(scene.Entry(pine));
    REQUIRE(oakTile != nullptr && pineTile != nullptr);
    CHECK(oakTile->Check()->GetVisibility() == ui::Visibility::Hidden);
    CHECK(IsShown(oakTile->CountBadge()) && SaysText(oakTile->CountLabel()->BoundText(), "0"));
    oakTile->OnMouseEnter(PanelUser);
    CHECK(oakTile->Check()->GetVisibility() == ui::Visibility::Visible);
    CHECK(pineTile->Check()->GetVisibility() == ui::Visibility::Hidden);
    REQUIRE(scene.Choose(oak) && scene.Choose(pine) && scene.Show());
    CHECK(pineTile->Check()->GetVisibility() == ui::Visibility::Visible);
    oakTile->OnMouseLeave(PanelUser);
    CHECK(pineTile->Check()->GetVisibility() == ui::Visibility::Hidden);

    FoliagePaletteLook look = scene.Mode()->PaletteLook();
    look.thumbnailScale = 0.0f;
    scene.Mode()->SetPaletteLook(look);
    REQUIRE(scene.Update() && scene.Entry(oak) != nullptr);
    auto* const small = ui::ElementCast<FoliagePaletteTile>(scene.Entry(oak));
    CHECK(!IsShown(small->CountBadge()) && !IsShown(small->Check()));
}

// 놓인 식생이 있으면 묻고, 그러겠다고 할 때만 뺀다. 놓인 것이 없으면 묻지 않는다. 하나가 되돌리기
// 하나다.
TEST(FoliageEditor_PaletteAsksBeforeRemoving) {
    AssetEnv env;
    REQUIRE(env.Ready());
    PaletteScene scene(env);
    REQUIRE(scene.Start() && scene.Press(scene.At(0.0, 0.0)));
    scene.Release(scene.At(0.0, 0.0));
    const AssetId oak = scene.AddType(OakPath);
    REQUIRE(scene.Document().History().Reset() && scene.CountBushes() > 0);
    CHECK(scene.HasChosen(Span<const AssetId>(&oak, 1)));
    scene.Answer(false);
    scene.Commands().Remove();
    REQUIRE(scene.Update());
    CHECK(scene.questions == 0 && scene.Views().Items().TypeCount() == 1);
    CHECK(scene.Document().History().UndoCount() == 1);

    CHECK(!scene.Commands().CanRemove());
    REQUIRE(scene.Choose(Bush));
    scene.Commands().Remove();
    REQUIRE(scene.Update());
    CHECK(scene.questions == 1 && scene.CountBushes() > 0);
    CHECK(scene.Views().Items().TypeCount() == 1);
    scene.Answer(true);
    scene.Commands().Remove();
    REQUIRE(scene.Update());
    CHECK(scene.questions == 2 && scene.CountBushes() == 0);
    CHECK(scene.Views().Items().TypeCount() == 0 && IsShown(scene.Pane().EmptyHint()));
    CHECK(scene.Document().History().UndoCount() == 2);
}

// Delete 키가 고른 타입을 뺀다.
TEST(FoliageEditor_PaletteDeleteKeyRemoves) {
    AssetEnv env;
    REQUIRE(env.Ready());
    PaletteScene scene(env);
    REQUIRE(scene.Start() && scene.Choose(Bush));
    input::InputEvent event;
    event.type = input::InputEventType::KeyDown;
    event.key = input::Key::Delete;
    CHECK(scene.Views()
              .OnKeyEvent({.user = PanelUser, .input = event, .chord = {.key = event.key}})
              .IsHandled());
    REQUIRE(scene.Update());
    CHECK(scene.Views().Items().TypeCount() == 0);
}

// 메뉴는 들을 것만 보인다. 놓인 식생을 고르는 것은 고르는 도구에서만 듣는다.
TEST(FoliageEditor_PaletteMenuFollowsTheTypes) {
    AssetEnv env;
    REQUIRE(env.Ready());
    PaletteScene scene(env);
    REQUIRE(scene.Start() && scene.Press(scene.At(0.0, 0.0)));
    scene.Release(scene.At(0.0, 0.0));
    REQUIRE(scene.Update() && scene.Choose(Bush) && scene.OpenMenu());
    ui::MenuAnchor& menu = *scene.Views().ContextMenu();
    CHECK(scene.MenuEntry(menu, "Activate") == nullptr);
    CHECK(scene.MenuEntry(menu, "Include Actors") != nullptr);
    CHECK(scene.MenuEntry(menu, "Exclude Actors") != nullptr);
    CHECK(scene.MenuEntry(menu, "Update Foliage Actors") == nullptr);
    CHECK(!scene.PressMenu(menu, "Select All Instances"));
    REQUIRE(scene.PressMenu(menu, "Deactivate") && scene.Update());
    CHECK(!scene.IsEnabled(Bush));

    menu.Close();
    REQUIRE(scene.PressTool("Select") && scene.OpenMenu());
    CHECK(scene.MenuEntry(menu, "Deactivate") == nullptr);
    REQUIRE(scene.PressMenu(menu, "Select All Instances"));
    CHECK(scene.Mode()->Session().Selection().Count() == scene.CountBushes());
    menu.Close();
    REQUIRE(scene.OpenMenu() && scene.PressMenu(menu, "Deselect All Instances"));
    CHECK(scene.Mode()->Session().Selection().IsEmpty());
}

// 타입과 어긋난 액터가 있으면 단추와 메뉴 항목이 나오고, 단추가 액터를 맞춘다.
TEST(FoliageEditor_PaletteUpdatesStaleActors) {
    AssetEnv env;
    REQUIRE(env.Ready());
    PaletteScene scene(env);
    REQUIRE(scene.StartAssetEditing() && scene.Start() && scene.Press(scene.At(0.0, 0.0)));
    scene.Release(scene.At(0.0, 0.0));
    REQUIRE(scene.Update() && scene.Choose(Bush));
    ui::Element* const button = scene.Pane().UpdateActorsButton();
    REQUIRE(button != nullptr);
    CHECK(!IsShown(button));
    REQUIRE(scene.EditBush([](FoliageTypeActor& type) noexcept {
        type.actorClass = ClassRef<Actor>::Of<TriggerSphere>();
    }));
    REQUIRE(scene.Update() && scene.assetEditing->History().Undo() && scene.Update());
    CHECK(IsShown(button) && scene.CountBushes() == 0);
    REQUIRE(scene.OpenMenu());
    CHECK(scene.MenuEntry(*scene.Views().ContextMenu(), "Update Foliage Actors") != nullptr);
    PressKey(*button);
    REQUIRE(scene.Update());
    CHECK(!IsShown(button) && scene.CountBushes() > 0);
}

// 저장 단추는 바뀐 타입에만 있다. 고른 줄이면 고른 것을 모두 저장한다.
TEST(FoliageEditor_PaletteSavesTypes) {
    AssetEnv env;
    REQUIRE(env.Ready());
    PaletteScene scene(env);
    REQUIRE(scene.Start() && scene.SetLook(true));
    // 상자 타입은 만들고 저장하지 않았다. 새로 만든 것은 저장했다.
    const AssetId oak = scene.AddType(OakPath);
    REQUIRE(scene.Entry(Bush) != nullptr && scene.Entry(oak) != nullptr);
    CHECK(IsShown(scene.Entry(Bush)->SaveButton()) && !IsShown(scene.Entry(oak)->SaveButton()));
    PressKey(*scene.Entry(Bush)->SaveButton());
    REQUIRE(scene.saver.calls == 1 && scene.saver.saved.Size() == 1);
    CHECK(scene.saver.saved[0] == Bush && !scene.Commands().CanSave());
    REQUIRE(scene.Choose(Bush) && scene.Commands().CanSave());
    PressKey(*scene.Entry(Bush)->SaveButton());
    CHECK(scene.saver.calls == 2 && scene.saver.saved.Size() == 2);
}

// 있는 타입을 더하면 그 줄만 고르고 되돌리기를 남기지 않는다. 새 타입은 이름을 물어 만든다.
TEST(FoliageEditor_PaletteAddsTypes) {
    AssetEnv env;
    REQUIRE(env.Ready());
    PaletteScene scene(env);
    REQUIRE(scene.Start());
    const AssetId oak = scene.AddType(OakPath);
    CHECK(scene.HasChosen(Span<const AssetId>(&oak, 1)));
    REQUIRE(scene.Choose(Bush) && scene.Document().History().Reset());
    scene.Adder().Add(Span<const AssetId>(&oak, 1));
    REQUIRE(scene.Update());
    CHECK(scene.HasChosen(Span<const AssetId>(&oak, 1)));
    CHECK(scene.Document().History().UndoCount() == 0);

    CHECK(!scene.Adder().CanCreate());
    scene.Adder().SetAskPath(FoliageTypeAdder::AskPath::CreateLambda(
        [](const Text&, StringView, StringView name,
           Delegate<void(StringView)>&& accept) noexcept -> Result<void> {
            CHECK(!name.IsEmpty());
            accept.ExecuteIfBound("/Game/Foliage/Fern");
            return Result<void>::Success();
        }));
    scene.Adder().CreateNew(FoliageTypeAdder::NewType::Actor);
    REQUIRE(scene.Update());
    CHECK(scene.Views().Items().TypeCount() == 3 && scene.Commands().Chosen().Size() == 1);
    CHECK(scene.Document().History().UndoCount() == 1);
}

// 메시를 놓으면 타입을 메시 옆에 만든다. 같은 메시를 또 놓으면 만들지 않고 그 줄을 고른다. 다른
// 에셋은 받지 않는다.
TEST(FoliageEditor_PaletteMakesATypeForAMesh) {
    AssetEnv env;
    REQUIRE(env.Ready());
    PaletteScene scene(env);
    REQUIRE(scene.Start());
    const AssetId rock = scene.MakeAsset(RockPath, GeneratedType<StaticMesh>::Id());
    uint32 asked = 0;
    scene.Adder().SetAskPath(FoliageTypeAdder::AskPath::CreateLambda(
        [&asked](const Text&, StringView folder, StringView name,
                 Delegate<void(StringView)>&& accept) noexcept -> Result<void> {
            ++asked;
            CHECK(folder == "/Game/Rocks" && name == "Rock_FoliageType");
            accept.ExecuteIfBound("/Game/Rocks/Rock_FoliageType");
            return Result<void>::Success();
        }));
    const ui::DragEvent mesh = scene.Drag(rock, GeneratedType<StaticMesh>::Id());
    CHECK(scene.Pane().OnDragOver(mesh) == ui::DragOverReply::Accept);
    REQUIRE(scene.Pane().OnDrop(mesh) && scene.Update());
    CHECK(asked == 1 && scene.Views().Items().TypeCount() == 2);
    REQUIRE(scene.Commands().Chosen().Size() == 1);
    const AssetId made = scene.Commands().Chosen()[0];
    CHECK(made != Bush && scene.Document().History().UndoCount() == 1);

    scene.Views().Active().ClearSelection();
    REQUIRE(scene.Pane().OnDrop(mesh) && scene.Update());
    CHECK(asked == 1 && scene.Views().Items().TypeCount() == 2);
    CHECK(scene.HasChosen(Span<const AssetId>(&made, 1)));

    const ui::DragEvent other = scene.Drag(rock, GeneratedType<TriggerBox>::Id());
    CHECK(scene.Pane().OnDragOver(other) == ui::DragOverReply::Reject);
    CHECK(!scene.Pane().OnDrop(other));
    CHECK(scene.Pane().OnDragOver({}) == ui::DragOverReply::Unhandled);
}

// 고른 식생의 타입을 팔레트에서 고른다. 고른 것이 없으면 듣지 않는다.
TEST(FoliageEditor_PaletteReflectsTheSelection) {
    AssetEnv env;
    REQUIRE(env.Ready());
    PaletteScene scene(env);
    REQUIRE(scene.Start() && scene.Press(scene.At(0.0, 0.0)));
    scene.Release(scene.At(0.0, 0.0));
    const AssetId oak = scene.AddType(OakPath);
    CHECK(scene.HasChosen(Span<const AssetId>(&oak, 1)) && !scene.Mode()->CanReflectSelection());
    REQUIRE(scene.PressTool("Select") && scene.PressTool("All"));
    REQUIRE(scene.Mode()->CanReflectSelection());
    scene.Mode()->ReflectSelection();
    REQUIRE(scene.Update());
    CHECK(scene.HasChosen(Span<const AssetId>(&Bush, 1)));
}

// 더하는 메뉴와 보기 메뉴가 열리고, 보기 메뉴가 보기를 바꾼다.
TEST(FoliageEditor_PaletteBarMenus) {
    AssetEnv env;
    REQUIRE(env.Ready());
    PaletteScene scene(env);
    REQUIRE(scene.Start());
    FoliagePaletteBar& bar = scene.Pane().Bar();
    REQUIRE(bar.AddButton()->OpenAt({}, PanelUser) && scene.Show());
    CHECK(scene.MenuEntry(*bar.AddButton(), "New Static Mesh Foliage") != nullptr);
    CHECK(scene.MenuEntry(*bar.AddButton(), "New Actor Foliage") != nullptr);
    bar.AddButton()->Close();
    REQUIRE(bar.ViewButton()->OpenAt({}, PanelUser) && scene.Show());
    CHECK(!scene.PressMenu(*bar.ViewButton(), "Reflect Selection in Palette"));
    REQUIRE(scene.PressMenu(*bar.ViewButton(), "Show Tooltips"));
    CHECK(!scene.Mode()->PaletteLook().showsToolTips);
    REQUIRE(scene.PressMenu(*bar.ViewButton(), "List") && scene.Update());
    CHECK(scene.Views().Look().showsList && IsShown(scene.Views().Header()));
}

// 모드를 끄면 팔레트는 꺼진 화면으로 남고 아무 일도 하지 않는다.
TEST(FoliageEditor_PaletteOutlivesTheMode) {
    AssetEnv env;
    REQUIRE(env.Ready());
    PaletteScene scene(env);
    REQUIRE(scene.Start() && scene.Choose(Bush));
    REQUIRE(scene.modes.Activate(editor::SelectionModeId));
    CHECK(!scene.panel->IsEnabled() && !scene.Commands().CanRemove());
    CHECK(!scene.Adder().CanEdit() && !scene.Commands().CanSelectInstances());
    scene.Commands().Remove();
    scene.Commands().SetEnabled(false);
    scene.Commands().UpdateStaleActors();
    CHECK(scene.Pane().Refresh());
}

} // namespace rocks::test::foliage_palette_panel_tests_file
#endif
