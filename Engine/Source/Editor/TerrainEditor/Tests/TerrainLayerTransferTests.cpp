// Import/Export 도구에서 칠 layer마다의 weight 파일을 주고받는
// 시험이다(Docs/Design/Terrain 8.10.6절 TN8e2 — 에디터 데이터 빌드): 높이와 함께, 칠만, 크기와 빠진
// 파일, 읽는 동안 바뀐 것, 내보내기.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Core/Memory/SharedPtr.h>
#include <Core/Text/StringView.h>
#include <Localization/Text.h>
#include <TerrainTools/Files/TerrainFileFormatRegistry.h>
#include <TerrainTools/Files/TerrainSampleImage.h>
#include <TestSupport/Test.h>
#include <TestSupport/TestGate.h>

#include "../Private/Mode/TerrainEditText.h"
#include "TerrainGatedWeightFormat.h"
#include "TerrainLayerTransferTestSupport.h"

namespace rocks::test::terrain_editor::layer_transfer_tests_file {

using namespace layer_transfer_support;

// 체크한 높이와 칠을 한 번에 넣는다. undo 하나다.
TEST(TerrainLayerTransfer_ImportsTogether) {
    AssetEnv env;
    REQUIRE(env.Ready());
    LayerTransferScene scene(env);
    REQUIRE(scene.StartLayerTransfer(env));
    TerrainEditMode& mode = *scene.Mode();
    const TerrainHeightImage heights = LayerTransferScene::Pattern(TransferTestExtent);
    const TerrainWeightImage grass = LayerTransferScene::Weights(TransferTestExtent, 3);
    const TerrainWeightImage rock = LayerTransferScene::Weights(TransferTestExtent, 90);
    REQUIRE(scene.WriteImage("Peak.png", heights) && scene.WriteWeights("Grass.png", grass) &&
            scene.WriteWeights("Rock.r8", rock));
    const TerrainHeightImage beforeHeights = scene.Layer();
    const TerrainWeightImage beforeGrass = scene.LayerWeights(OpsGrass);
    const TerrainWeightImage beforeRock = scene.LayerWeights(OpsRock);
    REQUIRE(!LayerTransferScene::IsSameWeights(beforeGrass, grass) &&
            !LayerTransferScene::IsSameWeights(beforeRock, rock));

    REQUIRE(scene.Choose("Peak.png"));
    scene.ChooseLayer("Grass", "Grass.png");
    scene.ChooseLayer("Rock", "Rock.r8");
    REQUIRE(mode.CanImportFiles());
    CHECK(!mode.TransferNotice() && mode.LayerFileError(scene.PaintName("Grass")).IsEmpty());
    const usize undo = scene.Level().UndoCount();
    scene.Import();
    CHECK(scene.question.count == 0 && scene.blocks.IsEmpty());
    CHECK(LayerTransferScene::IsSame(scene.Layer(), heights));
    CHECK(LayerTransferScene::IsSameWeights(scene.LayerWeights(OpsGrass), grass));
    CHECK(LayerTransferScene::IsSameWeights(scene.LayerWeights(OpsRock), rock));
    CHECK(scene.Level().UndoCount() == undo + 1);
    CHECK(scene.Level().NextUndoTitle() == StringView("Importing Terrain Heightmap and Layers"));
    CHECK(scene.ShowsNotice(ui::NoticeKind::Info, TerrainImportedText("Peak.png", 3)));

    // 같은 값을 다시 넣으면 undo가 없다.
    scene.Import();
    CHECK(scene.Level().UndoCount() == undo + 1);
    CHECK(scene.ShowsNotice(ui::NoticeKind::Info, TerrainImportUnchangedText(3)));

    REQUIRE(scene.Level().Undo() && scene.Settle());
    CHECK(LayerTransferScene::IsSame(scene.Layer(), beforeHeights));
    CHECK(LayerTransferScene::IsSameWeights(scene.LayerWeights(OpsGrass), beforeGrass));
    CHECK(LayerTransferScene::IsSameWeights(scene.LayerWeights(OpsRock), beforeRock));
    REQUIRE(scene.Level().Redo() && scene.Settle());
    CHECK(LayerTransferScene::IsSameWeights(scene.LayerWeights(OpsRock), rock));
}

// 높이의 체크를 끄면 칠만 넣고, 체크하지 않은 layer는 그대로다.
TEST(TerrainLayerTransfer_ImportsLayersAlone) {
    AssetEnv env;
    REQUIRE(env.Ready());
    LayerTransferScene scene(env);
    REQUIRE(scene.StartLayerTransfer(env));
    TerrainEditMode& mode = *scene.Mode();
    const TerrainWeightImage grass = LayerTransferScene::Weights(TransferTestExtent, 3);
    const TerrainWeightImage hole = LayerTransferScene::Weights(TransferTestExtent, 128);
    REQUIRE(scene.WriteWeights("Grass.png", grass) && scene.WriteWeights("Hole.png", hole));
    const TerrainHeightImage heights = scene.Layer();
    const TerrainWeightImage rock = scene.LayerWeights(OpsRock);

    mode.SetUsesHeightmapFile(false);
    CHECK(!mode.CanImportFiles() && !mode.TransferNotice());
    scene.ChooseLayer("Grass", "Grass.png");
    REQUIRE(mode.CanImportFiles());
    scene.Import();
    CHECK(LayerTransferScene::IsSameWeights(scene.LayerWeights(OpsGrass), grass));
    CHECK(LayerTransferScene::IsSameWeights(scene.LayerWeights(OpsRock), rock));
    CHECK(LayerTransferScene::IsSame(scene.Layer(), heights));
    CHECK(scene.Level().NextUndoTitle() == StringView("Importing Terrain Layers"));
    CHECK(scene.ShowsNotice(ui::NoticeKind::Info, TerrainImportedText("Grass.png")));

    // 구멍도 같은 길이다.
    mode.SetLayerFileSelected("Grass", false);
    scene.ChooseLayer("Hole", "Hole.png");
    REQUIRE(mode.CanImportFiles());
    scene.Import();
    CHECK(LayerTransferScene::IsSameWeights(scene.LayerWeights(EngineTerrainHoleLayerId), hole));
    CHECK(LayerTransferScene::IsSameWeights(scene.LayerWeights(OpsGrass), grass));

    // layer info가 없는 칠 layer는 체크했어도 들지 않는다.
    mode.SetLayerFileSelected("Hole", false);
    scene.ChooseLayer("Bare", "Grass.png");
    CHECK(!mode.CanImportFiles());
}

// 함께 넣는 파일의 크기는 같아야 한다. 칠만 넣을 때 지형과 다른 크기는 한 번 묻는다.
TEST(TerrainLayerTransfer_ChecksSizes) {
    AssetEnv env;
    REQUIRE(env.Ready());
    LayerTransferScene scene(env);
    REQUIRE(scene.StartLayerTransfer(env));
    TerrainEditMode& mode = *scene.Mode();
    const Name grass = scene.PaintName("Grass");
    TerrainWeightImage flat = LayerTransferScene::Weights(TransferTestSmall, 0);
    for (uint8& value : flat.values) {
        value = LayerTestWeight;
    }

    REQUIRE(scene.WriteImage("Peak.png", LayerTransferScene::Pattern(TransferTestExtent)) &&
            scene.WriteWeights("Small.png", flat) &&
            scene.WriteWeights("Rock.png", LayerTransferScene::Weights(TransferTestExtent, 9)));
    REQUIRE(scene.Choose("Peak.png"));
    scene.ChooseLayer("Grass", "Small.png");
    CHECK(!mode.CanImportFiles());
    CHECK(LayerTransferScene::IsSameText(
        mode.LayerFileError(grass),
        TerrainImportMismatchText(TransferTestSmall, TransferTestExtent)));

    // 높이를 빼면 첫 칠 파일의 크기가 기준이다.
    mode.SetUsesHeightmapFile(false);
    CHECK(mode.LayerFileError(grass).IsEmpty() && mode.CanImportFiles());
    scene.ChooseLayer("Rock", "Rock.png");
    CHECK(!mode.CanImportFiles());
    CHECK(!mode.LayerFileError(scene.PaintName("Rock")).IsEmpty());
    mode.SetLayerFileSelected("Rock", false);
    REQUIRE(mode.CanImportFiles());

    const usize undo = scene.Level().UndoCount();
    scene.Import();
    REQUIRE(scene.question.count == 1 && scene.Level().UndoCount() == undo);
    CHECK(scene.question.file == TransferTestSmall);
    CHECK(scene.question.terrain == TransferTestExtent);
    scene.question.accept.Execute();
    scene.FinishImport();
    CHECK(scene.Level().UndoCount() == undo + 1);
    TerrainWeightImage wide = LayerTransferScene::Weights(TransferTestExtent, 0);
    for (uint8& value : wide.values) {
        value = LayerTestWeight;
    }

    CHECK(LayerTransferScene::IsSameWeights(scene.LayerWeights(OpsGrass), wide));
}

// 체크하고 파일을 정하지 않은 것이나 열지 못한 파일이 있으면 넣지 않는다.
TEST(TerrainLayerTransfer_NeedsEveryFile) {
    AssetEnv env;
    REQUIRE(env.Ready());
    LayerTransferScene scene(env);
    REQUIRE(scene.StartLayerTransfer(env));
    TerrainEditMode& mode = *scene.Mode();
    REQUIRE(scene.WriteImage("Peak.png", LayerTransferScene::Pattern(TransferTestExtent)));
    mode.SetLayerFileSelected("Grass", true);
    CHECK(!mode.CanImportFiles() && !mode.TransferNotice());
    REQUIRE(scene.Choose("Peak.png"));
    CHECK(!mode.CanImportFiles());
    CHECK(scene.ShowsNotice(ui::NoticeKind::Info, TerrainTransferMissingFileText()));

    scene.ChooseLayer("Grass", "Missing.png");
    CHECK(!mode.CanImportFiles());
    CHECK(!mode.LayerFileError(scene.PaintName("Grass")).IsEmpty());
    const usize undo = scene.Level().UndoCount();
    scene.Import();
    CHECK(scene.Level().UndoCount() == undo);

    // 같은 파일을 다시 고르면 다시 연다.
    REQUIRE(scene.WriteWeights("Missing.png", LayerTransferScene::Weights(TransferTestExtent, 5)));
    scene.ChooseLayer("Grass", "Missing.png");
    CHECK(mode.CanImportFiles() && mode.LayerFileError(scene.PaintName("Grass")).IsEmpty());

    // 고른 것은 도구 설정의 undo에 남고, 되돌리면 연 파일도 따라간다.
    const usize chosen = scene.Settings().UndoCount();
    scene.ChooseLayer("Grass", "Gone.png");
    CHECK(scene.Settings().UndoCount() == chosen + 1 && !mode.CanImportFiles());
    CHECK(scene.Settings().NextUndoTitle() == StringView("Choose Layer File"));
    REQUIRE(scene.Settings().Undo());
    scene.FinishImport();
    CHECK(mode.CanImportFiles());
}

// 값을 읽는 동안 고른 것이 바뀌면 넣지 않고 알린다.
TEST(TerrainLayerTransfer_ChangesWhileReading) {
    AssetEnv env;
    REQUIRE(env.Ready());
    LayerTransferScene scene(env);
    TestGate arrived;
    TestGate proceed;
    REQUIRE(scene.StartLayerTransfer(env));
    TerrainEditMode& mode = *scene.Mode();
    const OpenWeightGateOnExit guard{proceed};
    TerrainFileFormatRegistry& formats = scene.tools.setup.service.FileFormats();
    auto format = SharedPtr<GatedWeightFormat>::TryMake(env.allocator, arrived, proceed,
                                                        TransferTestExtent, LayerTestWeight);
    REQUIRE(format && formats.AddWeight(format.Value()));
    REQUIRE(scene.WriteWeights("Rock.png", LayerTransferScene::Weights(TransferTestExtent, 9)));
    mode.SetUsesHeightmapFile(false);
    scene.ChooseLayer("Grass", "Slow.hold");
    scene.ChooseLayer("Rock", "Rock.png");
    REQUIRE(mode.CanImportFiles());
    const TerrainWeightImage before = scene.LayerWeights(OpsGrass);
    const usize undo = scene.Level().UndoCount();
    mode.ImportFiles(*scene.host);
    arrived.Wait();
    CHECK(mode.NeedsTick() && !mode.CanImportFiles());
    CHECK(scene.ShowsNotice(ui::NoticeKind::Info, TerrainReadingText()));
    mode.SetLayerFileSelected("Rock", false);
    proceed.Open();
    scene.FinishImport();
    CHECK(scene.Level().UndoCount() == undo);
    CHECK(LayerTransferScene::IsSameWeights(scene.LayerWeights(OpsGrass), before));
    CHECK(scene.ShowsNotice(ui::NoticeKind::Warning, TerrainImportChangedText()));

    // 그대로 두면 넣는다.
    REQUIRE(mode.CanImportFiles());
    scene.Import();
    CHECK(scene.Level().UndoCount() == undo + 1);

    // 값을 읽지 못한 까닭은 알림이 보인다.
    scene.ChooseLayer("Grass", "Bad.hold");
    REQUIRE(mode.CanImportFiles());
    scene.Import();
    CHECK(scene.Level().UndoCount() == undo + 1);
    CHECK(scene.ShowsNotice(ui::NoticeKind::Error, Text::FromValue(GatedWeightFormat::Problem)));
    formats.RemoveWeight(*format.Value());
}

// 고른 뒤에 바뀐 파일은 새 값으로 넣고, 크기까지 바뀌었으면 멈추고 알린다.
TEST(TerrainLayerTransfer_ReadsChangedFile) {
    AssetEnv env;
    REQUIRE(env.Ready());
    LayerTransferScene scene(env);
    REQUIRE(scene.StartLayerTransfer(env));
    TerrainEditMode& mode = *scene.Mode();
    REQUIRE(scene.WriteWeights("Grass.png", LayerTransferScene::Weights(TransferTestExtent, 3)));
    mode.SetUsesHeightmapFile(false);
    scene.ChooseLayer("Grass", "Grass.png");
    const TerrainWeightImage changed = LayerTransferScene::Weights(TransferTestExtent, 50);
    REQUIRE(scene.WriteWeights("Grass.png", changed));
    scene.Import();
    CHECK(LayerTransferScene::IsSameWeights(scene.LayerWeights(OpsGrass), changed));

    const usize undo = scene.Level().UndoCount();
    REQUIRE(scene.WriteWeights("Grass.png", LayerTransferScene::Weights(TransferTestSmall, 50)));
    scene.Import();
    CHECK(scene.Level().UndoCount() == undo && scene.question.count == 0);
    CHECK(scene.ShowsNotice(ui::NoticeKind::Warning, TerrainImportSizeChangedText()));
    // 줄은 새 크기를 안다.
    REQUIRE(mode.CanImportFiles());
    scene.Import();
    CHECK(scene.question.count == 1);

    // 도구를 떠나면 연 파일을 버리고, 돌아오면 다시 연다.
    REQUIRE(mode.SetTool(TerrainToolKind::Select) && scene.Settle());
    CHECK(!mode.CanImportFiles());
    REQUIRE(mode.SetTool(TerrainToolKind::ImportExport));
    scene.FinishImport();
    CHECK(mode.CanImportFiles());
}

// 체크한 것을 모두 쓴다. 가져올 파일과 내보낼 파일은 따로 남는다.
TEST(TerrainLayerTransfer_ExportRoundTrip) {
    AssetEnv env;
    REQUIRE(env.Ready());
    LayerTransferScene scene(env);
    REQUIRE(scene.StartLayerTransfer(env));
    TerrainEditMode& mode = *scene.Mode();
    const TerrainWeightImage grass = LayerTransferScene::Weights(TransferTestExtent, 3);
    REQUIRE(scene.WriteWeights("Grass.png", grass));
    mode.SetUsesHeightmapFile(false);
    scene.ChooseLayer("Grass", "Grass.png");
    scene.Import();
    REQUIRE(LayerTransferScene::IsSameWeights(scene.LayerWeights(OpsGrass), grass));

    mode.SetExporting(true);
    CHECK(!mode.CanExportFiles());
    mode.SetUsesHeightmapFile(true);
    mode.ChooseExportFile(scene.folder.Path("Out"));
    CHECK(!mode.CanExportFiles());
    CHECK(scene.ShowsNotice(ui::NoticeKind::Info, TerrainTransferMissingFileText()));

    // 두 줄이 같은 파일을 쓸 수 없다. 대소문자는 가리지 않는다.
    mode.ChooseLayerFile("Grass", scene.folder.Path("out.PNG"));
    CHECK(!mode.CanExportFiles());
    CHECK(scene.ShowsNotice(ui::NoticeKind::Warning,
                            TerrainExportProblemText(TerrainExportProblem::Clash)));
    mode.ChooseLayerFile("Grass", scene.folder.Path("OutGrass"));
    REQUIRE(mode.CanExportFiles() && !mode.TransferNotice());
    scene.WithSettings([&](const TerrainToolSettings& settings) noexcept {
        const TerrainLayerFileSettings* file = settings.FindLayerFile("Grass");
        REQUIRE(file != nullptr);
        CHECK(file->exportFile.View() == scene.folder.Path("OutGrass.png"));
        CHECK(file->importFile.View() == scene.folder.Path("Grass.png"));
    });
    mode.ExportFiles();
    CHECK(mode.NeedsTick() && !mode.CanExportFiles());
    scene.FinishImport();
    CHECK(scene.ShowsNotice(ui::NoticeKind::Info, TerrainExportedText("Out.png", 2)));
    TerrainHeightImage heights;
    TerrainWeightImage written;
    REQUIRE(scene.ReadImage("Out.png", heights) && scene.ReadWeights("OutGrass.png", written));
    CHECK(LayerTransferScene::IsSame(heights, scene.Layer()));
    CHECK(LayerTransferScene::IsSameWeights(written, grass));

    // 병합한 값은 섞기를 거친다: 하나뿐인 FinalWeightBlending 칠은 칠한 곳마다 255다.
    REQUIRE(scene.SetExportsLayer(false) && mode.CanExportFiles());
    mode.ExportFiles();
    scene.FinishImport();
    REQUIRE(scene.ReadWeights("OutGrass.png", written));
    CHECK(LayerTransferScene::IsSameWeights(written, scene.MergedWeights(OpsGrass)));
    CHECK(!LayerTransferScene::IsSameWeights(written, grass));

    // 초기화는 체크와 두 경로를 모두 비운다.
    CHECK(mode.HasLayerFile("Grass") && !mode.HasLayerFile("Rock"));
    mode.ResetLayerFile("Grass");
    CHECK(!mode.HasLayerFile("Grass") && mode.CanExportFiles());
    REQUIRE(scene.Settings().Undo());
    CHECK(mode.HasLayerFile("Grass"));
}

// region마다 나누면 칠 layer도 같은 이름 규칙이다. 타일의 이름을 고른 두 줄이 같은 묶음이면 겹친다.
TEST(TerrainLayerTransfer_ExportRegions) {
    AssetEnv env;
    REQUIRE(env.Ready());
    LayerTransferScene scene(env);
    REQUIRE(scene.StartLayerTransfer(env));
    TerrainEditMode& mode = *scene.Mode();
    const TerrainWeightImage grass = LayerTransferScene::Weights(TransferTestExtent, 3);
    REQUIRE(scene.WriteWeights("Grass.png", grass) &&
            scene.WriteImage("Peak.png", TransferScene::Pattern(TransferTestExtent)));
    REQUIRE(scene.Choose("Peak.png"));
    scene.ChooseLayer("Grass", "Grass.png");
    scene.Import();
    REQUIRE(scene.Divide(1));
    mode.SetExporting(true);
    mode.SetUsesHeightmapFile(true);
    mode.ChooseExportFile(scene.folder.Path("Out.png"));
    mode.ChooseLayerFile("Grass", scene.folder.Path("Out_x0_y0.png"));
    CHECK(!mode.CanExportFiles());
    CHECK(scene.ShowsNotice(ui::NoticeKind::Warning,
                            TerrainExportProblemText(TerrainExportProblem::Clash)));
    mode.ChooseLayerFile("Grass", scene.folder.Path("OutGrass"));
    REQUIRE(mode.CanExportFiles());
    mode.ExportFiles();
    scene.FinishImport();
    CHECK(scene.ShowsNotice(ui::NoticeKind::Info,
                            TerrainExportedText("Out_x0_y0.png", 2 * TransferTestTiles)));
    TerrainHeightImage heights;
    TerrainWeightImage written;
    REQUIRE(scene.ReadImage("Out_x<x>_y<y>.png", heights) &&
            scene.ReadWeights("OutGrass_x<x>_y<y>.png", written));
    CHECK(LayerTransferScene::IsSame(heights, scene.Layer()));
    CHECK(LayerTransferScene::IsSameWeights(written, scene.LayerWeights(OpsGrass)));
}

// 하나를 쓰지 못해도 나머지는 쓰고, 처음 실패를 알린다.
TEST(TerrainLayerTransfer_ExportReportsFailure) {
    AssetEnv env;
    REQUIRE(env.Ready());
    LayerTransferScene scene(env);
    TestGate arrived;
    TestGate proceed;
    REQUIRE(scene.StartLayerTransfer(env));
    TerrainEditMode& mode = *scene.Mode();
    TerrainFileFormatRegistry& formats = scene.tools.setup.service.FileFormats();
    auto format = SharedPtr<GatedWeightFormat>::TryMake(env.allocator, arrived, proceed,
                                                        TransferTestExtent, LayerTestWeight);
    REQUIRE(format && formats.AddWeight(format.Value()));
    mode.SetExporting(true);
    mode.SetUsesHeightmapFile(false);
    mode.SetLayerFileSelected("Grass", true);
    mode.ChooseLayerFile("Grass", scene.folder.Path("Bad.hold"));
    mode.SetLayerFileSelected("Rock", true);
    mode.ChooseLayerFile("Rock", scene.folder.Path("Rock.png"));
    REQUIRE(mode.CanExportFiles());
    mode.ExportFiles();
    scene.FinishImport();
    CHECK(scene.ShowsNotice(ui::NoticeKind::Error, Text::FromValue(GatedWeightFormat::Problem)));
    TerrainWeightImage written;
    REQUIRE(scene.ReadWeights("Rock.png", written));
    CHECK(LayerTransferScene::IsSameWeights(written, scene.LayerWeights(OpsRock)));
    formats.RemoveWeight(*format.Value());
}

} // namespace rocks::test::terrain_editor::layer_transfer_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
