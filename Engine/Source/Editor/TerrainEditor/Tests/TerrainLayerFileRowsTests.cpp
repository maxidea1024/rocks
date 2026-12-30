// Import/Export 도구에서 칠 layer마다의 줄의 시험이다(Docs/Design/Terrain 8.10.6절 TN8e2 — 에디터
// 데이터 빌드): 줄의 차례, 체크 상자와 파일 칸, 오류 표시, 초기화, 목록이 바뀐 때, 찾아보기.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Base/InitializerList.h>
#include <Core/Error.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <TestSupport/Test.h>
#include <ToolElements/PropertyGrid/PropertyGridItem.h>
#include <UiCore/Element.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Controls/CheckBox.h>
#include <UiFramework/Controls/EditableText.h>
#include <UiFramework/Controls/EditableTextBox.h>
#include <UiFramework/Text/TextLabel.h>

#include "../Private/Layers/TerrainPaintLayerEditing.h"
#include "../Private/Panel/Layers/TerrainLayerThumbnail.h"
#include "../Private/Panel/TerrainFileDialog.h"
#include "TerrainLayerTransferTestSupport.h"

namespace rocks::test::terrain_editor::layer_file_rows_tests_file {

using namespace layer_transfer_support;

namespace {

struct FileRowsScene : LayerTransferScene {
    using LayerTransferScene::LayerTransferScene;

    bool StartRows(AssetEnv& env) noexcept {
        return StartLayerTransfer(env) && MakePanel() && Update();
    }

    // tag 줄의 이름 쪽을 새로 만든다. 부르는 쪽이 쥔 동안 살아 있다.
    SharedPtr<ui::Element> MakeName(StringView tag) noexcept {
        ui::PropertyGridItem item;
        const uint64 key = RowKey(tag);
        if (key == 0 || !Rows().Describe(key, item)) {
            return {};
        }

        auto made = Rows().MakeNameElement(item, allocator);
        return made ? made.Value() : SharedPtr<ui::Element>{};
    }

    bool HasReset(StringView tag) noexcept {
        ui::PropertyGridItem item;
        return Rows().Describe(RowKey(tag), item) && item.customResetVisible;
    }

