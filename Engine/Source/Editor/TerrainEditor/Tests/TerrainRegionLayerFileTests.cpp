// Copy/Paste 상자의 weight 파일 시험이다(Docs/Design/Terrain 8.10.6절 TN8e4 — 에디터 데이터
// 빌드): 왕복과 붙이기, 크기, 빠진 파일, 읽는 동안의 변경, 저장 창의 차례와 취소, 묻는 동안 바뀐
// 복사본, 쓸 수 없는 파일, 패널의 줄.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <Core/Text/Path.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorViewport/Modes/EditorModeCall.h>
#include <EditorViewport/Modes/EditorModeManager.h>
#include <Object/AssetId.h>
#include <TerrainEditor/Tools/TerrainLayerFileSet.h>
#include <TerrainEditor/Tools/TerrainLayerFileSettings.h>
#include <TerrainTools/Edit/TerrainDiscardChangeSink.h>
#include <TerrainTools/Files/TerrainFileFormatRegistry.h>
#include <TerrainTools/Region/TerrainRegionClip.h>
#include <TerrainTools/Region/TerrainRegionText.h>
#include <TerrainTools/World/TerrainTargetLayerOps.h>
#include <TestSupport/Test.h>
#include <TestSupport/TestGate.h>
#include <ToolElements/PropertyGrid/PropertyGridItem.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Controls/CheckBox.h>

#include "../Private/Import/TerrainLayerFileName.h"
#include "../Private/Import/TerrainRegionExport.h"
#include "../Private/Import/TerrainTransferSelection.h"
#include "../Private/Layers/TerrainPaintLayerEditing.h"
#include "../Private/Mode/TerrainEditText.h"
#include "../Private/Panel/TerrainPanelLayout.h"
#include "TerrainLayerTransferTestSupport.h"

namespace rocks::test::terrain_editor::region_layer_file_tests_file {

using namespace layer_transfer_support;

namespace {

// 처음 상자(정점 7–14 × 4–11)의 안쪽 정점이다.
constexpr IntVec2 RegionLayerVertex(10, 7);
constexpr uint8 RegionLayerWeight = 200;
constexpr uint32 RegionLayerFirst = 3;

// 저장 창이 물은 것이다.
struct RegionLayerAsk {
    String folder{TerrainAllocator()};
    String name{TerrainAllocator()};
    AssetId layerInfo;
};

struct RegionLayerScene : LayerTransferScene {
    using LayerTransferScene::LayerTransferScene;

    bool StartRegion(AssetEnv& env) noexcept {
        assets.assets = &Session();
        return folder.created && StartLayers(env) && Mode()->SetTool(TerrainToolKind::CopyPaste) &&
               Settle();
    }

    void ImportRegion() noexcept {
        Mode()->ImportRegionFile();
        FinishImport();
    }

    static SharedPtr<const TerrainRegionClip> Clip() noexcept {
        auto clip = TerrainRegionText::Read(ModeTestClipboard().View());
        return clip ? Move(clip.Value()) : SharedPtr<const TerrainRegionClip>();
    }

    static TerrainWeightImage FlatWeights(const TerrainFileSize& size, uint8 weight) noexcept {
        TerrainWeightImage image = Weights(size, 0);
        for (uint8& value : image.values) {
            value = weight;
        }

        return image;
    }

    bool Paste() noexcept {
        {
            EditorModeCall call(modes);
            call.Mode()->RunEditCommand(editor::EditorModeEdit::Paste, *host);
        }

        return Settle();
    }

    int32 WeightAt(const AssetId& layerInfo) noexcept {
        const TerrainWeightImage image = LayerWeights(layerInfo);
        return image.values[static_cast<usize>(RegionLayerVertex.y * image.size.width +
                                               RegionLayerVertex.x)];
    }

    bool HasRegionLayerFile(StringView layer, TerrainLayerFileSet set) noexcept {
        bool hasFile = false;
        WithSettings([&](const TerrainToolSettings& settings) noexcept {
            hasFile = settings.FindLayerFile(layer, set) != nullptr;
        });
        return hasFile;
    }

