// Import/Export 도구의 시험이다(Docs/Design/Terrain 8.9.8절 TN7g3 — 에디터 데이터 빌드): 파일을
// 놓는 gizmo와 자리, 가져오기와 undo, 크기를 묻는 창, 바뀐 파일, 넣을 수 없는 때, 내보내기, 그림.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Base/InitializerList.h>
#include <Core/Math/Transform.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <EditorBackend/Transactions/TransactionScope.h>
#include <EditorFramework/Rendering/SceneViewElements.h>
#include <EditorViewport/EditorViewportGizmo.h>
#include <EditorViewport/EditorViewportGizmoDrag.h>
#include <EditorViewport/EditorViewportKey.h>
#include <EditorViewport/Modes/EditorModeIds.h>
#include <Input/InputEvent.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <TerrainTools/World/TerrainEditLayerOps.h>
#include <TestSupport/Test.h>

#include "../Private/Mode/TerrainEditText.h"
#include "../Private/Tools/TerrainPreviewColors.h"
#include "TerrainGatedWriteFormat.h"
#include "TerrainTransferTestSupport.h"

namespace rocks::test::terrain_editor::transfer_mode_tests_file {

using namespace transfer_support;
using editor::EditorViewportGizmoDelta;
using editor::EditorViewportGizmoMode;
using editor::EditorViewportGizmoPart;
using editor::EditorViewportGizmoSpace;

namespace {

constexpr double TransferTestTolerance = 1.0e-6;
constexpr uint16 TransferTestFlat = 41000;
constexpr IntVec2 TransferTestPosition(5, 4);
constexpr editor::EditorViewportKey TransferTestEscape{.key = input::Key::Escape, .down = true};

// position에 원래 크기로 놓은 patch가 before를 바꾼 값인지다.
bool IsPatched(const TerrainHeightImage& now, const TerrainHeightImage& before,
               const TerrainHeightImage& patch, IntVec2 position) noexcept {
    for (int32 y = 0; y < now.size.height; ++y) {
        for (int32 x = 0; x < now.size.width; ++x) {
            const usize at = static_cast<usize>(y * now.size.width + x);
            const IntVec2 inside(x - position.x, y - position.y);
            const bool isInside = inside.x >= 0 && inside.y >= 0 && inside.x < patch.size.width &&
                                  inside.y < patch.size.height;
            const uint16 expected =
                isInside ? patch.values[static_cast<usize>(inside.y * patch.size.width + inside.x)]
                         : before.values[at];
            if (now.values[at] != expected) {
                return false;
            }
        }
    }

    return true;
}

} // namespace

// gizmo는 지형의 X와 Y로만 움직이고 정점에 맞는다. 끌기 하나가 도구 문서의 undo 하나다.
TEST(TerrainTransferMode_GizmoMovesPosition) {
    AssetEnv env;
    REQUIRE(env.Ready());
    TransferScene scene(env);
    REQUIRE(scene.StartTransfer(env));
    REQUIRE(scene.Gizmo() != nullptr);
    TerrainImportGizmo& gizmo = *scene.Gizmo();
    const usize undo = scene.Settings().UndoCount();
    CHECK(scene.Position() == IntVec2());

    const auto expectAt = [&](IntVec2 vertex) noexcept {
        const auto frame = gizmo.Frame(EditorViewportGizmoSpace::World);
        const Optional<Transform> toWorld = scene.tools.target->Frame();
        const Optional<float> height =
            scene.tools.setup.Subsystem().SampleHeight(scene.tools.guid, vertex);
        REQUIRE(frame && toWorld);
        const Vec3d expected =
            toWorld->TransformPoint(Vec3d(vertex.x, vertex.y, height ? *height : 0.0f));
        CHECK((frame->origin - expected).Length() <= TransferTestTolerance);
        CHECK((frame->axisX - Vec3d(1.0, 0.0, 0.0)).Length() <= TransferTestTolerance);
    };
    expectAt(IntVec2());
    for (const EditorViewportGizmoPart part :
         {EditorViewportGizmoPart::TranslateX, EditorViewportGizmoPart::TranslateY,
          EditorViewportGizmoPart::TranslateXY}) {
        CHECK(gizmo.AllowsPart(part));
    }

    for (const EditorViewportGizmoPart part :
         {EditorViewportGizmoPart::TranslateZ, EditorViewportGizmoPart::RotateZ,
          EditorViewportGizmoPart::ScaleX, EditorViewportGizmoPart::TranslateScreen}) {
        CHECK(!gizmo.AllowsPart(part));
    }

    CHECK(gizmo.ModeFor(EditorViewportGizmoMode::Rotate) == EditorViewportGizmoMode::Translate);
    CHECK(gizmo.ModeFor(EditorViewportGizmoMode::Select) == EditorViewportGizmoMode::Select);

    // 정점 사이가 100 cm다. 거리는 시작한 자리에서 잰다.
    const EditorViewportGizmoDelta delta{.translation = Vec3d(260.0, 140.0, 500.0)};
    CHECK(!gizmo.Apply(delta));
    REQUIRE(gizmo.Begin(EditorViewportGizmoPart::TranslateXY, {}));
    CHECK(!gizmo.Begin(EditorViewportGizmoPart::TranslateXY, {}));
    CHECK(gizmo.Apply(delta) && gizmo.Apply(delta));
    CHECK(scene.Position() == IntVec2(3, 1));
    gizmo.End();
    CHECK(!gizmo.IsDragging() && scene.Settings().UndoCount() == undo + 1);
    CHECK(scene.Settings().NextUndoTitle() == StringView("Move Import Position"));
    expectAt(IntVec2(3, 1));

    // 먼 자리는 상한에서 멈춘다. Esc는 끌기 전으로 되돌린다.
    REQUIRE(gizmo.Begin(EditorViewportGizmoPart::TranslateX, {}));
    CHECK(gizmo.Apply({.translation = Vec3d(-1.0e15, 0.0, 0.0)}));
    CHECK(scene.Position() == IntVec2(-TerrainToolSettings::MaxImportOffset, 1));
    CHECK(scene.Key(TransferTestEscape));
    CHECK(!gizmo.IsDragging() && scene.Position() == IntVec2(3, 1));
    CHECK(scene.Settings().UndoCount() == undo + 1);

    // 자리를 보지 않는 방식에는 gizmo가 없다. 내보내기에도 없다.
    REQUIRE(scene.SetTransform(TerrainImportTransform::Resample));
    CHECK(!gizmo.Frame(EditorViewportGizmoSpace::World));
    CHECK(!gizmo.Begin(EditorViewportGizmoPart::TranslateX, {}));
    scene.Mode()->SetExporting(true);
    CHECK(scene.Mode()->GizmoTarget() == nullptr);

    // viewport의 누름은 선택으로 넘어간다.
    CHECK(!scene.Press(scene.At(IntVec2(1, 1))));
}

// 자리는 도구를 바꿔도 남고, 지형이 바뀌면 그 지형의 모서리다. 이 되돌림은 undo에 남지 않는다.
TEST(TerrainTransferMode_NewTargetResetsPosition) {
    AssetEnv env;
    REQUIRE(env.Ready());
    TransferScene scene(env);
    REQUIRE(scene.StartTransfer(env));
    TerrainEditMode& mode = *scene.Mode();
    REQUIRE(scene.SetPosition(TransferTestPosition));
    REQUIRE(mode.SetTool(TerrainToolKind::Select) && mode.SetTool(TerrainToolKind::ImportExport));
    CHECK(scene.Position() == TransferTestPosition);

    const Guid second = scene.tools.AddTerrain();
    REQUIRE(!(second == Guid{}) && scene.Settle());
    const usize undo = scene.Settings().UndoCount();
    REQUIRE(mode.SetTerrain(second));
    CHECK(mode.Tool() == TerrainToolKind::ImportExport && scene.Position() == IntVec2());
    CHECK(scene.Settings().UndoCount() == undo);
}

// 가져오기는 레벨의 undo 하나다. 이미 같은 높이면 undo에 남지 않는다.
TEST(TerrainTransferMode_ImportIsOneUndo) {
    AssetEnv env;
    REQUIRE(env.Ready());
    TransferScene scene(env);
    REQUIRE(scene.StartTransfer(env));
    TerrainEditMode& mode = *scene.Mode();
    const TerrainHeightImage pattern = TransferScene::Pattern(TransferTestExtent);
    REQUIRE(scene.WriteImage("Peak.png", pattern));
    const TerrainHeightImage before = scene.Layer();
    REQUIRE(!TransferScene::IsSame(before, pattern));
    const usize undo = scene.Level().UndoCount();

    // 파일이 없으면 아무 일도 없다.
    CHECK(!mode.CanImportFiles() && !mode.TransferNotice());
    scene.Import();
    CHECK(scene.Level().UndoCount() == undo);

    // 고른 파일은 새 지형의 크기를 바꾸지 않는다.
    const TerrainSizing sizing = scene.Sizing();
    REQUIRE(scene.Choose("Peak.png"));
    CHECK(scene.Sizing().VertexCountX() == sizing.VertexCountX());
    CHECK(scene.Sizing().VertexCountY() == sizing.VertexCountY());
    REQUIRE(mode.CanImportFiles());
    CHECK(!mode.TransferNotice());

    scene.Import();
    CHECK(scene.question.count == 0 && scene.blocks.IsEmpty());
    CHECK(TransferScene::IsSame(scene.Layer(), pattern));
    CHECK(TransferScene::IsSame(scene.Merged(), pattern));
    CHECK(scene.Level().UndoCount() == undo + 1);
    CHECK(scene.Level().NextUndoTitle() == StringView("Importing Terrain Heightmap"));
    CHECK(scene.ShowsNotice(ui::NoticeKind::Info, TerrainImportedText("Peak.png")));
    CHECK(mode.Tool() == TerrainToolKind::ImportExport);

    scene.Import();
    CHECK(scene.Level().UndoCount() == undo + 1);
    CHECK(scene.ShowsNotice(ui::NoticeKind::Info, TerrainImportUnchangedText()));

    // 되돌리면 앞의 알림은 맞지 않는 말이다.
    REQUIRE(scene.Level().Undo() && scene.Settle());
    CHECK(TransferScene::IsSame(scene.Layer(), before) && !mode.TransferNotice());
    REQUIRE(scene.Level().Redo() && scene.Settle());
    CHECK(TransferScene::IsSame(scene.Layer(), pattern));
}

// 원래 크기로 놓는 방식은 묻지 않고 그 자리의 정점만 바꾼다. 닿는 component가 없으면 넣을 수 없다.
TEST(TerrainTransferMode_OriginalAtPosition) {
    AssetEnv env;
    REQUIRE(env.Ready());
    TransferScene scene(env);
    REQUIRE(scene.StartTransfer(env));
    TerrainEditMode& mode = *scene.Mode();
    const TerrainHeightImage pattern = TransferScene::Pattern(TransferTestSmall);
    REQUIRE(scene.WriteImage("Peak.png", pattern) && scene.Choose("Peak.png"));
    REQUIRE(scene.SetTransform(TerrainImportTransform::Original));
    const TerrainHeightImage before = scene.Layer();

    REQUIRE(scene.SetPosition(IntVec2(TransferTestExtent.width, 0)));
    CHECK(!mode.CanImportFiles());
    CHECK(scene.ShowsNotice(ui::NoticeKind::Warning, TerrainImportOutsideText()));
    const usize undo = scene.Level().UndoCount();
    scene.Import();
    CHECK(scene.Level().UndoCount() == undo && TransferScene::IsSame(scene.Layer(), before));

    REQUIRE(scene.SetPosition(TransferTestPosition));
    CHECK(mode.CanImportFiles() && !mode.TransferNotice());
    scene.Import();
    CHECK(scene.question.count == 0 && scene.Level().UndoCount() == undo + 1);
    CHECK(IsPatched(scene.Layer(), before, pattern, TransferTestPosition));

    // Subregion도 묻지 않는다. 파일 밖은 높이 0이다.
    REQUIRE(scene.SetTransform(TerrainImportTransform::Subregion));
    scene.Import();
    CHECK(scene.question.count == 0 && scene.Level().UndoCount() == undo + 2);
    CHECK(IsPatched(scene.Layer(), TransferScene::Flat(TransferTestExtent, 32768), pattern,
                    TransferTestPosition));
}

// 크기가 다른 파일을 지형에 맞추는 방식은 먼저 묻는다.
TEST(TerrainTransferMode_AsksAboutSize) {
    AssetEnv env;
    REQUIRE(env.Ready());
    TransferScene scene(env);
    REQUIRE(scene.StartTransfer(env));
    TerrainEditMode& mode = *scene.Mode();
    REQUIRE(scene.WriteImage("Flat.png", TransferScene::Flat(TransferTestSmall, TransferTestFlat)));
    REQUIRE(scene.WriteImage("Peak.png", TransferScene::Pattern(TransferTestExtent)));
    REQUIRE(scene.Choose("Flat.png"));
    const TerrainHeightImage before = scene.Layer();
    const usize undo = scene.Level().UndoCount();

    // 답하지 않으면(Cancel) 아무 일도 없다.
    scene.Import();
    REQUIRE(scene.question.count == 1);
    CHECK(scene.question.file == TransferTestSmall);
    CHECK(scene.question.terrain == TransferTestExtent);
    CHECK(scene.Level().UndoCount() == undo && !mode.TransferNotice());

    // 도구를 바꾸거나 다른 크기의 파일을 고른 뒤의 답은 듣지 않는다.
    REQUIRE(mode.SetTool(TerrainToolKind::Select) && mode.SetTool(TerrainToolKind::ImportExport));
    scene.question.accept.Execute();
    CHECK(scene.Level().UndoCount() == undo);
    scene.Import();
    REQUIRE(scene.question.count == 2 && scene.Choose("Peak.png"));
    scene.question.accept.Execute();
    scene.FinishImport();
    CHECK(scene.Level().UndoCount() == undo && TransferScene::IsSame(scene.Layer(), before));

    // 그대로 답하면 넣는다. 같은 답을 두 번 들어도 한 번이다.
    REQUIRE(scene.Choose("Flat.png"));
    scene.Import();
    REQUIRE(scene.question.count == 3);
    scene.question.accept.Execute();
    scene.question.accept.Execute();
    CHECK(scene.Level().UndoCount() == undo + 1);
    const TerrainHeightImage flat = TransferScene::Flat(TransferTestExtent, TransferTestFlat);
    CHECK(TransferScene::IsSame(scene.Layer(), flat));

    // Resample도 묻는다.
    REQUIRE(scene.Level().Undo() && scene.Settle());
    REQUIRE(scene.SetTransform(TerrainImportTransform::Resample));
    scene.Import();
    REQUIRE(scene.question.count == 4);
    scene.question.accept.Execute();
    CHECK(TransferScene::IsSame(scene.Layer(), flat));
}

// 읽은 뒤에 바뀐 파일은 다시 읽어 넣는다. 크기까지 바뀌었으면 멈추고 알린다.
TEST(TerrainTransferMode_ReadsChangedFile) {
    AssetEnv env;
    REQUIRE(env.Ready());
    TransferScene scene(env);
    REQUIRE(scene.StartTransfer(env));
    TerrainEditMode& mode = *scene.Mode();
    // 두 그림은 압축한 길이가 달라, 파일의 시각이 같아도 바뀐 것을 안다.
    REQUIRE(
        scene.WriteImage("Peak.png", TransferScene::Flat(TransferTestExtent, TransferTestFlat)));
    REQUIRE(scene.Choose("Peak.png"));
    const TerrainHeightImage pattern = TransferScene::Pattern(TransferTestExtent);
    REQUIRE(scene.WriteImage("Peak.png", pattern));
    const usize undo = scene.Level().UndoCount();
    mode.ImportFiles(*scene.host);
    CHECK(mode.IsReadingImport() && scene.Level().UndoCount() == undo);
    CHECK(!mode.CanImportFiles());
    scene.FinishImport();
    CHECK(scene.Level().UndoCount() == undo + 1);
    CHECK(TransferScene::IsSame(scene.Layer(), pattern));

    REQUIRE(scene.WriteImage("Peak.png", TransferScene::Pattern(TransferTestSmall)));
    scene.Import();
    CHECK(scene.Level().UndoCount() == undo + 1 && scene.question.count == 0);
    CHECK(scene.ShowsNotice(ui::NoticeKind::Warning, TerrainImportSizeChangedText()));
    REQUIRE(mode.ImportReading() != nullptr);
    CHECK(mode.ImportReading()->image.size == TransferTestSmall && mode.CanImportFiles());

    // 다시 읽는 동안 도구를 바꾸면 넣지 않는다.
    REQUIRE(scene.WriteImage("Peak.png", pattern) && scene.Choose("Peak.png"));
    REQUIRE(
        scene.WriteImage("Peak.png", TransferScene::Flat(TransferTestExtent, TransferTestFlat)));
    mode.ImportFiles(*scene.host);
    REQUIRE(mode.IsReadingImport() && mode.SetTool(TerrainToolKind::Select));
    scene.FinishImport();
    CHECK(scene.Level().UndoCount() == undo + 1);
    CHECK(TransferScene::IsSame(scene.Layer(), pattern));

    // 사라진 파일의 까닭은 파일 칸이 보인다.
    REQUIRE(mode.SetTool(TerrainToolKind::ImportExport));
    scene.folder.Delete("Peak.png");
    scene.Import();
    REQUIRE(mode.ImportReading() != nullptr);
    CHECK(mode.ImportReading()->report.IsError() && !mode.CanImportFiles());
    CHECK(!mode.TransferNotice() && scene.Level().UndoCount() == undo + 1);
}

// 고칠 수 없는 layer는 묻기 전에 창으로 알리고, 다른 편집이 열려 있으면 실패를 알린다.
TEST(TerrainTransferMode_ImportRefusals) {
    AssetEnv env;
    REQUIRE(env.Ready());
    TransferScene scene(env);
    REQUIRE(scene.StartTransfer(env));
    TerrainEditMode& mode = *scene.Mode();
    REQUIRE(scene.WriteImage("Peak.png", TransferScene::Pattern(TransferTestSmall)));
    REQUIRE(scene.Choose("Peak.png"));
    const TerrainHeightImage before = scene.Layer();
    World& world = scene.tools.setup.GetWorld();
    const TerrainInfo* info = scene.tools.setup.Subsystem().FindInfo(scene.tools.guid);
    REQUIRE(info != nullptr);
    const ObjectHandle owner = info->Owner();
    const Guid layer = scene.tools.target->EditLayer();
    const auto setLocked = [&](bool isLocked) noexcept {
        auto unrecorded = scene.Level().BeginUnrecorded();
        return unrecorded && SetTerrainEditLayerLocked(world, owner, layer, isLocked);
    };
    REQUIRE(setLocked(true));
    CHECK(mode.CanImportFiles());
    scene.Import();
    REQUIRE(scene.blocks.Size() == 1);
    CHECK(scene.blocks[0] == TerrainEditBlock::LayerLocked && scene.question.count == 0);
    REQUIRE(setLocked(false));

    // 묻는 동안 잠긴 layer도 넣지 않는다.
    scene.Import();
    REQUIRE(scene.question.count == 1 && setLocked(true));
    scene.question.accept.Execute();
    CHECK(TransferScene::IsSame(scene.Layer(), before));
    REQUIRE(setLocked(false));

    scene.block = EditorModeBlock::Tryout;
    CHECK(!mode.CanImportFiles());
    scene.Import();
    CHECK(scene.question.count == 1);
    scene.block = EditorModeBlock::None;
    {
        editor::TransactionScope drag(scene.Settings(), "Drag");
        CHECK(!mode.CanImportFiles());
        CHECK(drag.Cancel());
    }

    REQUIRE(scene.SetTransform(TerrainImportTransform::Original));
    {
        editor::TransactionScope other(scene.Level(), "Other");
        mode.ImportFiles(*scene.host);
        CHECK(scene.ShowsNotice(ui::NoticeKind::Error, TerrainImportFailedText()));
        CHECK(other.Cancel());
    }

    CHECK(TransferScene::IsSame(scene.Layer(), before));
    REQUIRE(mode.SetTool(TerrainToolKind::Select));
    CHECK(!mode.CanImportFiles() && !mode.CanExportFiles());
}

// 내보낸 파일을 지형의 모서리에 다시 넣으면 바뀌는 것이 없다.
TEST(TerrainTransferMode_ExportRoundTrip) {
    AssetEnv env;
    REQUIRE(env.Ready());
    TransferScene scene(env);
    REQUIRE(scene.StartTransfer(env));
    TerrainEditMode& mode = *scene.Mode();
    REQUIRE(scene.SetPosition(TransferTestPosition));
    mode.SetExporting(true);
    CHECK(!mode.CanExportFiles() && !mode.TransferNotice());

    // 확장자가 없으면 .png다.
    mode.ChooseExportFile(scene.folder.Path("Out"));
    CHECK(scene.Settings().NextUndoTitle() == StringView("Change Heightmap Export File"));
    scene.WithSettings([&](const TerrainToolSettings& settings) noexcept {
        CHECK(settings.heightmapExportFile.View() == scene.folder.Path("Out.png"));
    });
    CHECK(mode.ImportFolder().ByteCount() > 0);
    REQUIRE(mode.CanExportFiles());
    const usize level = scene.Level().UndoCount();
    const usize undo = scene.Settings().UndoCount();
    const TerrainHeightImage layer = scene.Layer();
    mode.ExportFiles();
    CHECK(mode.NeedsTick() && !mode.CanExportFiles());
    scene.FinishImport();
    CHECK(scene.ShowsNotice(ui::NoticeKind::Info, TerrainExportedText("Out.png")));
    TerrainHeightImage written;
    REQUIRE(scene.ReadImage("Out.png", written));
    CHECK(TransferScene::IsSame(written, layer));
    CHECK(scene.Position() == IntVec2() && scene.Settings().UndoCount() == undo);

    mode.SetExporting(false);
    CHECK(!mode.TransferNotice());
    REQUIRE(scene.Choose("Out.png"));
    scene.Import();
    CHECK(scene.ShowsNotice(ui::NoticeKind::Info, TerrainImportUnchangedText()));
    CHECK(scene.Level().UndoCount() == level && scene.question.count == 0);

    // 병합 높이는 보이는 layer만 든다.
    const TerrainInfo* info = scene.tools.setup.Subsystem().FindInfo(scene.tools.guid);
    REQUIRE(info != nullptr);
    {
        auto unrecorded = scene.Level().BeginUnrecorded();
        REQUIRE(unrecorded);
        REQUIRE(SetTerrainEditLayerVisible(scene.tools.setup.GetWorld(), info->Owner(),
                                           scene.tools.target->EditLayer(), false));
    }

    mode.SetExporting(true);
    REQUIRE(scene.SetExportsLayer(false) && mode.CanExportFiles());
    mode.ExportFiles();
    scene.FinishImport();
    REQUIRE(scene.ReadImage("Out.png", written));
    CHECK(TransferScene::IsSame(written, scene.Merged()));
    CHECK(!TransferScene::IsSame(written, layer));
    REQUIRE(scene.SetExportsLayer(true));
    mode.ExportFiles();
    scene.FinishImport();
    REQUIRE(scene.ReadImage("Out.png", written));
    CHECK(TransferScene::IsSame(written, layer));
}

// region이 있는 지형은 칸마다 파일 하나다. 다시 붙이면 지형 전체를 읽은 것과 같고, 넣으면 바뀌는
// 것이 없다. 뒤집어 쓴 파일은 뒤집어 읽는다.
TEST(TerrainTransferMode_ExportRegions) {
    AssetEnv env;
    REQUIRE(env.Ready());
    TransferScene scene(env);
    REQUIRE(scene.StartTransfer(env) && scene.Divide(1));
    TerrainEditMode& mode = *scene.Mode();
    // 타일마다 값이 다르게 한다.
    REQUIRE(scene.WriteImage("Peak.png", TransferScene::Pattern(TransferTestExtent)));
    REQUIRE(scene.Choose("Peak.png"));
    scene.Import();
    const TerrainHeightImage layer = scene.Layer();
    mode.SetExporting(true);
    mode.ChooseExportFile(scene.folder.Path("Out"));
    REQUIRE(mode.CanExportFiles());
    mode.ExportFiles();
    scene.FinishImport();
    CHECK(scene.ShowsNotice(ui::NoticeKind::Info,
                            TerrainExportedText("Out_x0_y0.png", TransferTestTiles)));
    CHECK(!scene.HasFile("Out.png") && scene.HasFile("Out_x2_y1.png") &&
          !scene.HasFile("Out_x3_y0.png") && !scene.HasFile("Out_x0_y2.png"));
    TerrainHeightImage part;
    REQUIRE(scene.ReadImage("Out_x0_y0.png", part));
    CHECK((part.size == TerrainFileSize{7, 7}));
    REQUIRE(scene.ReadImage("Out_x2_y1.png", part));
    CHECK((part.size == TerrainFileSize{8, 8}));
    CHECK(part.values[0] == TransferScene::PatternHeight(IntVec2(14, 7)));
    TerrainHeightImage joined;
    REQUIRE(scene.ReadImage("Out_x<x>_y<y>.png", joined));
    CHECK(TransferScene::IsSame(joined, layer));

    const usize level = scene.Level().UndoCount();
    mode.SetExporting(false);
    REQUIRE(scene.Choose("Out_x<x>_y<y>.png"));
    scene.Import();
    CHECK(scene.ShowsNotice(ui::NoticeKind::Info, TerrainImportUnchangedText()));
    CHECK(scene.Level().UndoCount() == level);

    // 쓴 타일을 골라도 그 묶음의 이름이다. 세로 번호만 뒤집힌다.
    mode.SetExporting(true);
    mode.ChooseExportFile(scene.folder.Path("Flip_x1_y0.png"));
    REQUIRE(scene.SetFlag(TransferTestFlipField, true) && mode.CanExportFiles());
    mode.ExportFiles();
    scene.FinishImport();
    CHECK(!scene.HasFile("Flip_x1_y0_x0_y0.png"));
    REQUIRE(scene.ReadImage("Flip_x2_y0.png", part));
    CHECK((part.size == TerrainFileSize{8, 8}));
    REQUIRE(scene.ReadImage("Flip_x<x>_y<y>.png", joined, true));
    CHECK(TransferScene::IsSame(joined, layer));
    REQUIRE(scene.ReadImage("Flip_x<x>_y<y>.png", joined));
    CHECK(!TransferScene::IsSame(joined, layer));

    // 격자를 키우면 앞서 쓴 타일이 남는다. 지우지 않고 알린다.
    REQUIRE(scene.SetFlag(TransferTestFlipField, false) && scene.Divide(2));
    mode.ChooseExportFile(scene.folder.Path("Out.png"));
    REQUIRE(mode.CanExportFiles());
    mode.ExportFiles();
    scene.FinishImport();
    CHECK(scene.ShowsNotice(ui::NoticeKind::Warning, TerrainExportLeftoverText("Out_x2_y0.png")));
    CHECK(scene.HasFile("Out_x2_y0.png") && mode.CanExportFiles());
    REQUIRE(scene.ReadImage("Out_x1_y0.png", part));
    CHECK((part.size == TerrainFileSize{8, 15}));

    // 파일 하나로 쓰기와, region이 없는 지형이다.
    REQUIRE(scene.SetFlag(TransferTestSingleField, true));
    mode.ChooseExportFile(scene.folder.Path("One.png"));
    REQUIRE(mode.CanExportFiles());
    mode.ExportFiles();
    scene.FinishImport();
    CHECK(scene.ShowsNotice(ui::NoticeKind::Info, TerrainExportedText("One.png")));
    REQUIRE(scene.ReadImage("One.png", joined));
    CHECK(TransferScene::IsSame(joined, layer));
    REQUIRE(scene.SetFlag(TransferTestSingleField, false) && scene.Divide(0));
    mode.ChooseExportFile(scene.folder.Path("Plain.png"));
    REQUIRE(mode.CanExportFiles());
    mode.ExportFiles();
    scene.FinishImport();
    REQUIRE(scene.ReadImage("Plain.png", joined));
    CHECK(TransferScene::IsSame(joined, layer));
}

// 쓸 수 없는 파일과 편집할 수 없을 때는 단추가 꺼진다. 쓰지 못한 까닭은 알림이 보인다.
TEST(TerrainTransferMode_ExportRefusals) {
    AssetEnv env;
    REQUIRE(env.Ready());
    TransferScene scene(env);
    TestGate arrived;
    TestGate proceed;
    REQUIRE(scene.StartTransfer(env));
    TerrainEditMode& mode = *scene.Mode();
    TerrainFileFormatRegistry& formats = scene.tools.setup.service.FileFormats();
    auto format =
        SharedPtr<import_support::GatedWriteFormat>::TryMake(env.allocator, arrived, proceed);
    REQUIRE(format && formats.AddHeight(format.Value()));
    mode.SetExporting(true);
    mode.ChooseExportFile(scene.folder.Path("Out.txt"));
    CHECK(!mode.CanExportFiles());
    CHECK(scene.ShowsNotice(ui::NoticeKind::Warning,
                            TerrainExportProblemText(TerrainExportProblem::UnknownFormat)));
    mode.ExportFiles();
    CHECK(!mode.NeedsTick());

    mode.ChooseExportFile(scene.folder.Path("Bad.held"));
    REQUIRE(mode.CanExportFiles() && !mode.TransferNotice());
    scene.block = EditorModeBlock::Tryout;
    CHECK(!mode.CanExportFiles());
    scene.block = EditorModeBlock::None;
    mode.ExportFiles();
    scene.FinishImport();
    CHECK(scene.ShowsNotice(ui::NoticeKind::Error,
                            Text::FromValue(import_support::GatedWriteFormat::Problem)));
    CHECK(mode.CanExportFiles());

    // 파일을 비우면 알림도 없다.
    mode.ChooseExportFile({});
    CHECK(!mode.CanExportFiles() && !mode.TransferNotice());
    formats.RemoveHeight(*format.Value());
}

// 쓰는 동안 단추가 꺼지고, 도구를 바꾸면 결과를 알리지 않는다. 모드를 끝내면 다 쓸 때까지 기다린다.
TEST(TerrainTransferMode_LeavesWhileWriting) {
    AssetEnv env;
    REQUIRE(env.Ready());
    TransferScene scene(env);
    TestGate arrived;
    TestGate proceed;
    REQUIRE(scene.StartTransfer(env));
    const import_support::OpenWriteGateOnExit guard{proceed};
    TerrainEditMode& mode = *scene.Mode();
    TerrainFileFormatRegistry& formats = scene.tools.setup.service.FileFormats();
    auto format =
        SharedPtr<import_support::GatedWriteFormat>::TryMake(env.allocator, arrived, proceed);
    REQUIRE(format && formats.AddHeight(format.Value()));
    mode.SetExporting(true);
    mode.ChooseExportFile(scene.folder.Path("Slow.held"));
    REQUIRE(mode.CanExportFiles());
    mode.ExportFiles();
    arrived.Wait();
    CHECK(mode.NeedsTick() && !mode.CanExportFiles());
    CHECK(scene.ShowsNotice(ui::NoticeKind::Info, TerrainExportingText("Slow.held")));
    REQUIRE(mode.SetTool(TerrainToolKind::Select));
    proceed.Open();
    scene.FinishImport();
    REQUIRE(mode.SetTool(TerrainToolKind::ImportExport) && mode.IsExporting());
    CHECK(!mode.TransferNotice() && mode.CanExportFiles());

    // 끝까지 쓴 파일이 남는다.
    const TerrainHeightImage layer = scene.Layer();
    mode.ChooseExportFile(scene.folder.Path("Left.png"));
    REQUIRE(mode.CanExportFiles());
    mode.ExportFiles();
    REQUIRE(scene.modes.Activate(editor::SelectionModeId));
    TerrainHeightImage written;
    REQUIRE(scene.ReadImage("Left.png", written));
    CHECK(TransferScene::IsSame(written, layer));
    formats.RemoveHeight(*format.Value());
}

// 읽은 파일의 사각형과, 파일 밖으로 나온 component의 테두리를 그린다.
TEST(TerrainTransferMode_DrawsPlacement) {
    AssetEnv env;
    REQUIRE(env.Ready());
    TransferScene scene(env);
    REQUIRE(scene.StartTransfer(env));
    TerrainEditMode& mode = *scene.Mode();
    const auto count = [&](uint32 color) noexcept {
        editor::SceneViewElements elements(env.allocator);
        CHECK(mode.AppendElements(*scene.view, elements));
        int32 found = 0;
        for (const render::RenderSimpleLine& line :
             elements.Lines(render::RenderDepthGroup::Foreground)) {
            found += line.color == color ? 1 : 0;
        }

        return found;
    };
    CHECK(count(TerrainPreviewColors::Corner) == 0);
    REQUIRE(scene.WriteImage("Peak.png", TransferScene::Pattern(TransferTestSmall)));
    REQUIRE(scene.Choose("Peak.png"));
    CHECK(count(TerrainPreviewColors::Corner) > 0);

    // 3×2 component에서 파일은 첫 칸만 덮는다. 나머지 다섯 칸의 변은 모두 15개다.
    CHECK(count(TerrainPreviewColors::Outside) == 15);
    REQUIRE(scene.SetTransform(TerrainImportTransform::Resample));
    CHECK(count(TerrainPreviewColors::Outside) == 0 && count(TerrainPreviewColors::Corner) > 0);
    mode.SetExporting(true);
    CHECK(count(TerrainPreviewColors::Corner) == 0);
}

} // namespace rocks::test::terrain_editor::transfer_mode_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
