// 칠 layer의 파일을 고르고 읽는 동안 바뀐 것의 시험이다(Docs/Design/Terrain 8.10.6절 TN8e2 — 에디터
// 데이터 빌드): 고르던 높이 파일, 되돌린 경로, 옮긴 자리, 지형과 목록, 다시 고른 파일, 겹치는
// 내보낼 파일, 도중의 실패. 읽은 결과는 Tick이 받으므로 단추를 누른 뒤 Tick 전에 바꾸면 늘 읽는
// 동안의 변경이다.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Core/Text/StringView.h>
#include <TerrainTools/Files/TerrainSampleImage.h>
#include <TerrainTools/World/TerrainImportTransform.h>
#include <TestSupport/Test.h>

#include "../Private/Import/TerrainFileTransfer.h"
#include "../Private/Import/TerrainWeightImport.h"
#include "../Private/Layers/TerrainPaintLayerEditing.h"
#include "../Private/Mode/TerrainEditText.h"
#include "TerrainLayerTransferTestSupport.h"

namespace rocks::test::terrain_editor::layer_transfer_change_tests_file {

using namespace layer_transfer_support;

namespace {

constexpr IntVec2 ChangePosition(4, 4);

struct ChangeScene : LayerTransferScene {
    using LayerTransferScene::LayerTransferScene;

    // 풀과 바위의 파일을 쓰고, 높이 없이 풀을 고른다.
    bool StartGrass(AssetEnv& env) noexcept {
        if (!StartLayerTransfer(env) ||
            !WriteWeights("Grass.png", Weights(TransferTestExtent, 3)) ||
            !WriteWeights("Rock.png", Weights(TransferTestExtent, 90)) ||
            !WriteImage("Peak.png", Pattern(TransferTestExtent)) ||
            !WriteImage("Hill.png", Pattern(TransferTestExtent))) {
            return false;
        }

        Mode()->SetUsesHeightmapFile(false);
        ChooseLayer("Grass", "Grass.png");
        return Mode()->CanImportFiles();
    }

    // Import를 누르고 change를 한 뒤 다 읽는다. 넣지 않고 알렸으면 참이다.
    template <class Change>
    bool StopsOn(const Change& change) noexcept {
        const usize undo = Level().UndoCount();
        const TerrainWeightImage before = LayerWeights(OpsGrass);
        if (!Mode()->CanImportFiles()) {
            return false;
        }

        Mode()->ImportFiles(*host);
        CHECK(ShowsNotice(ui::NoticeKind::Info, TerrainReadingText()));
        const int32 expected = change();
        FinishImport();
        return static_cast<int32>(Level().UndoCount()) == static_cast<int32>(undo) + expected &&
               IsSameWeights(LayerWeights(OpsGrass), before) &&
               ShowsNotice(ui::NoticeKind::Warning, TerrainImportChangedText());
    }
};

} // namespace

// 고르던 높이 파일은 칠만 넣는 가져오기와 상관없이 정해진다.
TEST(TerrainLayerTransferChange_KeepsPendingHeights) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ChangeScene scene(env);
    REQUIRE(scene.StartGrass(env));
    TerrainEditMode& mode = *scene.Mode();
    const usize undo = scene.Level().UndoCount();
    mode.ChooseImportFile(scene.folder.Path("Peak.png"), false);
    mode.ImportFiles(*scene.host);
    scene.FinishImport();
    CHECK(scene.Level().UndoCount() == undo + 1);
    CHECK(ChangeScene::IsSameWeights(scene.LayerWeights(OpsGrass),
                                     ChangeScene::Weights(TransferTestExtent, 3)));
    scene.WithSettings([&](const TerrainToolSettings& settings) noexcept {
        CHECK(settings.heightmapFile.View() == scene.folder.Path("Peak.png"));
    });
    REQUIRE(mode.ImportReading() != nullptr);
    CHECK(!mode.ImportReading()->report.IsError());
}

// 읽는 동안 높이 파일을 되돌리면 멈추고 알린다. 남은 경로가 있든 없든 같다.
TEST(TerrainLayerTransferChange_StopsOnUndoneHeights) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ChangeScene scene(env);
    REQUIRE(scene.StartGrass(env));
    TerrainEditMode& mode = *scene.Mode();
    mode.SetUsesHeightmapFile(true);
    const auto undoes = [&scene]() noexcept {
        CHECK(scene.Settings().Undo());
        return 0;
    };
    REQUIRE(scene.Choose("Peak.png"));
    CHECK(scene.StopsOn(undoes));
    CHECK(mode.ImportReading() == nullptr && !mode.CanImportFiles());

    REQUIRE(scene.Choose("Peak.png") && scene.Choose("Hill.png"));
    CHECK(scene.StopsOn(undoes));
    REQUIRE(mode.ImportReading() != nullptr && mode.CanImportFiles());
    CHECK(mode.ImportReading()->path.View() == scene.folder.Path("Peak.png"));
}

// 묻고 누른 자리와 다른 곳에 넣지 않는다.
TEST(TerrainLayerTransferChange_StopsOnMovedPlacement) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ChangeScene scene(env);
    REQUIRE(scene.StartGrass(env));
    CHECK(scene.StopsOn([&scene]() noexcept {
        CHECK(scene.SetTransform(TerrainImportTransform::Original));
        return 0;
    }));
    CHECK(scene.StopsOn([&scene]() noexcept {
        CHECK(scene.SetPosition(ChangePosition));
        return 0;
    }));
    scene.Import();
    CHECK(!ChangeScene::IsSameWeights(scene.LayerWeights(OpsGrass),
                                      ChangeScene::Weights(TransferTestExtent, 3)));
}