    // 높이와 풀의 파일을 써서 상자에 넣는다.
    bool ImportGrass() noexcept {
        if (!WriteImage("Peak.png", Pattern(TransferTestExtent)) ||
            !WriteWeights("Grass.png", Weights(TransferTestExtent, RegionLayerFirst))) {
            return false;
        }

        Mode()->ChooseRegionFile(folder.Path("Peak.png"));
        ChooseLayer("Grass", "Grass.png");
        ImportRegion();
        return Mode()->HasCopiedRegion();
    }

    // 저장 창 대신 asks에 적는다.
    bool StartPanel() noexcept {
        if (!MakePanel() || !Update()) {
            return false;
        }

        panel->Layout()->SetOnSaveRegion(
            Delegate<void(StringView, const TerrainRegionExport::Item&)>::CreateLambda(
                [this](StringView from, const TerrainRegionExport::Item& item) noexcept {
                    RegionLayerAsk ask;
                    ask.layerInfo = item.layerInfo;
                    CHECK(ask.folder.TryAssign(from) && ask.name.TryAssign(item.name.View()));
                    CHECK(asks.TryPushBack(Move(ask)));
                }));
        return true;
    }

    // 단추를 누른다. 물은 것은 처음부터 다시 적는다.
    void PressExport() noexcept {
        asks.Clear();
        const SharedPtr<ui::Element> cell = MakeCell("RegionFileActions");
        auto* save = Part<ui::Button>(cell, 1);
        CHECK(save != nullptr && save->IsEnabled());
        if (save != nullptr) {
            PressElement(*save);
        }
    }

    bool HasFile(StringView name) noexcept {
        TerrainWeightImage image;
        return ReadWeights(name, image);
    }

