// 내보내기 창과 그것을 여는 명령, 메뉴, 알림의 시험이다(Docs/Design/Foliage 21.7절).
#include "../../../../../../Source/Developer/ToolElements/Tests/DialogTestBench.h"
#include "PlantGraphEditorTestSupport.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <Base/Compiler.h>
#include <ObjectSerialization/StructRecord.h>
#include <PlantGraph/Nodes/PlantExportSettings.generated.h>
#include <PlantGraph/Nodes/PlantExportSettings.h>
#include <PlantGraphEditor/PlantGraphEditorIds.h>
#include <ToolElements/Dialogs/CustomDialog.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Controls/CheckBox.h>
#include <UiFramework/Menus/MenuPanel.h>
#include <UiFramework/Menus/MenuRow.h>

#if ROCKS_WITH_EDITOR_DATA

namespace PlantExportDialogTests_cpp {

namespace {

using namespace rocks;
using namespace rocks::plant;
using namespace rocks::plant_graph_editor_test;

// 스페이스로 바꾼다.
void Toggle(ui::CheckBox& check) noexcept {
    (void)check.SendKey(0, input::InputEvent::KeyDown(input::Key::Space));
    (void)check.SendKey(0, input::InputEvent::KeyUp(input::Key::Space));
}

struct ExportBench {
    explicit ExportBench(const char* tag, uint32 exportNodes = 1) noexcept
        : scene(tag, "plant-export-dialog-engine"), dialogApp(scene.allocator) {
        auto made = SharedPtr<ui::FakeModalService>::TryMake(scene.allocator, scene.allocator,
                                                             scene.app, dialogApp);
        if (!made) {
            return;
        }

        service = made.Value();
        isReady = scene.ready && scene.app.SetModalWindowService(service) &&
                  dialogApp.SetModalWindowService(service) && scene.Register() && scene.OpenNew() &&
                  AddPlant(exportNodes) && scene.Settle();
    }

    ~ExportBench() noexcept {
        scene.CloseContent();
        service->Flush();
        (void)scene.app.SetModalWindowService({});
        (void)dialogApp.SetModalWindowService({});
    }

    bool AddPlant(uint32 exportNodes) noexcept {
        if (exportNodes == 0) {
            return true;
        }

        if (!scene.AddFromMenu("Grower") || !scene.AddFromMenu("Mesh Builder") ||
            !scene.AddFromMenu("Export")) {
            return false;
        }

        const Guid builder = scene.FindNode("Plant.MeshBuilder");
        return scene.Connect(scene.FindNode("Plant.Grower"), PlantNodeOutputPin, builder,
                             "Skeleton") &&
               scene.Connect(builder, PlantNodeOutputPin, scene.FindNode("Plant.Export"), "Mesh");
    }

    // Export 노드가 만들 메시의 이름을 정한다.
    bool Rename(Guid node, StringView name) noexcept {
        PlantExportSettings settings(scene.allocator);
        auto lease = scene.env.types.AcquireValueType(GeneratedType<PlantExportSettings>::Id(),
                                                      TypeKind::Struct);
        if (!lease || !settings.assetName.TryAssign(name)) {
            return false;
        }

        auto saved = SaveStructRecord(scene.allocator, scene.Packages().Registry(),
                                      scene.Packages().Access(), lease.Value(), &settings);
        nodegraph::GraphCommandList edit(scene.allocator);
        const editor::GraphCanvas& canvas = *scene.window->Canvas();
        return saved && edit.SetNodeProperties(canvas.Graph(), node, saved.Value().View()) &&
               canvas.Model()->Execute(edit, Text::FromValue("Rename")).IsSuccess();
    }

    bool OpenByCommand() noexcept {
        return scene.window->Commands()->Execute(PlantGraphEditorExportCommand) &&
               Dialog() != nullptr && Dialog()->IsOpen();
    }

    // 노드의 메뉴에서 label인 줄이다.
    ui::MenuRow* NodeMenuRow(Guid node, StringView label) noexcept {
        editor::GraphCanvas& canvas = *scene.window->Canvas();
        canvas.CloseContextMenu();
        ui::MenuPanel* const panel =
            canvas.OpenNodeContextMenu(node, {0, 0}).IsOk() && scene.Paint()
                ? canvas.OpenedContextMenu()
                : nullptr;
        for (usize at = 0; panel != nullptr && at < panel->ChildCount(); ++at) {
            auto* const row = ui::ElementCast<ui::MenuRow>(panel->ChildAt(at));
            if (row != nullptr && row->LabelText() == label) {
                return row;
            }
        }

        return nullptr;
    }

    PlantExportDialog* Dialog() const noexcept {
        return scene.window->Exporting().Dialog();
    }

    bool CanExport() const noexcept {
        return Dialog()->Dialog()->ButtonAt(PlantExportDialog::ExportButton)->IsEnabled();
    }

    Result<void> Press(int32 button) noexcept {
        return Dialog()->Dialog()->PressButton(static_cast<usize>(button));
    }

