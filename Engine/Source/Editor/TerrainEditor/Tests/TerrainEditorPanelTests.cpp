// 지형 편집 모드의 패널 시험이다(Docs/Design/Terrain 7.9.6절 — 에디터 데이터 빌드): 도구마다 보이는
// 줄, 값 칸과 undo, 가져올 파일, 단추, 대상 지형, 편집할 수 없을 때, 모드가 끝난 뒤.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Core/Containers/Array.h>
#include <Core/Text/String.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorBackend/Transactions/TransactionScope.h>
#include <EditorViewport/Modes/EditorModeIds.h>
#include <Localization/Text.h>
#include <Platform/File.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <TerrainTools/Files/TerrainFileFormatRegistry.h>
#include <TerrainTools/Files/TerrainSampleFormat.h>
#include <TestSupport/Test.h>
#include <ToolElements/Controls/NoticeBox.h>
#include <ToolElements/Dialogs/AppReturnType.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Controls/EditableTextBox.h>
#include <UiFramework/Controls/SegmentedControl.h>
#include <UiFramework/Controls/TextComboBox.h>
#include <UiFramework/Controls/VectorInputBox.h>

#include "../Private/Panel/TerrainFileDialog.h"
#include "TerrainImportTestFolder.h"
#include "TerrainPanelTestSupport.h"

namespace rocks::test::terrain_editor::editor_panel_tests_file {

using namespace panel_support;

namespace {

constexpr uint16 PanelHeight = 40000;
constexpr TerrainFileSize PanelWide{.width = 32, .height = 8};
constexpr TerrainFileSize PanelTall{.width = 8, .height = 32};

// 크기 후보가 둘인 높이 형식이다.
class TwoSizeFormat final : public TerrainHeightFileFormat {
public:
    Text Description() const noexcept override {
        return Text::FromValue("Two sizes");
    }

    Span<const StringView> Extensions() const noexcept override {
        static constexpr StringView Names[] = {"two"};
        return Names;
    }

    TerrainFileReport ReadSizes(platform::FileSystem&, StringView,
                                Array<TerrainFileSize>& sizes) const noexcept override {
        sizes.Clear();
        CHECK(sizes.TryPushBack(PanelWide) && sizes.TryPushBack(PanelTall));
        return {};
    }

