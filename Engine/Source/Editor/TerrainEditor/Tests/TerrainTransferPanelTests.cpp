// Import/Export 도구의 패널 시험이다(Docs/Design/Terrain 8.9.8절 TN7g3 — 에디터 데이터 빌드):
// 방식마다 보이는 줄, 내보낼 파일 칸, 단추와 알림, 저장 창.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Core/Memory/SharedPtr.h>
#include <Core/Text/StringView.h>
#include <TestSupport/Test.h>
#include <ToolElements/Controls/NoticeBox.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Controls/EditableText.h>
#include <UiFramework/Controls/EditableTextBox.h>
#include <UiFramework/Controls/SegmentedControl.h>

#include "../Private/Mode/TerrainEditText.h"
#include "../Private/Panel/TerrainFileDialog.h"
#include "TerrainTransferTestSupport.h"

namespace rocks::test::terrain_editor::transfer_panel_tests_file {

using namespace transfer_support;

TEST(TerrainTransferPanel_RowsFollowDirection) {
    AssetEnv env;
    REQUIRE(env.Ready());
    TransferScene scene(env);
    REQUIRE(scene.StartTransfer(env) && scene.MakePanel() && scene.Update());
    TerrainEditMode& mode = *scene.Mode();
    CHECK(scene.CategoryName(0) == "Import / Export");
    // 칠 layer가 없는 지형에도 구멍의 줄이 있다.
    CHECK(scene.HasRows({{"TransferMode", "HeightmapFile", "importTransform", "importPosition",
                          "HeightmapResolution", "LayerFiles", "LayerFile0", "TransferAction"}}));

    // 전환 단추는 모드의 상태만 바꾼다.
    const SharedPtr<ui::Element> source = scene.MakeCell("TransferMode");
    auto* control = Part<ui::SegmentedControl>(source);
    REQUIRE(control != nullptr && control->SegmentCount() == 2);
    PressElement(*control->Segment(1));
    CHECK(mode.IsExporting() && scene.SettingsUndo() == 0);
    REQUIRE(scene.Update());
    CHECK(scene.HasRows({{"TransferMode", "HeightmapExportFile", "exportEditLayer", "LayerFiles",
                          "LayerFile0", "TransferAction"}}));
    PressElement(*control->Segment(0));
    REQUIRE(!mode.IsExporting() && scene.Update());

    // 세로 뒤집기는 타일 파일에서만 보인다.
    mode.ChooseImportFile("Missing_x<x>_y<y>.png", false);
    scene.FinishImport();
    REQUIRE(scene.Update());
    CHECK(scene.RowKey("flipYAxis") != 0);
}

// 나누는 줄은 region이 있는 지형에서만 보이고, 세로 뒤집기는 나눌 때만 보인다.
TEST(TerrainTransferPanel_RegionRows) {
    AssetEnv env;
    REQUIRE(env.Ready());
    TransferScene scene(env);
    REQUIRE(scene.StartTransfer(env) && scene.MakePanel());
    scene.Mode()->SetExporting(true);
    REQUIRE(scene.Update());
    CHECK(scene.RowKey("exportSingleFile") == 0 && scene.RowKey("flipYAxis") == 0);
    REQUIRE(scene.Divide(2) && scene.Update());
    CHECK(scene.HasRows({{"TransferMode", "HeightmapExportFile", "flipYAxis", "exportSingleFile",
                          "exportEditLayer", "LayerFiles", "LayerFile0", "TransferAction"}}));
    REQUIRE(scene.SetFlag(TransferTestSingleField, true) && scene.Update());
    CHECK(scene.RowKey("exportSingleFile") != 0 && scene.RowKey("flipYAxis") == 0);
    scene.Mode()->SetExporting(false);
    REQUIRE(scene.Update());
    CHECK(scene.RowKey("exportSingleFile") == 0);
}

TEST(TerrainTransferPanel_ImportButton) {
    AssetEnv env;
    REQUIRE(env.Ready());
    TransferScene scene(env);
    REQUIRE(scene.StartTransfer(env) && scene.MakePanel() && scene.Update());
    const SharedPtr<ui::Element> cell = scene.MakeCell("TransferAction");
    auto* button = Part<ui::Button>(cell);
    auto* notice = Part<ui::NoticeBox>(cell);
    REQUIRE(button != nullptr && notice != nullptr);
    CHECK(!button->IsEnabled() && notice->GetVisibility() == ui::Visibility::Collapsed);

    const TerrainHeightImage pattern = TransferScene::Pattern(TransferTestExtent);
    REQUIRE(scene.WriteImage("Peak.png", pattern) && scene.Choose("Peak.png") && scene.Update());
    CHECK(button->IsEnabled());
    const usize undo = scene.Level().UndoCount();
    PressElement(*button);
    REQUIRE(scene.Update());
    CHECK(scene.Level().UndoCount() == undo + 1);
    CHECK(TransferScene::IsSame(scene.Layer(), pattern));
    CHECK(notice->GetVisibility() == ui::Visibility::Visible);
    CHECK(notice->Kind() == ui::NoticeKind::Info);
    CHECK(notice->Message() == "Imported Peak.png.");

    // 지형 밖에 놓으면 단추가 꺼지고 까닭이 보인다.
    REQUIRE(scene.SetTransform(TerrainImportTransform::Original));
    REQUIRE(scene.SetPosition(IntVec2(TransferTestExtent.width, 0)) && scene.Update());
    CHECK(!button->IsEnabled() && notice->Kind() == ui::NoticeKind::Warning);
}

TEST(TerrainTransferPanel_ExportFile) {
    AssetEnv env;
    REQUIRE(env.Ready());
    TransferScene scene(env);
    REQUIRE(scene.StartTransfer(env) && scene.MakePanel());
    TerrainEditMode& mode = *scene.Mode();
    mode.SetExporting(true);
    REQUIRE(scene.Update());
    const SharedPtr<ui::Element> fileCell = scene.MakeCell("HeightmapExportFile");
    const SharedPtr<ui::Element> actionCell = scene.MakeCell("TransferAction");
    auto* box = Part<ui::EditableTextBox>(fileCell);
    auto* button = Part<ui::Button>(actionCell);
    REQUIRE(box != nullptr && button != nullptr);
    CHECK(!button->IsEnabled() && box->Editor().GetText().IsEmpty());

    // 친 이름에 확장자가 붙어 보인다.
    box->Editor().OnFocusReceived(PanelTestUser);
    REQUIRE(box->Editor().SetText(scene.folder.Path("Out")));
    box->Editor().OnFocusLost(PanelTestUser);
    REQUIRE(scene.Update());
    CHECK(box->Editor().GetText() == scene.folder.Path("Out.png"));
    CHECK(scene.SettingsUndo() == 1 && button->IsEnabled());

    PressElement(*button);
    scene.FinishImport();
    REQUIRE(scene.Update());
    TerrainHeightImage written;
    REQUIRE(scene.ReadImage("Out.png", written));
    CHECK(TransferScene::IsSame(written, scene.Layer()) && button->IsEnabled());

    // undo는 칸의 글도 되돌린다.
    REQUIRE(scene.Settings().Undo() && scene.Update());
    CHECK(box->Editor().GetText().IsEmpty() && !button->IsEnabled());

    // 창에 붙지 않은 패널은 저장 창을 열 수 없다고 알린다.
    CHECK(scene.panel->FileDialog()->Save({}, "Out.png").Error() == ErrorCode::Unsupported);
}

} // namespace rocks::test::terrain_editor::transfer_panel_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