    Array<RegionLayerAsk> asks{TerrainAllocator()};
};

} // namespace

// 파일의 값이 그대로 복사본에 들고, 다시 쓰면 같다. 고른 파일은 Import/Export 도구의 것과 따로다.
TEST(TerrainRegionLayerFile_RoundTrip) {
    AssetEnv env;
    REQUIRE(env.Ready());
    RegionLayerScene scene(env);
    REQUIRE(scene.StartRegion(env));
    TerrainEditMode& mode = *scene.Mode();
    const TerrainHeightImage heights = RegionLayerScene::Pattern(TransferTestExtent);
    const TerrainWeightImage grass =
        RegionLayerScene::Weights(TransferTestExtent, RegionLayerFirst);
    REQUIRE(scene.WriteImage("Peak.png", heights) && scene.WriteWeights("Grass.png", grass));
    REQUIRE(scene.WriteWeights("Zero.r8", RegionLayerScene::FlatWeights(TransferTestExtent, 0)));
    mode.ChooseRegionFile(scene.folder.Path("Peak.png"));
    scene.ChooseLayer("Grass", "Grass.png");
    scene.ChooseLayer("Rock", "Zero.r8");
    CHECK(scene.HasRegionLayerFile("Grass", TerrainLayerFileSet::Region));
    CHECK(!scene.HasRegionLayerFile("Grass", TerrainLayerFileSet::Transfer));
    REQUIRE(mode.CanImportRegionFile() && !mode.RegionFileNotice());
    const usize undo = scene.Settings().UndoCount();
    scene.ImportRegion();
    CHECK(scene.ShowsRegion(ui::NoticeKind::Info, TerrainImportedText("Peak.png", 3)));
    CHECK(scene.Settings().UndoCount() == undo);

    const SharedPtr<const TerrainRegionClip> clip = RegionLayerScene::Clip();
    REQUIRE(clip && clip->layers.Size() == 2);
    CHECK(clip->layers[0].layerInfo == OpsGrass && clip->layers[1].layerInfo == OpsRock);
    // 모두 0이어도 복사본의 layer다.
    CHECK(clip->layers[1].weights.IsEmpty());

    // 칠이 없는 layer는 묻지 않는다.
    scene.StartRegionExport("Out", "OutGrass");
    CHECK(scene.ShowsRegion(ui::NoticeKind::Info, TerrainExportingText("Out.png", 2)));
    scene.FinishImport();
    CHECK(scene.ShowsRegion(ui::NoticeKind::Info, TerrainExportedText("Out.png", 2)));
    TerrainHeightImage writtenHeights;
    TerrainWeightImage written;
    REQUIRE(scene.ReadImage("Out.png", writtenHeights) &&
            scene.ReadWeights("OutGrass.png", written));
    CHECK(RegionLayerScene::IsSame(writtenHeights, heights));
    CHECK(RegionLayerScene::IsSameWeights(written, grass));

    // 한 번의 undo가 한 줄을 되돌린다. 레벨은 바뀌지 않았다.
    REQUIRE(scene.Settings().Undo());
    CHECK(mode.HasLayerFile("Rock"));
    REQUIRE(scene.Settings().Undo());
    CHECK(!mode.HasLayerFile("Rock") && mode.HasLayerFile("Grass"));
}

// 체크한 layer만 붙는다. 모두 0인 파일은 그 layer를 지운다.
TEST(TerrainRegionLayerFile_Pastes) {
    AssetEnv env;
    REQUIRE(env.Ready());
    RegionLayerScene scene(env);
    REQUIRE(scene.StartRegion(env));
    TerrainEditMode& mode = *scene.Mode();
    REQUIRE(scene.WriteImage("Flat.png", RegionLayerScene::Flat(TransferTestSmall, 32768)));
    REQUIRE(scene.WriteWeights(
                "Full.png", RegionLayerScene::FlatWeights(TransferTestSmall, RegionLayerWeight)) &&
            scene.WriteWeights("Zero.png", RegionLayerScene::FlatWeights(TransferTestSmall, 0)));
    mode.ChooseRegionFile(scene.folder.Path("Flat.png"));
    scene.ChooseLayer("Grass", "Full.png");
    scene.ChooseLayer("Rock", "Full.png");
    scene.ImportRegion();
    REQUIRE(scene.Paste());
    CHECK(scene.WeightAt(OpsGrass) == RegionLayerWeight);
    CHECK(scene.WeightAt(OpsRock) == RegionLayerWeight);

    mode.SetLayerFileSelected("Grass", false);
    scene.ChooseLayer("Rock", "Zero.png");
    scene.ImportRegion();
    REQUIRE(scene.Paste());
    CHECK(scene.WeightAt(OpsGrass) == RegionLayerWeight);
    CHECK(scene.WeightAt(OpsRock) == 0);
}

// 이름만 있는 칠 layer는 붙일 때 이름이 같은 layer info로 채운다. 채우기와 칠은 undo 하나다. 이미
// layer info가 있는 layer는 그대로다.
TEST(TerrainRegionLayerFile_PasteFillsEmptyLayer) {
    AssetEnv env;
    REQUIRE(env.Ready());
    RegionLayerScene scene(env);
    REQUIRE(scene.StartRegion(env));
    TerrainEditMode& mode = *scene.Mode();
    const AssetId made = mode.PaintLayers().CreateLayerInfo(scene.PaintName("Bare"));
    REQUIRE(!made.IsNull());
    REQUIRE(scene.WriteImage("Flat.png", RegionLayerScene::Flat(TransferTestSmall, 32768)));
    REQUIRE(scene.WriteWeights(
        "Full.png", RegionLayerScene::FlatWeights(TransferTestSmall, RegionLayerWeight)));
    mode.ChooseRegionFile(scene.folder.Path("Flat.png"));
    scene.ChooseLayer("Bare", "Full.png");
    scene.ChooseLayer("Rock", "Full.png");
    scene.ImportRegion();
    REQUIRE(mode.HasCopiedRegion());

    // 에셋은 남고 layer만 빈 지형이 된다.
    REQUIRE(scene.Level().Undo());
    REQUIRE(scene.InfoOf("Bare").IsNull());
    const usize undo = scene.Level().UndoCount();
    REQUIRE(scene.Paste());
    CHECK(scene.InfoOf("Bare") == made && scene.InfoOf("Rock") == OpsRock);
    CHECK(scene.WeightAt(made) == RegionLayerWeight);
    CHECK(scene.WeightAt(OpsRock) == RegionLayerWeight);
    CHECK(scene.Level().UndoCount() == undo + 1);

    REQUIRE(scene.Level().Undo());
    CHECK(scene.InfoOf("Bare").IsNull());
}

// 높이와 크기가 다르거나 읽지 못하면 가진 복사본이 그대로고, 그 파일의 이름을 알린다.
TEST(TerrainRegionLayerFile_KeepsClipOnError) {
    AssetEnv env;
    REQUIRE(env.Ready());
    RegionLayerScene scene(env);
    TestGate arrived;
    TestGate proceed;
    REQUIRE(scene.StartRegion(env));
    TerrainEditMode& mode = *scene.Mode();
    TerrainFileFormatRegistry& formats = scene.tools.setup.service.FileFormats();
    auto format = SharedPtr<GatedWeightFormat>::TryMake(env.allocator, arrived, proceed,
                                                        TransferTestExtent, LayerTestWeight);
    REQUIRE(format && formats.AddWeight(format.Value()));
    REQUIRE(scene.ImportGrass());
    const Guid before = RegionLayerScene::Clip()->id;
    REQUIRE(scene.WriteWeights("Small.png",
                               RegionLayerScene::Weights(TransferTestSmall, RegionLayerFirst)));
    REQUIRE(scene.folder.Write("Bad.hold", 1));
    scene.ChooseLayer("Rock", "Small.png");
    scene.ImportRegion();
    CHECK(scene.ShowsRegion(
        ui::NoticeKind::Error,
        TerrainFileReasonText("Small.png",
                              TerrainImportMismatchText(TransferTestSmall, TransferTestExtent))));
    scene.ChooseLayer("Rock", "Bad.hold");
    scene.ImportRegion();
    CHECK(scene.ShowsRegion(
        ui::NoticeKind::Error,
        TerrainFileReasonText("Bad.hold", Text::FromValue(GatedWeightFormat::Problem))));
    REQUIRE(RegionLayerScene::Clip());
    CHECK(RegionLayerScene::Clip()->id == before && mode.HasCopiedRegion());

    // 하나를 쓰지 못해도 나머지는 쓴다.
    scene.StartRegionExport("Out.png", "Bad.hold");
    scene.FinishImport();
    CHECK(scene.ShowsRegion(ui::NoticeKind::Error, Text::FromValue(GatedWeightFormat::Problem)));
    TerrainHeightImage written;
    CHECK(scene.ReadImage("Out.png", written));
    formats.RemoveWeight(*format.Value());
}

// 체크한 것이 모두 파일을 가져야 한다. 까닭은 체크한 것이 있을 때만 알린다.
TEST(TerrainRegionLayerFile_NeedsEveryFile) {
    AssetEnv env;
    REQUIRE(env.Ready());
    RegionLayerScene scene(env);
    REQUIRE(scene.StartRegion(env));
    TerrainEditMode& mode = *scene.Mode();
    CHECK(!mode.CanImportRegionFile() && !mode.RegionFileNotice());
    mode.SetLayerFileSelected("Grass", true);
    CHECK(!mode.CanImportRegionFile());
    CHECK(scene.ShowsRegion(ui::NoticeKind::Info, TerrainRegionMissingFileText()));

    mode.ChooseRegionFile(scene.folder.Path("Peak.png"));
    CHECK(!mode.CanImportRegionFile());
    CHECK(scene.ShowsRegion(ui::NoticeKind::Info, TerrainRegionMissingFileText()));
    mode.ChooseLayerFile("Grass", scene.folder.Path("Grass.png"));
    CHECK(mode.CanImportRegionFile() && !mode.RegionFileNotice());

    // 높이는 언제나 있어야 한다.
    mode.ChooseRegionFile({});
    CHECK(!mode.CanImportRegionFile());
    CHECK(scene.ShowsRegion(ui::NoticeKind::Info, TerrainRegionMissingFileText()));
    // 체크하지 않은 줄의 파일은 쓰지 않는다.
    mode.SetLayerFileSelected("Grass", false);
    CHECK(!mode.CanImportRegionFile() && !mode.RegionFileNotice());
}

// 누른 때의 파일을 읽는다. 읽는 동안 도구를 바꾸면 버린다.
TEST(TerrainRegionLayerFile_ChangesWhileReading) {
    AssetEnv env;
    REQUIRE(env.Ready());
    RegionLayerScene scene(env);
    REQUIRE(scene.StartRegion(env));
    TerrainEditMode& mode = *scene.Mode();
    REQUIRE(scene.WriteImage("Peak.png", RegionLayerScene::Pattern(TransferTestExtent)) &&
            scene.WriteWeights("Grass.png",
                               RegionLayerScene::Weights(TransferTestExtent, RegionLayerFirst)));
    mode.ChooseRegionFile(scene.folder.Path("Peak.png"));
    scene.ChooseLayer("Grass", "Grass.png");
    mode.ImportRegionFile();
    CHECK(!mode.CanImportRegionFile() && !mode.CanExportRegionFile());
    mode.ChooseLayerFile("Grass", scene.folder.Path("Missing.png"));
    mode.SetLayerFileSelected("Grass", false);
    scene.FinishImport();
    const SharedPtr<const TerrainRegionClip> clip = RegionLayerScene::Clip();
    REQUIRE(clip && clip->layers.Size() == 1);
    CHECK(clip->layers[0].layerInfo == OpsGrass && !clip->layers[0].weights.IsEmpty());

    mode.ClearCopiedRegion();
    mode.SetLayerFileSelected("Grass", true);
    mode.ChooseLayerFile("Grass", scene.folder.Path("Grass.png"));
    mode.ImportRegionFile();
    REQUIRE(mode.SetTool(TerrainToolKind::Smooth));
    scene.FinishImport();
    CHECK(!mode.HasCopiedRegion() && !mode.RegionFileNotice());
}

// 겹치는 파일과 모르는 형식은 하나도 쓰지 않는다.
TEST(TerrainRegionLayerFile_ExportProblems) {
    AssetEnv env;
    REQUIRE(env.Ready());
    RegionLayerScene scene(env);
    REQUIRE(scene.StartRegion(env) && scene.ImportGrass());
    TerrainEditMode& mode = *scene.Mode();
    scene.StartRegionExport("Out", "out.PNG");
    CHECK(!mode.NeedsTick());
    CHECK(scene.ShowsRegion(ui::NoticeKind::Warning,
                            TerrainExportProblemText(TerrainExportProblem::Clash)));
    scene.StartRegionExport("Out", "Grass.txt");
    CHECK(!mode.NeedsTick());
    CHECK(scene.ShowsRegion(ui::NoticeKind::Warning,
                            TerrainExportProblemText(TerrainExportProblem::UnknownFormat)));
    CHECK(!scene.HasFile("Out.png"));
}

// 높이, 칠 layer의 차례로 묻는다. 다음 창은 앞에서 고른 폴더에서 연다. 취소하면 쓰지 않는다.
TEST(TerrainRegionLayerFile_AsksInOrder) {
    AssetEnv env;
    REQUIRE(env.Ready());
    RegionLayerScene scene(env);
    REQUIRE(scene.StartRegion(env) && scene.ImportGrass() && scene.StartPanel());
    TerrainEditMode& mode = *scene.Mode();
    TerrainPanelLayout& layout = *scene.panel->Layout();
    scene.PressExport();
    REQUIRE(scene.asks.Size() == 1);
    CHECK(scene.asks[0].layerInfo.IsNull());
    layout.ExportRegion(scene.folder.Path("Canceled.png"));
    REQUIRE(scene.asks.Size() == 2);
    CHECK(scene.asks[1].layerInfo == OpsGrass && scene.asks[1].name.View() == "Grass");
    const auto folder = Path::Directory(scene.folder.Path("Canceled.png"));
    REQUIRE(folder);
    CHECK(scene.asks[1].folder.View() == folder.Value());
    CHECK(!mode.NeedsTick());

    // 두 번째 창을 취소하고 다시 누르면 높이부터 묻는다.
    scene.PressExport();
    REQUIRE(scene.asks.Size() == 1);
    CHECK(scene.asks[0].layerInfo.IsNull());
    layout.ExportRegion(scene.folder.Path("Out.png"));
    layout.ExportRegion(scene.folder.Path("OutGrass.png"));
    CHECK(scene.asks.Size() == 2 && mode.NeedsTick());
    scene.FinishImport();
    TerrainWeightImage written;
    REQUIRE(scene.HasFile("Out.png") && scene.ReadWeights("OutGrass.png", written));
    CHECK(RegionLayerScene::IsSameWeights(
        written, RegionLayerScene::Weights(TransferTestExtent, RegionLayerFirst)));
    CHECK(!scene.HasFile("Canceled.png"));

    // 끝난 뒤의 답은 쓰지 않는다.
    layout.ExportRegion(scene.folder.Path("Late.png"));
    CHECK(!mode.NeedsTick() && scene.asks.Size() == 2);
}

// 묻는 동안 복사본이 바뀌면 알리고, 도구가 바뀌면 말없이 버린다.
TEST(TerrainRegionLayerFile_ChangesWhileAsking) {
    AssetEnv env;
    REQUIRE(env.Ready());
    RegionLayerScene scene(env);
    REQUIRE(scene.StartRegion(env) && scene.ImportGrass() && scene.StartPanel());
    TerrainEditMode& mode = *scene.Mode();
    TerrainPanelLayout& layout = *scene.panel->Layout();
    scene.PressExport();
    layout.ExportRegion(scene.folder.Path("Out.png"));
    scene.ImportRegion();
    REQUIRE(mode.HasCopiedRegion());
    layout.ExportRegion(scene.folder.Path("OutGrass.png"));
    CHECK(!mode.NeedsTick());
    CHECK(scene.ShowsRegion(ui::NoticeKind::Warning, TerrainRegionExportChangedText()));

    scene.PressExport();
    layout.ExportRegion(scene.folder.Path("Out.png"));
    REQUIRE(mode.SetTool(TerrainToolKind::Smooth));
    layout.ExportRegion(scene.folder.Path("OutGrass.png"));
    scene.FinishImport();
    CHECK(!mode.RegionFileNotice());
    CHECK(!scene.HasFile("Out.png") && !scene.HasFile("OutGrass.png"));
}

// 다음을 묻기 전에 복사본을 본다. 창이 답하기 전에 다시 눌러도 차례는 그대로다.
TEST(TerrainRegionLayerFile_ChecksBetweenAsks) {
    AssetEnv env;
    REQUIRE(env.Ready());
    RegionLayerScene scene(env);
    REQUIRE(scene.StartRegion(env) && scene.ImportGrass() && scene.StartPanel());
    TerrainEditMode& mode = *scene.Mode();
    TerrainPanelLayout& layout = *scene.panel->Layout();
    scene.PressExport();
    scene.ImportRegion();
    REQUIRE(mode.HasCopiedRegion() && scene.asks.Size() == 1);
    layout.ExportRegion(scene.folder.Path("Out.png"));
    CHECK(scene.asks.Size() == 1 && !mode.NeedsTick());
    CHECK(scene.ShowsRegion(ui::NoticeKind::Warning, TerrainRegionExportChangedText()));

    scene.PressExport();
    layout.ExportRegion(scene.folder.Path("Out.png"));
    REQUIRE(scene.asks.Size() == 2);
    layout.SetIsSavingRegion(Delegate<bool()>::CreateLambda([]() noexcept { return true; }));
    scene.PressExport();
    CHECK(scene.asks.IsEmpty());
    layout.ExportRegion(scene.folder.Path("OutGrass.png"));
    CHECK(mode.NeedsTick());
    scene.FinishImport();
    CHECK(scene.HasFile("Out.png") && scene.HasFile("OutGrass.png"));
}

// 읽는 동안 모드를 끝내면 버린다.
TEST(TerrainRegionLayerFile_StopsWithMode) {
    AssetEnv env;
    REQUIRE(env.Ready());
    RegionLayerScene scene(env);
    REQUIRE(scene.StartRegion(env));
    REQUIRE(scene.WriteImage("Peak.png", RegionLayerScene::Pattern(TransferTestExtent)) &&
            scene.WriteWeights("Grass.png",
                               RegionLayerScene::Weights(TransferTestExtent, RegionLayerFirst)));
    scene.Mode()->ChooseRegionFile(scene.folder.Path("Peak.png"));
    scene.ChooseLayer("Grass", "Grass.png");
    scene.Mode()->ImportRegionFile();
    REQUIRE(scene.modes.Activate(editor::SelectionModeId));
    REQUIRE(scene.modes.Activate(TerrainEditMode::Id));
    CHECK(!RegionLayerScene::Clip());
    CHECK(!scene.Mode()->HasCopiedRegion() && !scene.Mode()->RegionFileNotice());
}

// 같은 layer info를 쓰는 두 줄은 함께 넣을 수 없다. layer info가 없는 줄은 겹친 것이 아니다.
TEST(TerrainRegionLayerFile_SharedLayerInfo) {
    TerrainTransferSelection selection;
    for (const AssetId& layerInfo : {OpsGrass, AssetId{}, AssetId{}, OpsRock}) {
        TerrainTransferSelection::Layer layer;
        layer.layerInfo = layerInfo;
        REQUIRE(selection.layers.TryPushBack(Move(layer)));
    }

    CHECK(!selection.HasSharedLayerInfo());
    selection.layers[1].layerInfo = OpsRock;
    CHECK(selection.HasSharedLayerInfo());
}

// 저장 창의 처음 이름에는 파일 이름에 쓸 수 없는 글자가 없다.
TEST(TerrainRegionLayerFile_FileName) {
    constexpr usize NameBytes = 64;
    AssetEnv env;
    StringBuilder<NameBytes> name(env.allocator);
    REQUIRE(AppendTerrainLayerFileName("Snow/Ice: \"\xEB\x88\x88\"\n?.png", name));
    CHECK(name.View() == "Snow_Ice_ _\xEB\x88\x88___.png");
}

// 이름은 지형의 목록에서 찾고, 목록에 없으면 에셋의 이름이다.
TEST(TerrainRegionLayerFile_Names) {
    AssetEnv env;
    REQUIRE(env.Ready());
    RegionLayerScene scene(env);
    REQUIRE(scene.StartRegion(env));
    TerrainEditMode& mode = *scene.Mode();
    REQUIRE(scene.WriteWeights("Holes.png", RegionLayerScene::FlatWeights(TransferTestExtent, 1)));
    {
        // 구멍은 화면의 이름으로 묻는다.
        Array<TerrainFileLayer> layers(env.allocator);
        REQUIRE(mode.CollectFileLayers(layers) && layers.Size() == 4);
        REQUIRE(layers[3].IsVisibility());
        scene.ChooseLayer(layers[3].text.View(), "Holes.png");
    }

    REQUIRE(scene.ImportGrass());
    TerrainRegionExport wanted;
    REQUIRE(mode.CollectRegionExport(wanted) && wanted.items.Size() == 3);
    CHECK(wanted.items[1].name.View() == "Grass");
    CHECK(wanted.items[2].name.View() == TerrainFileLayer::VisibilityName);

    // 이름을 바꾸면 layer info가 떨어져 목록에서 찾지 못한다.
    REQUIRE(scene.Layers().Rename(scene.PaintName("Grass"), "Meadow") && scene.Settle());
    REQUIRE(mode.CollectRegionExport(wanted) && wanted.items.Size() == 3);
    CHECK(wanted.items[1].name.View() == "Grass");

    // 목록의 이름이 에셋의 이름보다 먼저다. 편집 명령은 이름이 다른 에셋을 받지 않는다.
    {
        auto unrecorded = scene.tools.setup.History().BeginUnrecorded();
        TerrainDiscardChangeSink sink;
        REQUIRE(unrecorded);
        auto assigned =
            SetTerrainTargetLayerInfo(scene.tools.setup.GetWorld(), scene.Info().Owner(),
                                      scene.PaintName("Meadow"), OpsGrass, sink);
        REQUIRE(assigned && assigned.Value());
    }

    REQUIRE(scene.Settle() && mode.CollectRegionExport(wanted) && wanted.items.Size() == 3);
    CHECK(wanted.items[1].name.View() == "Meadow");
}

// 상자의 줄은 상자의 값을 바꾼다.
TEST(TerrainRegionLayerFile_PanelRow) {
    AssetEnv env;
    REQUIRE(env.Ready());
    RegionLayerScene scene(env);
    REQUIRE(scene.StartRegion(env) && scene.StartPanel());
    ui::PropertyGridItem item;
    REQUIRE(scene.Rows().Describe(scene.RowKey("LayerFile0"), item));
    auto name = scene.Rows().MakeNameElement(item, scene.allocator);
    REQUIRE(name);
    auto* check = Part<ui::CheckBox>(name.Value());
    REQUIRE(check != nullptr && check->IsEnabled());
    PressElement(*check);
    REQUIRE(scene.Update());
    CHECK(check->GetState() == ui::CheckState::Checked);
    CHECK(scene.HasRegionLayerFile("Grass", TerrainLayerFileSet::Region));
    CHECK(!scene.HasRegionLayerFile("Grass", TerrainLayerFileSet::Transfer));
    CHECK(scene.ShowsRegion(ui::NoticeKind::Info, TerrainRegionMissingFileText()));
}

} // namespace rocks::test::terrain_editor::region_layer_file_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