    TerrainFileReport Read(platform::FileSystem&, StringView, const TerrainFileSize& size,
                           Array<uint16>& heights) const noexcept override {
        heights.Clear();
        CHECK(heights.TryResize(size.Count()));
        for (uint16& height : heights) {
            height = PanelHeight;
        }

        return {};
    }
};

constexpr float DragStep = 40.0f;

// 값 칸 하나를 끈다. Move마다 step만큼 움직인다. 음수면 값이 줄어든다.
void DragSpin(ui::SpinBox& spin, float step, int32 count) noexcept {
    (void)spin.OnPointerEvent({.type = ui::PointerEventType::Down, .position = {0.0f, 4.0f}});
    float at = step;
    for (int32 index = 0; index <= count; ++index) {
        (void)spin.OnPointerEvent({.type = ui::PointerEventType::Move, .position = {at, 4.0f}});
        at += step;
    }

    (void)spin.OnPointerEvent({.type = ui::PointerEventType::Up, .position = {at - step, 4.0f}});
}

// 단추 아래의 알림이다. 접혀 있으면 null이다.
ui::NoticeBox* ShownNotice(const SharedPtr<ui::Element>& actions) noexcept {
    ui::NoticeBox* notice = Part<ui::NoticeBox>(actions);
    CHECK(notice != nullptr);
    return notice != nullptr && notice->GetVisibility() == ui::Visibility::Visible ? notice
                                                                                   : nullptr;
}

} // namespace

// 도구와 만드는 방식마다 정한 줄이 정한 차례로 보인다.
TEST(TerrainEditorPanel_RowsFollowTool) {
    AssetEnv env;
    REQUIRE(env.Ready());
    PanelScene scene(env);
    REQUIRE(scene.Start(env) && scene.MakePanel());
    TerrainEditMode& mode = *scene.Mode();
    REQUIRE(scene.Update());
    CHECK(scene.CategoryName(0) == "Brush Settings");
    CHECK(scene.HasRows({{"brushComponentSize", "SelectedComponents", "ClearSelection"}}));
    CHECK(PanelShowsAs(scene.panel->Description()->BoundText(),
                       "Select terrain components to limit later tools, or to edit their "
                       "details."));
    REQUIRE(mode.SetTool(TerrainToolKind::Add) && scene.Update());
    CHECK(scene.HasRows({{"brushComponentSize"}}));

    REQUIRE(mode.SetTool(TerrainToolKind::New) && scene.Update());
    CHECK(scene.CategoryName(0) == "New Terrain");
    CHECK(
        scene.HasRows({{"Source", "material", "layerInfoFolder", "NewLayers", "NewLayersHint",
                        "location", "rotation", "Scale", "SectionSize", "SectionsPerComponent",
                        "NumberOfComponents", "OverallResolution", "TotalComponents", "Actions"}}));

    // 전환 단추는 모드의 상태를 바꾸고, 파일 줄이 생긴다. 설정의 undo에는 남지 않는다.
    const SharedPtr<ui::Element> source = scene.MakeCell("Source");
    auto* control = Part<ui::SegmentedControl>(source);
    REQUIRE(control != nullptr && control->SegmentCount() == 2);
    PressElement(*control->Segment(1));
    CHECK(mode.IsImporting() && scene.SettingsUndo() == 0);
    REQUIRE(scene.Update());
    CHECK(
        scene.HasRows({{"Source", "HeightmapFile", "HeightmapResolution", "material",
                        "alphamapType", "layerInfoFolder", "NewLayers", "NewLayersHint", "location",
                        "rotation", "Scale", "SectionSize", "SectionsPerComponent",
                        "NumberOfComponents", "OverallResolution", "TotalComponents", "Actions"}}));

    // 타일 파일이면 세로 뒤집기가 보인다(읽지 못한 까닭은 파일 칸이 보인다).
    mode.ChooseImportFile("Missing_x<x>_y<y>.png", false);
    scene.FinishImport();
    REQUIRE(scene.Update());
    CHECK(scene.RowKey("flipYAxis") != 0);
    const SharedPtr<ui::Element> actions = scene.MakeCell("Actions");
    CHECK(ShownNotice(actions) == nullptr);
}

// 크기 칸은 설정 문서의 undo 하나씩으로 바꾸고, 다른 칸이 새 값을 따라온다.
TEST(TerrainEditorPanel_CellsChangeSizing) {
    AssetEnv env;
    REQUIRE(env.Ready());
    PanelScene scene(env);
    REQUIRE(scene.Start(env, false) && scene.MakePanel() && scene.Update());
    const SharedPtr<ui::Element> sizeCell = scene.MakeCell("SectionSize");
    const SharedPtr<ui::Element> sectionsCell = scene.MakeCell("SectionsPerComponent");
    const SharedPtr<ui::Element> countCell = scene.MakeCell("NumberOfComponents");
    const SharedPtr<ui::Element> resolutionCell = scene.MakeCell("OverallResolution");
    const SharedPtr<ui::Element> totalCell = scene.MakeCell("TotalComponents");
    auto* size = Part<ui::TextComboBox>(sizeCell);
    auto* sections = Part<ui::TextComboBox>(sectionsCell);
    auto* countX = Part<ui::NumericEntryBox>(countCell, 0);
    auto* countY = Part<ui::NumericEntryBox>(countCell, 1);
    auto* resolutionX = Part<ui::NumericEntryBox>(resolutionCell, 0);
    auto* total = Part<ui::TextLabel>(totalCell);
    REQUIRE(size != nullptr && sections != nullptr && countX != nullptr && countY != nullptr &&
            resolutionX != nullptr && total != nullptr);
    CHECK(size->OptionCount() == 6 && size->SelectedIndex() == 3);
    CHECK(sections->OptionCount() == 2 && sections->SelectedIndex() == 0);
    CHECK(countX->Value() == Optional<double>(8.0));
    CHECK(resolutionX->Value() == Optional<double>(505.0));
    CHECK(PanelShowsAs(total->BoundText(), "64"));

    REQUIRE(sections->Select(1, ui::SelectionCause::Pointer));
    CHECK(scene.Sizing().numSubsections == 2 && scene.SettingsUndo() == 1);
    REQUIRE(scene.Update());
    CHECK(resolutionX->Value() == Optional<double>(1009.0));

    // 큰 section은 component 수를 상한으로 자른다. 수 칸의 상한도 바뀐다.
    REQUIRE(TypeNumber(*countX, "60"));
    CHECK(scene.Sizing().componentCountX == 60 && scene.SettingsUndo() == 2);
    REQUIRE(size->Select(5, ui::SelectionCause::Pointer));
    CHECK(scene.Sizing().subsectionSizeQuads == 255 && scene.Sizing().componentCountX == 16);
    REQUIRE(scene.Update());
    CHECK(countX->Value() == Optional<double>(16.0));
    REQUIRE(TypeNumber(*countY, "500"));
    CHECK(scene.Sizing().componentCountY == 16 && scene.SettingsUndo() == 4);

    // 해상도는 넘지 않는 component 수가 된다. 바뀐 것이 없어도 칸은 실제 값을 보인다.
    REQUIRE(TypeNumber(*resolutionX, "1200"));
    CHECK(scene.Sizing().componentCountX == 2 && scene.SettingsUndo() == 5);
    CHECK(resolutionX->Value() == Optional<double>(1021.0));
    REQUIRE(TypeNumber(*resolutionX, "1100"));
    CHECK(scene.SettingsUndo() == 5);
    CHECK(resolutionX->Value() == Optional<double>(1021.0));

    // undo한 값도 칸이 따라온다.
    REQUIRE(scene.Mode()->Settings().History().Undo());
    REQUIRE(scene.Update());
    CHECK(countX->Value() == Optional<double>(16.0));
    CHECK(PanelShowsAs(total->BoundText(), "256"));
}

// 수 칸을 끄는 동안은 undo 하나고, 끌던 칸도 놓으면 실제 값을 보인다.
TEST(TerrainEditorPanel_DragIsOneUndo) {
    AssetEnv env;
    REQUIRE(env.Ready());
    PanelScene scene(env);
    REQUIRE(scene.Start(env, false) && scene.MakePanel() && scene.Update());
    const SharedPtr<ui::Element> cell = scene.MakeCell("OverallResolution");
    auto* entry = Part<ui::NumericEntryBox>(cell, 1);
    REQUIRE(entry != nullptr && entry->Spin() != nullptr);
    TransactionHistory& history = scene.Mode()->Settings().History();

    constexpr int32 DragSteps = 3;
    DragSpin(*entry->Spin(), -DragStep, DragSteps);
    CHECK(!history.IsOpen());
    CHECK(scene.Sizing().componentCountY == 1 && scene.Sizing().componentCountX == 8);
    CHECK(scene.SettingsUndo() == 1);
    CHECK(history.NextUndoTitle() == StringView("Change Terrain Resolution Y"));
    CHECK(entry->Value() == Optional<double>(64.0));

    // 오른쪽으로 끌면 기본 크기보다 커진다.
    DragSpin(*entry->Spin(), DragStep, DragSteps);
    CHECK(scene.Sizing().componentCountY > 8 && scene.SettingsUndo() == 2);

    // 끄는 도중 모드가 끝나도 끌기가 열린 채 남지 않는다.
    (void)entry->Spin()->OnPointerEvent(
        {.type = ui::PointerEventType::Down, .position = {0.0f, 4.0f}});
    (void)entry->Spin()->OnPointerEvent(
        {.type = ui::PointerEventType::Move, .position = {20.0f, 4.0f}});
    CHECK(history.IsOpen());
    REQUIRE(scene.modes.Activate(editor::SelectionModeId));
    CHECK(!scene.panel->IsAttached());
    (void)entry->Spin()->OnPointerEvent(
        {.type = ui::PointerEventType::Up, .position = {60.0f, 4.0f}});
}

TEST(TerrainEditorPanel_ScaleAndResetArrows) {
    AssetEnv env;
    REQUIRE(env.Ready());
    PanelScene scene(env);
    REQUIRE(scene.Start(env, false) && scene.MakePanel() && scene.Update());
    const SharedPtr<ui::Element> cell = scene.MakeCell("Scale");
    auto* box = Part<ui::VectorInputBox>(cell);
    REQUIRE(box != nullptr && box->ComponentCount() == 3);
    const auto type = [&](uint32 axis, StringView text) noexcept {
        ui::EditableText& editor = box->Entry(axis)->TextBox()->Editor();
        editor.OnFocusReceived(PanelTestUser);
        CHECK(editor.SetText(text));
        editor.OnFocusLost(PanelTestUser);
    };
    type(1, "250");
    CHECK(box->Component(0) == Optional<double>(250.0));
    // 0은 1이 된다.
    type(2, "0");
    CHECK(box->Component(2) == Optional<double>(1.0));
    CHECK(scene.SettingsUndo() == 2);
    scene.WithSettings([](const TerrainToolSettings& settings) noexcept {
        CHECK(settings.scale == Vec3d(250.0, 250.0, 1.0));
    });

    // 바뀐 줄에만 되돌리기 화살표가 있고, 되돌리기는 undo 하나다.
    ui::PropertyGridItem item;
    REQUIRE(scene.Rows().Describe(scene.RowKey("NumberOfComponents"), item));
    CHECK(!item.customResetVisible);
    REQUIRE(scene.Rows().Describe(scene.RowKey("Scale"), item));
    CHECK(item.customResetVisible);
    scene.Rows().OnResetToDefault(scene.RowKey("Scale"));
    CHECK(scene.SettingsUndo() == 3);
    REQUIRE(scene.Update());
    CHECK(box->Component(0) == Optional<double>(100.0) &&
          box->Component(2) == Optional<double>(100.0));
}

// 파일 칸은 경로를 정하고 읽은 결과나 까닭을 보인다.
TEST(TerrainEditorPanel_ImportFile) {
    AssetEnv env;
    REQUIRE(env.Ready());
    PanelScene scene(env);
    REQUIRE(scene.Start(env, false) && scene.MakePanel());
    TerrainEditMode& mode = *scene.Mode();
    import_support::ImportTestFolder folder;
    REQUIRE(folder.created && folder.WriteHeights("Peak.r16", 8, PanelHeight));
    mode.SetImporting(true);
    REQUIRE(scene.Update());
    const SharedPtr<ui::Element> fileCell = scene.MakeCell("HeightmapFile");
    const SharedPtr<ui::Element> sizeCell = scene.MakeCell("HeightmapResolution");
    const SharedPtr<ui::Element> actions = scene.MakeCell("Actions");
    auto* box = Part<ui::EditableTextBox>(fileCell);
    auto* sizes = Part<ui::TextComboBox>(sizeCell);
    auto* fit = Part<ui::Button>(actions, 0);
    auto* import = Part<ui::Button>(actions, 1);
    REQUIRE(box != nullptr && sizes != nullptr && fit != nullptr && import != nullptr);
    CHECK(!fit->IsEnabled() && !import->IsEnabled() && !box->HasError());
    CHECK(sizes->OptionCount() == 1 && sizes->OptionAt(0) == "invalid");
    const auto type = [&](StringView text) noexcept {
        box->Editor().OnFocusReceived(PanelTestUser);
        CHECK(box->Editor().SetText(text));
        box->Editor().OnFocusLost(PanelTestUser);
        scene.FinishImport();
        CHECK(scene.Update());
    };

    // 없는 파일은 까닭을 보이고 가져올 수 없다.
    type("Nowhere/Missing.r16");
    CHECK(box->HasError() && !import->IsEnabled());
    String path(TerrainAllocator());
    REQUIRE(path.TryAssign(folder.Path("Peak.r16")));
    type(path.View());
    CHECK(!box->HasError() && box->Editor().GetText() == path.View());
    CHECK(sizes->OptionCount() == 1 && sizes->OptionAt(0) == "8x8");
    CHECK(fit->IsEnabled() && import->IsEnabled());
    CHECK(mode.ImportFolder().ByteCount() > 0);

    // 초점만 잃은 같은 경로는 다시 읽지 않는다.
    const TerrainHeightReading* reading = mode.ImportReading();
    box->Editor().OnFocusReceived(PanelTestUser);
    box->Editor().OnFocusLost(PanelTestUser);
    CHECK(!mode.IsReadingImport() && mode.ImportReading() == reading);

    // 지형보다 큰 파일이면 가운데만 쓴다고 알린다.
    CHECK(ShownNotice(actions) == nullptr);
    TerrainSizing small = scene.Sizing();
    REQUIRE(folder.WriteHeights("Large.r16", 64, PanelHeight));
    type(folder.Path("Large.r16"));
    small.subsectionSizeQuads = 7;
    small.numSubsections = 1;
    small.componentCountX = 1;
    small.componentCountY = 1;
    REQUIRE(mode.Settings().SetSizing(small, "Test") && scene.Update());
    const ui::NoticeBox* cropped = ShownNotice(actions);
    REQUIRE(cropped != nullptr);
    CHECK(cropped->Kind() == ui::NoticeKind::Info && !cropped->Message().IsEmpty());

    // Fit To Data가 파일에 맞추면 알림도 사라진다. 알림이 생겨도 단추는 같은 것이다.
    PressElement(*fit);
    CHECK(scene.Sizing().VertexCountX() == 64);
    REQUIRE(scene.Update());
    CHECK(ShownNotice(actions) == nullptr);
}

// 크기를 끄는 동안 알림이 나타나도 끌기는 이어지고 undo는 하나다.
TEST(TerrainEditorPanel_NoticeKeepsDrag) {
    AssetEnv env;
    REQUIRE(env.Ready());
    PanelScene scene(env);
    REQUIRE(scene.Start(env, false) && scene.MakePanel());
    TerrainEditMode& mode = *scene.Mode();
    import_support::ImportTestFolder folder;
    REQUIRE(folder.created && folder.WriteHeights("Peak.r16", 64, PanelHeight));
    mode.SetImporting(true);
    mode.ChooseImportFile(folder.Path("Peak.r16"), false);
    scene.FinishImport();
    constexpr TerrainSizing Wide{.subsectionSizeQuads = 7,
                                 .numSubsections = 1,
                                 .componentCountX = 20,
                                 .componentCountY = 20};
    REQUIRE(mode.Settings().SetSizing(Wide, "Test") && scene.Update());
    const SharedPtr<ui::Element> actions = scene.MakeCell("Actions");
    const SharedPtr<ui::Element> cell = scene.MakeCell("OverallResolution");
    auto* entry = Part<ui::NumericEntryBox>(cell);
    REQUIRE(entry != nullptr && entry->Spin() != nullptr);
    CHECK(ShownNotice(actions) == nullptr);
    const usize undo = scene.SettingsUndo();

    ui::SpinBox& spin = *entry->Spin();
    (void)spin.OnPointerEvent({.type = ui::PointerEventType::Down, .position = {0.0f, 4.0f}});
    for (float at = -DragStep; at >= -3.0f * DragStep; at -= DragStep) {
        (void)spin.OnPointerEvent({.type = ui::PointerEventType::Move, .position = {at, 4.0f}});
        REQUIRE(scene.Update());
        CHECK(mode.Settings().History().IsOpen());
    }

    CHECK(scene.Sizing().componentCountX == 1 && ShownNotice(actions) != nullptr);
    (void)spin.OnPointerEvent(
        {.type = ui::PointerEventType::Up, .position = {-3.0f * DragStep, 4.0f}});
    CHECK(!mode.Settings().History().IsOpen());
    CHECK(scene.Sizing().componentCountX == 1 && scene.SettingsUndo() == undo + 1);
}

// 읽는 중에는 설정이 아니라 읽고 있는 파일과 견준다. 앞 파일을 다시 치면 그 파일로 돌아간다.
TEST(TerrainEditorPanel_RetypedFileWhileReading) {
    AssetEnv env;
    REQUIRE(env.Ready());
    PanelScene scene(env);
    REQUIRE(scene.Start(env, false) && scene.MakePanel());
    TerrainEditMode& mode = *scene.Mode();
    import_support::ImportTestFolder folder;
    REQUIRE(folder.created && folder.WriteHeights("First.r16", 8, PanelHeight) &&
            folder.WriteHeights("Second.r16", 16, PanelHeight));
    String first(TerrainAllocator());
    REQUIRE(first.TryAssign(folder.Path("First.r16")));
    mode.SetImporting(true);
    mode.ChooseImportFile(first.View(), false);
    scene.FinishImport();
    REQUIRE(scene.Update());
    const SharedPtr<ui::Element> cell = scene.MakeCell("HeightmapFile");
    auto* box = Part<ui::EditableTextBox>(cell);
    REQUIRE(box != nullptr);

    // 결과는 프레임마다 받으므로 아래의 두 확정 사이에 읽기가 끝나지 않는다.
    mode.ChooseImportFile(folder.Path("Second.r16"), false);
    REQUIRE(mode.IsReadingImport());
    box->Editor().OnFocusReceived(PanelTestUser);
    REQUIRE(box->Editor().SetText(first.View()));
    box->Editor().OnFocusLost(PanelTestUser);
    CHECK(mode.IsImportFor(first.View(), false));
    scene.FinishImport();
    REQUIRE(scene.Update());
    scene.WithSettings([&](const TerrainToolSettings& settings) noexcept {
        CHECK(settings.heightmapFile.View() == first.View());
    });
}

// 크기 후보를 고르면 그 크기로 다시 읽고 배치도 맞춘다.
TEST(TerrainEditorPanel_ChoosesImportSize) {
    AssetEnv env;
    REQUIRE(env.Ready());
    PanelScene scene(env);
    REQUIRE(scene.Start(env, false) && scene.MakePanel());
    TerrainEditMode& mode = *scene.Mode();
    TerrainFileFormatRegistry& formats = scene.tools.setup.service.FileFormats();
    auto format = SharedPtr<TwoSizeFormat>::TryMake(env.allocator);
    REQUIRE(format && formats.AddHeight(format.Value()));
    import_support::ImportTestFolder folder;
    REQUIRE(folder.created && folder.Write("Peak.two", 512));
    mode.SetImporting(true);
    mode.ChooseImportFile(folder.Path("Peak.two"), false);
    scene.FinishImport();
    REQUIRE(scene.Update());
    const SharedPtr<ui::Element> cell = scene.MakeCell("HeightmapResolution");
    auto* sizes = Part<ui::TextComboBox>(cell);
    REQUIRE(sizes != nullptr && sizes->OptionCount() == 2);
    CHECK(sizes->SelectedIndex() == 0 && sizes->OptionAt(1) == "8x32");
    const usize undo = scene.SettingsUndo();

    REQUIRE(sizes->Select(1, ui::SelectionCause::Pointer));
    CHECK(mode.IsReadingImport());
    scene.FinishImport();
    REQUIRE(scene.Update());
    REQUIRE(mode.ImportReading() != nullptr && mode.ImportReading()->image.size == PanelTall);
    CHECK(sizes->SelectedIndex() == 1);
    CHECK(scene.Sizing().VertexCountY() >= PanelTall.height);
    CHECK(scene.Sizing().componentCountY > scene.Sizing().componentCountX);
    CHECK(scene.SettingsUndo() == undo + 1);
    formats.RemoveHeight(*format.Value());
}

// 단추가 지형을 만들고, 패널이 Sculpt 도구로 바뀐다. 실패는 알림 줄이 보인다.
TEST(TerrainEditorPanel_Buttons) {
    AssetEnv env;
    REQUIRE(env.Ready());
    PanelScene scene(env);
    REQUIRE(scene.Start(env, false) && scene.MakePanel() && scene.Update());
    TerrainEditMode& mode = *scene.Mode();
    const SharedPtr<ui::Element> actions = scene.MakeCell("Actions");
    REQUIRE(Part<ui::Button>(actions, 0) != nullptr && Part<ui::Button>(actions, 1) != nullptr);
    PressElement(*Part<ui::Button>(actions, 0));
    CHECK(scene.SettingsUndo() == 1);
    CHECK(scene.Sizing().componentCountX > 8);
    constexpr TerrainSizing Small{
        .subsectionSizeQuads = 7, .numSubsections = 1, .componentCountX = 2, .componentCountY = 1};
    REQUIRE(mode.Settings().SetSizing(Small, "Test") && scene.Update());

    {
        // 레벨에 다른 편집이 열려 있으면 만들지 못한다.
        editor::TransactionScope other(scene.tools.setup.History(), "Other");
        PressElement(*Part<ui::Button>(actions, 1));
        const Optional<TerrainEditNotice> notice = mode.NewNotice();
        CHECK(notice && notice->kind == ui::NoticeKind::Error);
    }

    REQUIRE(scene.Update());
    REQUIRE(ShownNotice(actions) != nullptr);
    CHECK(ShownNotice(actions)->Kind() == ui::NoticeKind::Error);
    PressElement(*Part<ui::Button>(actions, 1));
    CHECK(scene.tools.setup.Subsystem().InfoCount() == 1);
    CHECK(mode.Tool() == TerrainToolKind::Sculpt);
    REQUIRE(scene.Update());
    CHECK(scene.CategoryName(0) == "Terrain Editor");
}

// 고른 component 수와 비우기 단추다. 비우기는 레벨의 undo 하나다.
TEST(TerrainEditorPanel_ClearsSelection) {
    AssetEnv env;
    REQUIRE(env.Ready());
    PanelScene scene(env);
    REQUIRE(scene.Start(env) && scene.MakePanel() && scene.Update());
    const SharedPtr<ui::Element> count = scene.MakeCell("SelectedComponents");
    const SharedPtr<ui::Element> clear = scene.MakeCell("ClearSelection");
    auto* label = Part<ui::TextLabel>(count);
    auto* button = Part<ui::Button>(clear);
    REQUIRE(label != nullptr && button != nullptr);
    CHECK(PanelShowsAs(label->BoundText(), "0") && !button->IsEnabled());
    REQUIRE(scene.Press(scene.At(IntVec2(0, 0))));
    scene.Release(scene.At(IntVec2(1, 0)));
    REQUIRE(scene.Update());
    CHECK(PanelShowsAs(label->BoundText(), "2") && button->IsEnabled());

    PressElement(*button);
    CHECK(scene.tools.Selection().ComponentCount() == 0);
    CHECK(scene.tools.setup.History().UndoCount() == 2);
    CHECK(scene.tools.setup.History().NextUndoTitle() == StringView("Clearing Selection"));
    REQUIRE(scene.Update());
    CHECK(PanelShowsAs(label->BoundText(), "0") && !button->IsEnabled());
    REQUIRE(scene.tools.setup.History().Undo());
    REQUIRE(scene.Update());
    CHECK(scene.tools.Selection().ComponentCount() == 2);
    CHECK(PanelShowsAs(label->BoundText(), "2"));
    // 비울 것이 없으면 기록하지 않는다.
    scene.Mode()->ClearComponentSelection();
    scene.Mode()->ClearComponentSelection();
    CHECK(scene.tools.setup.History().UndoCount() == 2);
}

// 지형이 둘 이상이면 대상을 고르는 콤보가 보인다.
TEST(TerrainEditorPanel_TargetCombo) {
    AssetEnv env;
    REQUIRE(env.Ready());
    PanelScene scene(env);
    REQUIRE(scene.Start(env) && scene.MakePanel() && scene.Update());
    ui::TextComboBox& combo = *scene.panel->TargetCombo();
    CHECK(combo.GetVisibility() == ui::Visibility::Collapsed);
    const Guid second = scene.tools.AddTerrain();
    REQUIRE(!(second == Guid{}) && scene.Update());
    CHECK(combo.GetVisibility() == ui::Visibility::Visible);
    REQUIRE(combo.OptionCount() == 2);
    const int32 before = combo.SelectedIndex();
    REQUIRE(before == 0 || before == 1);
    const Guid first = scene.Mode()->TerrainGuid();
    REQUIRE(combo.Select(1 - before, ui::SelectionCause::Pointer));
    CHECK(!(scene.Mode()->TerrainGuid() == first));
    REQUIRE(scene.Update());
    CHECK(combo.SelectedIndex() == 1 - before);

    // New에서는 대상이 없다.
    REQUIRE(scene.Mode()->SetTool(TerrainToolKind::New) && scene.Update());
    CHECK(combo.GetVisibility() == ui::Visibility::Collapsed);
}

// 편집할 수 없는 까닭이 맨 위에 보이고 설정이 꺼진다.
TEST(TerrainEditorPanel_ShowsBlock) {
    AssetEnv env;
    REQUIRE(env.Ready());
    PanelScene scene(env);
    REQUIRE(scene.Start(env) && scene.MakePanel() && scene.Update());
    ui::NoticeBox& notice = *scene.panel->BlockNotice();
    CHECK(notice.GetVisibility() == ui::Visibility::Collapsed);
    CHECK(scene.panel->Inspector()->IsEnabled());
    scene.block = EditorModeBlock::Tryout;
    scene.modes.RequestUpdate();
    REQUIRE(scene.Update());
    CHECK(notice.GetVisibility() == ui::Visibility::Visible && !notice.Message().IsEmpty());
    CHECK(!scene.panel->Inspector()->IsEnabled());
    scene.block = EditorModeBlock::None;
    scene.modes.RequestUpdate();
    REQUIRE(scene.Update());
    CHECK(notice.GetVisibility() == ui::Visibility::Collapsed);
    CHECK(scene.panel->Inspector()->IsEnabled());
}

// 모드가 끝나면 패널이 문서를 놓고, 남은 칸을 눌러도 아무 일도 없다. 다시 켜면 새 패널을 만든다.
TEST(TerrainEditorPanel_OutlivesMode) {
    AssetEnv env;
    REQUIRE(env.Ready());
    PanelScene scene(env);
    REQUIRE(scene.Start(env, false) && scene.MakePanel() && scene.Update());
    const SharedPtr<ui::Element> actions = scene.MakeCell("Actions");
    const SharedPtr<ui::Element> size = scene.MakeCell("SectionSize");
    REQUIRE(Part<ui::Button>(actions, 1) != nullptr && Part<ui::TextComboBox>(size) != nullptr);
    scene.modes.RequestUpdate();
    REQUIRE(scene.modes.Activate(editor::SelectionModeId));
    CHECK(!scene.panel->IsAttached() && !scene.panel->IsEnabled());
    CHECK(scene.panel->Inspector()->TargetCount() == 0);
    scene.panel->FlushPending();
    PressElement(*Part<ui::Button>(actions, 1));
    (void)Part<ui::TextComboBox>(size)->Select(0, ui::SelectionCause::Pointer);
    CHECK(scene.tools.setup.Subsystem().InfoCount() == 0);

    const SharedPtr<TerrainEditorPanel> old = scene.panel;
    REQUIRE(scene.modes.Activate(TerrainEditMode::Id));
    REQUIRE(scene.MakePanel() && scene.Update());
    CHECK(scene.panel->IsAttached() && !old->IsAttached());
    CHECK(scene.RowKey("SectionSize") != 0);
}

// 고른 파일이 타일 가운데 하나면 타일 전체를 쓸지 묻는다.
TEST(TerrainEditorPanel_AsksForTiles) {
    AssetEnv env;
    REQUIRE(env.Ready());
    PanelScene scene(env);
    REQUIRE(scene.Start(env, false) && scene.MakePanel() && scene.Update());
    TerrainFileDialog& dialog = *scene.panel->FileDialog();
    import_support::ImportTestFolder folder;
    REQUIRE(folder.created && folder.WriteHeights("Alps_x0_y0.r16", 8, PanelHeight) &&
            folder.WriteHeights("Alps_x1_y0.r16", 8, PanelHeight) &&
            folder.WriteHeights("Peak.r16", 8, PanelHeight));
    Array<String> picked(env.allocator);
    dialog.SetOnPicked(
        TerrainFileDialog::PickedCallback::CreateLambda([&picked](StringView path) noexcept {
            String copy(TerrainAllocator());
            CHECK(copy.TryAssign(path) && picked.TryPushBack(Move(copy)));
        }));
    int32 asks = 0;
    ui::AppReturnType answer = ui::AppReturnType::Yes;
    dialog.SetOnAsk(TerrainFileDialog::AskCallback::CreateLambda(
        [&](Text message, TerrainFileDialog::AnswerCallback reply) noexcept {
            CHECK(PanelShowsAs(message, "Use 'Alps_x<x>_y<y>.r16' Tiled Image?"));
            ++asks;
            reply.Execute(answer);
            return Result<void>::Success();
        }));

    dialog.TakeFile(folder.Path("Peak.r16"));
    CHECK(asks == 0 && picked.Size() == 1);
    dialog.TakeFile(folder.Path("Alps_x1_y0.r16"));
    CHECK(asks == 1);
    REQUIRE(picked.Size() == 2);
    CHECK(picked[1].View().EndsWith("Alps_x<x>_y<y>.r16"));
    answer = ui::AppReturnType::No;
    dialog.TakeFile(folder.Path("Alps_x1_y0.r16"));
    REQUIRE(picked.Size() == 3);
    CHECK(picked[2].View().EndsWith("Alps_x1_y0.r16"));
    answer = ui::AppReturnType::Cancel;
    dialog.TakeFile(folder.Path("Alps_x1_y0.r16"));
    CHECK(asks == 3 && picked.Size() == 3);

    // 창에 붙지 않은 패널은 파일 창을 열 수 없다고 알린다.
    CHECK(dialog.Open({}).Error() == ErrorCode::Unsupported);
}

} // namespace rocks::test::terrain_editor::editor_panel_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