    bool IsChecked(StringView layer) noexcept {
        bool isChecked = false;
        WithSettings([&](const TerrainToolSettings& settings) noexcept {
            const TerrainLayerFileSettings* file = settings.FindLayerFile(layer);
            isChecked = file != nullptr && file->isSelected;
        });
        return isChecked;
    }
};

} // namespace

TEST(TerrainLayerFileRows_FollowsList) {
    AssetEnv env;
    REQUIRE(env.Ready());
    FileRowsScene scene(env);
    REQUIRE(scene.StartRows(env));
    CHECK(scene.HasRows({{"TransferMode", "HeightmapFile", "importTransform", "importPosition",
                          "HeightmapResolution", "LayerFiles", "LayerFile0", "LayerFile1",
                          "LayerFile2", "LayerFile3", "TransferAction"}}));
    constexpr StringView Names[] = {"Grass", "Rock", "Bare", "Visibility"};
    constexpr StringView Tags[] = {"LayerFile0", "LayerFile1", "LayerFile2", "LayerFile3"};
    for (usize index = 0; index < 4; ++index) {
        const SharedPtr<ui::Element> name = scene.MakeName(Tags[index]);
        auto* label = Part<ui::TextLabel>(name);
        auto* check = Part<ui::CheckBox>(name);
        REQUIRE(label != nullptr && check != nullptr);
        CHECK(label->GetText() == Names[index]);
        CHECK(Part<TerrainLayerThumbnail>(name) != nullptr);
        // layer info가 없는 layer는 체크할 수 없다.
        CHECK(check->IsEnabled() == !(Names[index] == "Bare"));
    }

    // 목록이 바뀌면 줄도 바뀐다.
    REQUIRE(scene.Layers().Remove(scene.PaintName("Rock")) && scene.Update());
    CHECK(scene.RowKey("LayerFile3") == 0);
    const SharedPtr<ui::Element> second = scene.MakeName("LayerFile1");
    auto* label = Part<ui::TextLabel>(second);
    REQUIRE(label != nullptr);
    CHECK(label->GetText() == "Bare");
}

TEST(TerrainLayerFileRows_CheckAndFile) {
    AssetEnv env;
    REQUIRE(env.Ready());
    FileRowsScene scene(env);
    REQUIRE(scene.StartRows(env));
    TerrainEditMode& mode = *scene.Mode();
    REQUIRE(scene.WriteWeights("Grass.png", LayerTransferScene::Weights(TransferTestExtent, 3)));
    mode.SetUsesHeightmapFile(false);
    REQUIRE(scene.Update());
    const SharedPtr<ui::Element> name = scene.MakeName("LayerFile0");
    const SharedPtr<ui::Element> cell = scene.MakeCell("LayerFile0");
    const SharedPtr<ui::Element> action = scene.MakeCell("TransferAction");
    auto* check = Part<ui::CheckBox>(name);
    auto* box = Part<ui::EditableTextBox>(cell);
    auto* browse = Part<ui::Button>(cell);
    auto* button = Part<ui::Button>(action);
    REQUIRE(check != nullptr && box != nullptr && browse != nullptr && button != nullptr);
    CHECK(!box->IsEnabled() && !browse->IsEnabled() && !scene.HasReset("LayerFile0"));

    PressElement(*check);
    REQUIRE(scene.Update());
    CHECK(scene.IsChecked("Grass") && check->GetState() == ui::CheckState::Checked);
    CHECK(box->IsEnabled() && browse->IsEnabled() && scene.HasReset("LayerFile0"));
    CHECK(!button->IsEnabled());

    // 없는 파일은 줄에 까닭이 남는다.
    const auto type = [&](StringView file) noexcept {
        box->Editor().OnFocusReceived(PanelTestUser);
        CHECK(box->Editor().SetText(scene.folder.Path(file)));
        box->Editor().OnFocusLost(PanelTestUser);
        scene.FinishImport();
        CHECK(scene.Update());
    };
    type("Missing.png");
    CHECK(box->HasError() && !button->IsEnabled());
    type("Grass.png");
    CHECK(!box->HasError() && button->IsEnabled());
    CHECK(box->Editor().GetText() == scene.folder.Path("Grass.png"));

    // 가져올 파일과 내보낼 파일은 따로 보인다. 체크는 함께다.
    mode.SetExporting(true);
    REQUIRE(scene.Update());
    const SharedPtr<ui::Element> exported = scene.MakeCell("LayerFile0");
    auto* exportBox = Part<ui::EditableTextBox>(exported);
    REQUIRE(exportBox != nullptr);
    CHECK(exportBox->IsEnabled() && exportBox->Editor().GetText().IsEmpty());
    // 돌아오면 가져올 파일을 다시 연다.
    mode.SetExporting(false);
    scene.FinishImport();
    REQUIRE(scene.Update());

    // 초기화는 체크와 경로를 비운다. undo가 모두 되돌린다.
    scene.Rows().OnResetToDefault(scene.RowKey("LayerFile0"));
    REQUIRE(scene.Update());
    CHECK(!scene.IsChecked("Grass") && !scene.HasReset("LayerFile0"));
    const SharedPtr<ui::Element> cleared = scene.MakeCell("LayerFile0");
    auto* clearedBox = Part<ui::EditableTextBox>(cleared);
    REQUIRE(clearedBox != nullptr);
    CHECK(!clearedBox->IsEnabled() && clearedBox->Editor().GetText().IsEmpty());
    REQUIRE(scene.Settings().Undo());
    scene.FinishImport();
    REQUIRE(scene.Update());
    CHECK(scene.IsChecked("Grass"));
    CHECK(clearedBox->Editor().GetText() == scene.folder.Path("Grass.png"));
}

// 높이 줄의 체크 상자는 파일 칸을 켜고 끈다.
TEST(TerrainLayerFileRows_HeightmapCheck) {
    AssetEnv env;
    REQUIRE(env.Ready());
    FileRowsScene scene(env);
    REQUIRE(scene.StartRows(env));
    for (const bool isExporting : {false, true}) {
        const StringView tag = isExporting ? "HeightmapExportFile" : "HeightmapFile";
        scene.Mode()->SetExporting(isExporting);
        REQUIRE(scene.Update());
        const SharedPtr<ui::Element> name = scene.MakeName(tag);
        const SharedPtr<ui::Element> cell = scene.MakeCell(tag);
        auto* check = Part<ui::CheckBox>(name);
        auto* box = Part<ui::EditableTextBox>(cell);
        REQUIRE(check != nullptr && box != nullptr);
        CHECK(check->GetState() == ui::CheckState::Checked && box->IsEnabled());
        PressElement(*check);
        REQUIRE(scene.Update());
        CHECK(check->GetState() == ui::CheckState::Unchecked && !box->IsEnabled());
        PressElement(*check);
        REQUIRE(scene.Update());
        CHECK(check->GetState() == ui::CheckState::Checked && box->IsEnabled());
    }
}

// 타일인 칠 파일에도 세로 뒤집기가 있다. 체크를 끄면 사라진다.
TEST(TerrainLayerFileRows_TiledLayerFlips) {
    AssetEnv env;
    REQUIRE(env.Ready());
    FileRowsScene scene(env);
    REQUIRE(scene.StartRows(env));
    CHECK(scene.RowKey("flipYAxis") == 0);
    scene.ChooseLayer("Grass", "Grass_x<x>_y<y>.png");
    REQUIRE(scene.Update());
    CHECK(scene.RowKey("flipYAxis") != 0);
    scene.Mode()->SetLayerFileSelected("Grass", false);
    REQUIRE(scene.Update());
    CHECK(scene.RowKey("flipYAxis") == 0);
}

// 창에 붙지 않은 패널은 창을 열지 못한다. 고른 경로는 누른 줄의 것이 된다.
TEST(TerrainLayerFileRows_Browse) {
    AssetEnv env;
    REQUIRE(env.Ready());
    FileRowsScene scene(env);
    REQUIRE(scene.StartRows(env));
    scene.Mode()->SetLayerFileSelected("Rock", true);
    REQUIRE(scene.Update());
    const SharedPtr<ui::Element> cell = scene.MakeCell("LayerFile1");
    auto* browse = Part<ui::Button>(cell);
    REQUIRE(browse != nullptr && scene.panel->LayerFileDialog() != nullptr);
    PressElement(*browse);
    scene.panel->LayerFileDialog()->TakeFile(scene.folder.Path("Rock.png"));
    scene.FinishImport();
    REQUIRE(scene.Update());
    scene.WithSettings([&](const TerrainToolSettings& settings) noexcept {
        const TerrainLayerFileSettings* file = settings.FindLayerFile("Rock");
        REQUIRE(file != nullptr);
        CHECK(file->importFile.View() == scene.folder.Path("Rock.png"));
        CHECK(settings.FindLayerFile("Grass") == nullptr);
    });
}

} // namespace rocks::test::terrain_editor::layer_file_rows_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
