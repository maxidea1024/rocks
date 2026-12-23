// Copy/Paste 상자의 높이 파일 시험이다(Docs/Design/Terrain 8.9.8절 TN7g4 — 에디터 데이터 빌드):
// 상자는 그대로 두고 파일을 맞추기, 붙이기, 왕복, 읽는 동안의 다른 일, 막는 까닭, 패널의 묶음.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <Core/Text/StringView.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorBackend/Transactions/TransactionScope.h>
#include <EditorViewport/Modes/EditorModeCall.h>
#include <TerrainTools/Region/TerrainRegionClip.h>
#include <TerrainTools/Region/TerrainRegionText.h>
#include <TestSupport/Test.h>
#include <ToolElements/Controls/NoticeBox.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Controls/EditableText.h>
#include <UiFramework/Controls/EditableTextBox.h>

#include "../Private/Mode/TerrainEditText.h"
#include "../Private/Panel/TerrainHeightFileDialog.h"
#include "../Private/Tools/TerrainRegionToolState.h"
#include "TerrainTransferTestSupport.h"

namespace rocks::test::terrain_editor::region_file_tests_file {

using namespace transfer_support;

namespace {

// 시험 지형의 정점 간격이다(cm). Z scale도 같다.
constexpr double RegionFileSpacing = 100.0;
// 로컬 높이 1의 높이맵 값이다.
constexpr double RegionFileHeightSteps = 128.0;
// 처음 상자(정점 7–14 × 4–11)의 안쪽 정점이다.
constexpr IntVec2 RegionFileVertex(10, 7);
constexpr uint16 RegionFileTop = 65535;
constexpr int32 RegionFileDragFrames = 4;

struct RegionFileScene : TransferScene {
    using TransferScene::TransferScene;

    bool StartRegion(AssetEnv& env) noexcept {
        return folder.created && Start(env) && Settle() &&
               Mode()->SetTool(TerrainToolKind::CopyPaste) && Settle();
    }

    TerrainRegionToolState State() noexcept {
        const Optional<TerrainRegionToolState> state =
            TerrainRegionToolState::Read(Mode()->Settings());
        CHECK(state && state->isPlaced);
        return state ? *state : TerrainRegionToolState{};
    }

    // 정한 파일을 읽어 끝까지 기다린다.
    void ImportRegion(StringView name) noexcept {
        Mode()->ChooseRegionFile(folder.Path(name));
        Mode()->ImportRegionFile();
        FinishImport();
    }

    void ExportRegion(StringView name) noexcept {
        Mode()->ExportRegionFile(folder.Path(name));
        FinishImport();
    }

    // 클립보드에 든 복사본이다.
    static SharedPtr<const TerrainRegionClip> Clip() noexcept {
        auto clip = TerrainRegionText::Read(ModeTestClipboard().View());
        return clip ? Move(clip.Value()) : SharedPtr<const TerrainRegionClip>();
    }

    bool ShowsRegion(ui::NoticeKind kind, const Text& expected) noexcept {
        const Optional<TerrainEditNotice> notice = Mode()->RegionFileNotice();
        return notice && notice->kind == kind && IsSameText(notice->message, expected);
    }

    bool Paste() noexcept {
        {
            EditorModeCall call(modes);
            call.Mode()->RunEditCommand(editor::EditorModeEdit::Paste, *host);
        }

        return Settle();
    }

    int32 Height(IntVec2 vertex) noexcept {
        const TerrainHeightImage layer = Layer();
        return layer.heights[static_cast<usize>(vertex.y * layer.size.width + vertex.x)];
    }