    PlantGraphEditorScene scene;
    ui::Application dialogApp;
    SharedPtr<ui::FakeModalService> service;
    bool isReady = false;
};

} // namespace

// 열면 무엇을 쓸지 보이고, 누르면 쓰고 닫고 알린다. 다시 열면 쓸 것이 없다.
TEST(PlantExportDialog_ShowsThenWritesAndNotifies) {
    ExportBench bench("plant-export-dialog");
    REQUIRE(bench.isReady && bench.OpenByCommand());
    CHECK(bench.Dialog()->NeedsFrames() && !bench.CanExport());
    CHECK(!bench.scene.window->Commands()->IsEnabled(PlantGraphEditorExportCommand));
    REQUIRE(bench.scene.Settle());
    const PlantExportDialog& dialog = *bench.Dialog();
    REQUIRE(dialog.Rows().Size() == 1);
    const PlantExportRow& row = dialog.Rows()[0];
    CHECK(row.StateLabel()->GetText() == "New" && row.ReasonLabel() == nullptr);
    CHECK(row.IsChosen() && bench.CanExport());

    // 아무것도 고르지 않으면 누를 수 없다.
    Toggle(*row.Check());
    CHECK(!bench.CanExport());
    Toggle(*row.Check());
    CHECK(bench.CanExport());

    REQUIRE(bench.Press(PlantExportDialog::ExportButton));
    CHECK(!row.Check()->IsEnabled() && !bench.CanExport());
    REQUIRE(bench.scene.Settle());
    CHECK(!bench.Dialog()->IsOpen());
    CHECK(row.StateLabel()->GetText() == "Exported");
    REQUIRE(bench.scene.list->Count() == 1);
    CHECK(bench.scene.list->Item(0)->TextElement()->GetText().StartsWith("Exported /Game/"));

    bench.service->Flush();
    REQUIRE(bench.OpenByCommand() && bench.scene.Settle());
    REQUIRE(bench.Dialog()->Rows().Size() == 1);
    CHECK(bench.Dialog()->Rows()[0].StateLabel()->GetText() == "Up to Date");
    CHECK(!bench.Dialog()->Rows()[0].IsChosen() && !bench.CanExport());
    CHECK(bench.Dialog()->Rows()[0].EditedLabel() == nullptr);

    // 바뀐 것이 없어도 체크하면 다시 쓴다.
    Toggle(*bench.Dialog()->Rows()[0].Check());
    REQUIRE(bench.CanExport() && bench.Press(PlantExportDialog::ExportButton));
    REQUIRE(bench.scene.Settle());
    CHECK(!bench.Dialog()->IsOpen() && bench.scene.list->Count() == 2);
}

// 계산하는 중에 취소하면 닫히고 아무것도 쓰지 않는다.
TEST(PlantExportDialog_CancelsWhileChecking) {
    ExportBench bench("plant-export-dialog-cancel");
    REQUIRE(bench.isReady && bench.OpenByCommand());
    REQUIRE(bench.Press(PlantExportDialog::CancelButton));
    // 멈출 때까지는 모달이 그래프를 고치지 못하게 막는다.
    CHECK(bench.Dialog()->IsOpen());
    CHECK(bench.Dialog()->Summary()->GetText().StartsWith("Stopping"));
    REQUIRE(bench.scene.Settle());
    CHECK(!bench.Dialog()->IsOpen() && !bench.Dialog()->NeedsFrames() &&
          bench.scene.list->Count() == 0);
    CHECK(bench.scene.window->Commands()->IsEnabled(PlantGraphEditorExportCommand));
}

// 쓰는 중에 창의 X를 눌러도 하던 에셋을 마친 뒤 닫힌다.
TEST(PlantExportDialog_ClosesAfterStopping) {
    ExportBench bench("plant-export-dialog-x");
    REQUIRE(bench.isReady && bench.OpenByCommand());
    REQUIRE(bench.scene.Settle());
    REQUIRE(bench.Press(PlantExportDialog::ExportButton));
    bench.service->RequestClose();
    CHECK(bench.Dialog()->IsOpen() && bench.service->closes == 0);
    REQUIRE(bench.scene.Settle());
    CHECK(!bench.Dialog()->IsOpen() && bench.service->closes == 1);

    // 하는 일이 없으면 바로 닫힌다.
    bench.service->Flush();
    REQUIRE(bench.OpenByCommand() && bench.scene.Settle());
    bench.service->RequestClose();
    CHECK(!bench.Dialog()->IsOpen() && bench.service->closes == 2);
}

// 저장하지 않은 편집이 있는 그래프를 내보낸 뒤 그 편집을 되돌려도, 저장하지 않은 기록이 남았다고
// 안다.
TEST(PlantExportDialog_KeepsTheGraphDirtyAfterUndo) {
    ExportBench bench("plant-export-dialog-undo");
    REQUIRE(bench.isReady);
    {
        auto scope = bench.scene.scene.session.BeginWrite();
        REQUIRE(scope);
        REQUIRE(bench.scene.Packages().Save(bench.scene.asset, scope.Value().Lock(),
                                            EditorSaveOptions{}, nullptr, nullptr));
    }

    const auto isDirty = [&bench]() noexcept {
        return bench.scene.Packages().Find(bench.scene.asset)->HasUnsavedContent();
    };
    CHECK(!isDirty());
    REQUIRE(bench.Rename(bench.scene.FindNode("Plant.Export"), "SM_Renamed"));
    CHECK(isDirty());
    REQUIRE(bench.scene.Settle() && bench.OpenByCommand() && bench.scene.Settle());
    REQUIRE(bench.Press(PlantExportDialog::ExportButton) && bench.scene.Settle());
    CHECK(!bench.Dialog()->IsOpen() && isDirty());
    REQUIRE(bench.scene.editing.History().Undo());
    CHECK(isDirty());
}

// 도는 중에 그래프 창을 닫으면 함께 닫힌다.
TEST(PlantExportDialog_ClosesWithTheGraph) {
    ExportBench bench("plant-export-dialog-close");
    REQUIRE(bench.isReady && bench.OpenByCommand());
    REQUIRE(bench.scene.Settle());
    REQUIRE(bench.Press(PlantExportDialog::ExportButton));
    bench.scene.Step();
    bench.scene.CloseContent();
    CHECK(bench.service->open == 0 && bench.service->closes == 1);
    CHECK(bench.scene.list->Count() == 0);
}

// Export 노드가 없으면 그렇다고 말한다.
TEST(PlantExportDialog_SaysWhenThereIsNoExportNode) {
    ExportBench bench("plant-export-dialog-none", 0);
    REQUIRE(bench.isReady && bench.OpenByCommand());
    REQUIRE(bench.scene.Settle());
    CHECK(bench.Dialog()->Rows().IsEmpty() && !bench.CanExport());
    CHECK(bench.Dialog()->Summary()->GetText().StartsWith("The graph has no Export node"));
}

// 고쳐진 메시는 그렇다고 적고, 쓰고 나면 지운다.
TEST(PlantExportDialog_TellsThatTheMeshWasEdited) {
    ExportBench bench("plant-export-dialog-row", 0);
    REQUIRE(bench.isReady);
    PlantExportItem item(bench.scene.allocator);
    REQUIRE(item.meshPath.TryAssign("/Game/SM_Oak"));
    item.node = Guid{1, 1};
    item.mesh = AssetId{Guid{2, 1}};
    item.isMeshEdited = true;
    item.state = PlantExportState::Planned;
    PlantExportRow row(bench.scene.allocator, SharedPtr<ui::TextShaper>(bench.scene.shaper));
    REQUIRE(row.Build(item, true, {}) && row.ShowChecked(item));
    CHECK(row.StateLabel()->GetText() == "Replace" && row.IsChosen());
    REQUIRE(row.EditedLabel() != nullptr);
    CHECK(row.EditedLabel()->GetVisibility() == ui::Visibility::Visible);
    item.state = PlantExportState::Written;
    REQUIRE(row.ShowWritten(item));
    CHECK(row.EditedLabel()->GetVisibility() == ui::Visibility::Collapsed);
}

// 노드의 메뉴로 열면 그 노드만 체크하고, 메시를 잇지 않은 노드는 까닭과 함께 막는다.
TEST(PlantExportDialog_OpensForOneNode) {
    constexpr StringView Label = "Export This Node...";
    ExportBench bench("plant-export-dialog-node");
    REQUIRE(bench.isReady);
    const Guid joined = bench.scene.FindNode("Plant.Export");
    REQUIRE(bench.Rename(joined, "SM_Joined"));
    REQUIRE(bench.scene.AddFromMenu("Export") && bench.scene.Settle());
    CHECK(bench.NodeMenuRow(bench.scene.FindNode("Plant.Grower"), Label) == nullptr);
    ui::MenuRow* const entry = bench.NodeMenuRow(joined, Label);
    REQUIRE(entry != nullptr);
    entry->Invoke();
    REQUIRE(bench.Dialog() != nullptr && bench.Dialog()->IsOpen() && bench.scene.Settle());
    REQUIRE(bench.Dialog()->Rows().Size() == 2);
    for (const PlantExportRow& row : bench.Dialog()->Rows()) {
        const bool isJoined = row.Node() == joined;
        CHECK(row.IsChosen() == isJoined && row.CanChoose() == isJoined);
        CHECK(row.StateLabel()->GetText() == (isJoined ? "New" : "Blocked"));
        CHECK((row.ReasonLabel() != nullptr) == !isJoined);
    }

    REQUIRE(bench.Press(PlantExportDialog::ExportButton));
    REQUIRE(bench.scene.Settle());
    CHECK(!bench.Dialog()->IsOpen() && bench.scene.list->Count() == 1);
    CHECK(bench.scene.window->Exporting().Notes().IsEmpty());
}

} // namespace PlantExportDialogTests_cpp

#endif // ROCKS_WITH_EDITOR_DATA