// 고른 layer가 목록에서 빠지거나 layer info가 달라지면 넣지 않는다.
TEST(TerrainLayerTransferChange_StopsOnChangedLayers) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ChangeScene scene(env);
    REQUIRE(scene.StartGrass(env));
    scene.ChooseLayer("Rock", "Rock.png");
    CHECK(scene.StopsOn([&scene]() noexcept {
        CHECK(scene.Layers().Remove(scene.PaintName("Rock")));
        return 1;
    }));
    CHECK(scene.Mode()->CanImportFiles());
    REQUIRE(scene.Level().Undo());
    // 돌아온 layer의 파일을 다시 연다.
    scene.FinishImport();
    scene.Mode()->SetLayerFileSelected("Rock", false);

    REQUIRE(!scene.Layers().CreateLayerInfo(scene.PaintName("Bare")).IsNull());
    scene.ChooseLayer("Bare", "Rock.png");
    CHECK(scene.StopsOn([&scene]() noexcept {
        CHECK(scene.Level().Undo());
        return -1;
    }));
    CHECK(scene.InfoOf("Bare").IsNull());
}

// 읽는 동안 같은 파일을 다시 골라도 그대로 넣는다.
TEST(TerrainLayerTransferChange_RepicksWhileLoading) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ChangeScene scene(env);
    REQUIRE(scene.StartGrass(env));
    TerrainEditMode& mode = *scene.Mode();
    const usize undo = scene.Level().UndoCount();
    mode.ImportFiles(*scene.host);
    mode.ChooseLayerFile("Grass", scene.folder.Path("Grass.png"));
    scene.FinishImport();
    CHECK(scene.Level().UndoCount() == undo + 1 && mode.CanImportFiles());
    CHECK(ChangeScene::IsSameWeights(scene.LayerWeights(OpsGrass),
                                     ChangeScene::Weights(TransferTestExtent, 3)));
}

// 칠 layer가 없는 지형을 고르면 연 파일을 버리고, 돌아오면 다시 연다.
TEST(TerrainLayerTransferChange_FollowsTerrain) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ChangeScene scene(env);
    REQUIRE(scene.StartGrass(env));
    TerrainEditMode& mode = *scene.Mode();
    const Guid first = mode.TerrainGuid();
    scene.tools.withPaintLayers = false;
    const Guid second = scene.tools.AddTerrain();
    REQUIRE(!(second == Guid{}) && scene.Settle());
    REQUIRE(mode.SetTerrain(second));
    scene.FinishImport();
    CHECK(mode.Tool() == TerrainToolKind::ImportExport && !mode.CanImportFiles());
    REQUIRE(mode.SetTerrain(first));
    scene.FinishImport();
    CHECK(mode.CanImportFiles());
}

// 두 파일이 다른 이름이어도 함께 쓰는 크기 정보 파일이 겹치면 내보내지 않는다.
TEST(TerrainLayerTransferChange_ExportSharesSizeFile) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ChangeScene scene(env);
    REQUIRE(scene.StartGrass(env));
    TerrainEditMode& mode = *scene.Mode();
    mode.SetExporting(true);
    mode.SetUsesHeightmapFile(true);
    mode.ChooseExportFile(scene.folder.Path("Out.r16"));
    mode.ChooseLayerFile("Grass", scene.folder.Path("Out.r8"));
    CHECK(!mode.CanExportFiles());
    CHECK(scene.ShowsNotice(ui::NoticeKind::Warning,
                            TerrainExportProblemText(TerrainExportProblem::Clash)));
    mode.ChooseLayerFile("Grass", scene.folder.Path("Out.png"));
    CHECK(mode.CanExportFiles() && !mode.TransferNotice());
}

// 높이를 넣은 뒤 칠이 실패하면 높이도 되돌린다.
TEST(TerrainLayerTransferChange_FailureUndoesAll) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ChangeScene scene(env);
    REQUIRE(scene.StartGrass(env));
    const TerrainHeightImage before = scene.Layer();
    const TerrainWeightImage grass = scene.LayerWeights(OpsGrass);
    const TerrainHeightImage heights = ChangeScene::Pattern(TransferTestExtent);
    REQUIRE(!ChangeScene::IsSame(before, heights));
    const TerrainWeightImage weights = ChangeScene::Weights(TransferTestExtent, 3);
    const TerrainWeightImport imports[] = {{.layerInfo = OpsGrass, .image = &weights},
                                           {.layerInfo = AssetId{}, .image = &weights}};
    const usize undo = scene.Level().UndoCount();
    const uint32 errors = scene.tools.setup.EditorErrors();
    CHECK(!ApplyTerrainImport(*scene.tools.target, &heights, imports,
                              TerrainImportPlacement{.transform = TerrainImportTransform::Expand}));
    CHECK(scene.Level().UndoCount() == undo && !scene.Level().IsOpen());
    CHECK(scene.tools.setup.EditorErrors() > errors);
    CHECK(ChangeScene::IsSame(scene.Layer(), before));
    CHECK(ChangeScene::IsSameWeights(scene.LayerWeights(OpsGrass), grass));
}

} // namespace rocks::test::terrain_editor::layer_transfer_change_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