    bool HasNoLogs() noexcept {
        return tools.setup.EditorErrors() == 0 && tools.setup.EditorWarnings() == 0;
    }
};

} // namespace

// 상자의 자리, 회전, 크기는 그대로고 파일이 거기에 맞는다. 값 0과 65535는 상자의 바닥과 천장이다.
TEST(TerrainRegionFile_FitsBox) {
    AssetEnv env;
    REQUIRE(env.Ready());
    RegionFileScene scene(env);
    REQUIRE(scene.StartRegion(env));
    TerrainEditMode& mode = *scene.Mode();
    REQUIRE(scene.WriteImage("Peak.png", TransferScene::Pattern(TransferTestExtent)));
    CHECK(!mode.CanImportRegionFile() && !mode.CanExportRegionFile());

    // 뒤집은 상자는 복사본에서 양수 크기다.
    TerrainRegionBox box = scene.State().box;
    box.size.x = -box.size.x;
    REQUIRE(mode.Settings().SetRegionBox(box, "Test"));
    // 앞 복사본에 맞춘 높이다.
    TerrainRegionHeightFit fit;
    fit.base = 0.25;
    fit.scale = 2.0;
    REQUIRE(mode.Settings().SetRegionHeights(fit, "Test"));
    const usize level = scene.Level().UndoCount();
    const usize undo = scene.Settings().UndoCount();

    mode.ChooseRegionFile(scene.folder.Path("Peak.png"));
    CHECK(scene.Settings().UndoCount() == undo + 1);
    CHECK(scene.Settings().NextUndoTitle() == StringView("Change Gizmo Heightmap File"));
    CHECK(mode.ImportFolder().ByteCount() > 0);
    REQUIRE(mode.CanImportRegionFile());
    mode.ImportRegionFile();
    CHECK(mode.NeedsTick() && !mode.CanImportRegionFile());
    CHECK(scene.ShowsRegion(ui::NoticeKind::Info, TerrainReadingText()));
    scene.FinishImport();
    CHECK(scene.ShowsRegion(ui::NoticeKind::Info, TerrainImportedText("Peak.png")));

    REQUIRE(mode.HasCopiedRegion());
    CHECK(scene.State().box == box);
    CHECK(scene.State().heights.base == 0.0 && scene.State().heights.scale == 1.0);
    CHECK(scene.Settings().UndoCount() == undo + 1 && scene.Level().UndoCount() == level);
    const SharedPtr<const TerrainRegionClip> clip = RegionFileScene::Clip();
    REQUIRE(clip);
    CHECK(clip->samples == IntVec2(TransferTestExtent.width, TransferTestExtent.height));
    CHECK(clip->size == Vec3d(-box.size.x, box.size.y, box.size.z));

    REQUIRE(scene.WriteImage("Low.png", TransferScene::Flat(TransferTestSmall, 0)));
    REQUIRE(scene.WriteImage("High.png", TransferScene::Flat(TransferTestSmall, RegionFileTop)));
    scene.ImportRegion("Low.png");
    REQUIRE(scene.Paste());
    const int32 low = scene.Height(RegionFileVertex);
    scene.ImportRegion("High.png");
    REQUIRE(scene.Paste());
    const int32 high = scene.Height(RegionFileVertex);
    const double expected = box.size.z / RegionFileSpacing * RegionFileHeightSteps;
    CHECK(math::Abs(static_cast<double>(high - low) - expected) <= 1.0);
    CHECK(scene.Level().UndoCount() == level + 2);
    CHECK(scene.HasNoLogs());
}

// 읽어들인 파일을 다시 쓰면 같은 값이다. 확장자가 없으면 .png다.
TEST(TerrainRegionFile_RoundTrip) {
    AssetEnv env;
    REQUIRE(env.Ready());
    RegionFileScene scene(env);
    REQUIRE(scene.StartRegion(env));
    TerrainEditMode& mode = *scene.Mode();
    const TerrainHeightImage pattern = TransferScene::Pattern(TransferTestExtent);
    REQUIRE(scene.WriteImage("Peak.png", pattern));

    // 복사본이 없으면 쓰지 않는다.
    scene.ExportRegion("Nothing.png");
    TerrainHeightImage written;
    CHECK(!scene.ReadImage("Nothing.png", written) && !mode.RegionFileNotice());

    scene.ImportRegion("Peak.png");
    REQUIRE(mode.CanExportRegionFile());
    mode.ExportRegionFile(scene.folder.Path("Out"));
    CHECK(scene.ShowsRegion(ui::NoticeKind::Info, TerrainExportingText("Out.png")));
    CHECK(mode.NeedsTick() && !mode.CanExportRegionFile() && !mode.CanImportRegionFile());
    scene.FinishImport();
    CHECK(scene.ShowsRegion(ui::NoticeKind::Info, TerrainExportedText("Out.png")));
    REQUIRE(scene.ReadImage("Out.png", written));
    CHECK(TransferScene::IsSame(written, pattern));

    scene.ExportRegion("Out.txt");
    CHECK(scene.ShowsRegion(ui::NoticeKind::Warning, TerrainExportFormatText()));
    CHECK(scene.HasNoLogs());

    // 모드를 끝내면 쓰던 파일을 다 쓴다.
    mode.ExportRegionFile(scene.folder.Path("Last.png"));
    REQUIRE(scene.modes.Activate(editor::SelectionModeId));
    REQUIRE(scene.ReadImage("Last.png", written));
    CHECK(TransferScene::IsSame(written, pattern));
}

// 읽는 동안 새로 복사한 것이 이긴다. 도구를 바꾸면 읽던 것을 버린다.
TEST(TerrainRegionFile_LaterCopyWins) {
    AssetEnv env;
    REQUIRE(env.Ready());
    RegionFileScene scene(env);
    REQUIRE(scene.StartRegion(env));
    TerrainEditMode& mode = *scene.Mode();
    REQUIRE(scene.WriteImage("Peak.png", TransferScene::Pattern(TransferTestExtent)));
    mode.ChooseRegionFile(scene.folder.Path("Peak.png"));
    mode.ImportRegionFile();
    mode.CopyRegion(false);
    REQUIRE(mode.HasCopiedRegion() && !mode.RegionFileNotice());
    scene.FinishImport();
    SharedPtr<const TerrainRegionClip> clip = RegionFileScene::Clip();
    REQUIRE(clip);
    // 상자의 샘플 수다. 파일의 것은 22 × 15다.
    CHECK(clip->samples == IntVec2(TransferTestSmall.width, TransferTestSmall.height));

    mode.ClearCopiedRegion();
    REQUIRE(!mode.HasCopiedRegion());
    mode.ImportRegionFile();
    REQUIRE(mode.SetTool(TerrainToolKind::Smooth));
    scene.FinishImport();
    CHECK(!mode.HasCopiedRegion() && !mode.RegionFileNotice());
    CHECK(!mode.CanImportRegionFile());

    // 끝난 결과의 알림은 새 복사본의 것이 아니다.
    REQUIRE(mode.SetTool(TerrainToolKind::CopyPaste));
    mode.ImportRegionFile();
    scene.FinishImport();
    REQUIRE(mode.HasCopiedRegion() && mode.RegionFileNotice());
    mode.CopyRegion(false);
    CHECK(!mode.RegionFileNotice());
    CHECK(scene.HasNoLogs());
}

// 도구 설정을 끄는 동안은 상자를 바꾸지 않는다. 편집할 수 없게 되면 넣지 않고 알린다.
TEST(TerrainRegionFile_WaitsForDrag) {
    AssetEnv env;
    REQUIRE(env.Ready());
    RegionFileScene scene(env);
    REQUIRE(scene.StartRegion(env));
    TerrainEditMode& mode = *scene.Mode();
    REQUIRE(scene.WriteImage("Peak.png", TransferScene::Pattern(TransferTestExtent)));
    mode.ChooseRegionFile(scene.folder.Path("Peak.png"));
    mode.ImportRegionFile();
    {
        editor::TransactionScope drag(scene.Settings(), "Drag");
        for (int32 frame = 0; frame < RegionFileDragFrames; ++frame) {
            EditorModeCall call(scene.modes);
            call.Mode()->Tick(*scene.view, 0.0);
        }

        CHECK(!mode.HasCopiedRegion() && mode.NeedsTick());
        CHECK(!mode.CanImportRegionFile());
        CHECK(drag.Cancel());
    }

    scene.FinishImport();
    CHECK(mode.HasCopiedRegion() && scene.HasNoLogs());

    mode.ClearCopiedRegion();
    mode.ImportRegionFile();
    scene.block = EditorModeBlock::Tryout;
    scene.FinishImport();
    CHECK(!mode.HasCopiedRegion());
    CHECK(scene.ShowsRegion(ui::NoticeKind::Error, TerrainImportFailedText()));
    CHECK(scene.tools.setup.EditorWarnings() == 1);
    CHECK(!mode.CanImportRegionFile() && !mode.CanExportRegionFile());
}

// 읽지 못한 파일은 가진 복사본을 지키고 까닭을 보인다.
TEST(TerrainRegionFile_KeepsClipOnError) {
    AssetEnv env;
    REQUIRE(env.Ready());
    RegionFileScene scene(env);
    REQUIRE(scene.StartRegion(env));
    TerrainEditMode& mode = *scene.Mode();
    mode.CopyRegion(false);
    REQUIRE(mode.HasCopiedRegion());
    const SharedPtr<const TerrainRegionClip> before = RegionFileScene::Clip();
    REQUIRE(before);
    for (const StringView name : {StringView("Missing.png"), StringView("Notes.txt")}) {
        scene.ImportRegion(name);
        const Optional<TerrainEditNotice> notice = mode.RegionFileNotice();
        REQUIRE(notice);
        CHECK(notice->kind == ui::NoticeKind::Error && !notice->message.IsEmpty());
        CHECK(mode.HasCopiedRegion() && mode.CanImportRegionFile());
    }

    const SharedPtr<const TerrainRegionClip> after = RegionFileScene::Clip();
    REQUIRE(after);
    CHECK(after->id == before->id);
}

// 패널의 묶음은 모드와 같은 일을 한다.
TEST(TerrainRegionFile_PanelCells) {
    AssetEnv env;
    REQUIRE(env.Ready());
    RegionFileScene scene(env);
    REQUIRE(scene.StartRegion(env) && scene.MakePanel() && scene.Update());
    TerrainEditMode& mode = *scene.Mode();
    const TerrainHeightImage pattern = TransferScene::Pattern(TransferTestExtent);
    REQUIRE(scene.WriteImage("Peak.png", pattern));

    const uint64 group = scene.RowKey("RegionFiles");
    REQUIRE(group != 0 && scene.Rows().ChildCount(group) == 2);
    CHECK(scene.IsRow(scene.Rows().ChildKey(group, 0), "RegionFile"));
    CHECK(scene.IsRow(scene.Rows().ChildKey(group, 1), "RegionFileActions"));
    const SharedPtr<ui::Element> fileCell = scene.MakeCell("RegionFile");
    const SharedPtr<ui::Element> actionCell = scene.MakeCell("RegionFileActions");
    auto* box = Part<ui::EditableTextBox>(fileCell);
    auto* import = Part<ui::Button>(actionCell, 0);
    auto* save = Part<ui::Button>(actionCell, 1);
    auto* notice = Part<ui::NoticeBox>(actionCell);
    REQUIRE(box != nullptr && import != nullptr && save != nullptr && notice != nullptr);
    CHECK(!import->IsEnabled() && !save->IsEnabled());
    CHECK(notice->GetVisibility() == ui::Visibility::Collapsed);

    box->Editor().OnFocusReceived(PanelTestUser);
    REQUIRE(box->Editor().SetText(scene.folder.Path("Peak.png")));
    box->Editor().OnFocusLost(PanelTestUser);
    REQUIRE(scene.Update());
    CHECK(scene.SettingsUndo() == 1 && import->IsEnabled() && !save->IsEnabled());
    PressElement(*import);
    scene.FinishImport();
    REQUIRE(scene.Update());
    CHECK(mode.HasCopiedRegion() && save->IsEnabled());
    CHECK(notice->GetVisibility() == ui::Visibility::Visible);
    CHECK(notice->Kind() == ui::NoticeKind::Info);
    CHECK(notice->Message() == "Imported the heights from Peak.png.");

    // 창에 붙지 않은 패널은 저장 창을 열지 못한다. 쓰기는 창이 고른 뒤에 한다.
    PressElement(*save);
    CHECK(!mode.NeedsTick());
    CHECK(scene.panel->RegionFileDialog()->Save({}, "Out.png").Error() == ErrorCode::Unsupported);

    // undo는 칸의 글도 되돌린다.
    REQUIRE(scene.Settings().Undo() && scene.Update());
    CHECK(box->Editor().GetText().IsEmpty() && !import->IsEnabled());
}

} // namespace rocks::test::terrain_editor::region_file_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
