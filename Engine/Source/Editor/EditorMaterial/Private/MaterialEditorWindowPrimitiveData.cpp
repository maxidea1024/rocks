#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialEditorWindow.h"

#include "EditorMaterialLog.h"
#include "GraphTools/MaterialNodeDraft.h"
#include "NodePreviews/MaterialNodeViewing.h"
#include "Preview/MaterialPreview.h"
#include "PrimitiveData/MaterialPrimitiveDataTab.h"

#include <AssetDatabase/AssetService.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorFramework/Panels/PanelIcons.h>
#include <EditorFramework/Shell/PanelSelfCheckContext.h>
#include <EditorFramework/Shell/ShellAppliedEdits.h>
#include <EditorMaterial/MaterialEditorIds.h>
#include <EditorViewport/EditorPreviewScene.h>
#include <GraphView/GraphCanvas.h>
#include <GraphView/GraphSessionModel.h>
#include <Localization/Loc.h>
#include <MaterialSchema/MaterialNodeDefinition.h>
#include <NodeGraph/GraphCommand.h>
#include <NodeGraph/NodePropertyReader.h>
#include <NodeGraph/NodePropertyWriter.h>
#include <ToolElements/Docking/DockManager.h>
#include <ToolElements/Docking/DockTabSpawners.h>
#include <UiFramework/Popups/MenuAnchor.h>
#include <World/World.h>
#include <WorldIntegration/Components/MeshComponent.generated.h>
#include <WorldIntegration/Components/MeshComponent.h>

// 머티리얼 편집기 창의 Custom Primitive Data 탭이다(Docs/Design/MaterialEditor 13.6절 MED85·MED86).
namespace rocks::editor {

namespace {

constexpr TextLiteral MaterialEditorPrimitiveDataText =
    Loc("MaterialEditor.Tab.CustomPrimitiveData", "Custom Primitive Data");

constexpr StringView PrimitiveCheckCapture = "MaterialCustomPrimitiveData.ppm";
constexpr StringView PrimitiveCheckMenuCapture = "MaterialCustomPrimitiveDataMenu.ppm";
constexpr StringView PrimitiveCheckPictureCapture = "MaterialCustomPrimitiveDataPicture.ppm";

// self-check가 놓는 파라미터다. 마지막 둘은 번호가 겹친다.
struct PrimitiveCheckNode {
    StringView type;
    StringView name;
    int64 index = 0;
    Vec2 place;
};

constexpr PrimitiveCheckNode PrimitiveCheckNodes[] = {
    {"Material.ScalarParameter", "Check Heat", 0, {-420, -220}},
    {"Material.VectorParameter", "Check Tint", 1, {-420, -60}},
    {"Material.ScalarParameter", "Check Dust", 2, {-420, 180}}};
// Heat 하나, Tint 넷, Dust 하나다. 번호는 0–4다.
constexpr usize PrimitiveCheckRowCount = 6;
constexpr usize PrimitiveCheckValueCount = 5;
// PrimitiveCheckNodes에서 미리보기로 볼 Vector(Tint)의 순서와, 그것에 주는 밝은 색이다.
constexpr usize PrimitiveCheckShownNode = 1;
constexpr float PrimitiveCheckPictureValues[PrimitiveCheckValueCount] = {0.0f, 0.9f, 0.3f, 0.1f,
                                                                         1.0f};
// 값을 뺀 그림이 처음 그림과 다를 수 있는 몫(값을 준 그림과의 차이에 대한 비율)이다.
constexpr float PrimitiveCheckPictureRest = 0.25f;

Result<void> FillPrimitiveCheckNode(Allocator& allocator, const PrimitiveCheckNode& spec,
                                    MaterialNodeDraft& draft) noexcept {
    const TypeSchema& schema = draft.definition->propertiesSchema();
    auto reader =
        nodegraph::NodePropertyReader::Open(allocator, draft.node.properties.bytes.View(), schema);
    if (!reader) {
        return Result<void>::Failure(reader.Error());
    }

    nodegraph::NodePropertyWriter writer(allocator, schema);
    Result<void> written = writer.WriteText("parameterName", spec.name);
    if (written) {
        written = writer.WriteBool("useCustomPrimitiveData", true);
    }

    if (written) {
        written = writer.WriteInteger("primitiveDataIndex", spec.index);
    }

    if (written) {
        written = writer.CopyMatchingFields(reader.Value(), {});
    }

    auto bytes = written ? writer.Finish() : Result<Array<uint8>>::Failure(written.Error());
    if (!bytes) {
        return Result<void>::Failure(bytes.Error());
    }

    draft.node.properties.bytes = Move(bytes.Value());
    return Result<void>::Success();
}

} // namespace

Result<void>
MaterialEditorWindow::BuildPrimitiveData(const MaterialEditorWindowArgs& args) noexcept {
    EditorAssetSession& assets = *args.editor->details.assets;
    auto tab = UniquePtr<MaterialPrimitiveDataTab>::TryMake(allocator_, allocator_);
    if (!tab) {
        return Result<void>::Failure(tab.Error());
    }

    MaterialPrimitiveDataTabArgs parts{.sources = {.assets = *nodeAssets_,
                                                   .packages = assets.Packages(),
                                                   .index = assets.Service().Index(),
                                                   .catalog = *args.nodes,
                                                   .registry = *args.registry,
                                                   .applied = args.editor->appliedEdits},
                                       .document = args.editor->details.document,
                                       .model = model_,
                                       .shaper = args.editor->details.shaper};
    parts.showValues = MaterialPrimitiveDataPanel::ChangedHandler::CreateLambda(
        [this](Span<const float> values) noexcept {
            if (preview_) {
                preview_->SetCustomPrimitiveData(values);
            }
        });
    if (auto started = tab.Value()->Start(Move(parts)); !started) {
        return started;
    }

    primitiveData_ = Move(tab.Value());
    return Result<void>::Success();
}

Result<void> MaterialEditorWindow::RegisterPrimitiveData(const SharedPtr<ui::TextShaper>& shaper,
                                                         ui::DockManager& area) noexcept {
    auto spawner = ui::MakeDockTabSpawner(allocator_, shaper, MaterialEditorPrimitiveDataText,
                                          SharedPtr<ui::Element>(primitiveData_->Panel()));
    if (!spawner) {
        return Result<void>::Failure(spawner.Error());
    }

    Result<void> ready = area.RegisterSpawner(
        MaterialEditorCustomPrimitiveDataTab, Text(MaterialEditorPrimitiveDataText), {},
        ui::DockRole::Panel, true, true, Move(spawner.Value()));
    return ready ? area.SetTabIcon(MaterialEditorCustomPrimitiveDataTab,
                                   panel_icons::CustomPrimitiveData)
                 : Move(ready);
}

void MaterialEditorWindow::ReleasePrimitiveData() noexcept {
    if (primitiveData_) {
        primitiveData_->Stop();
    }
}

bool MaterialEditorWindow::IsShowingPrimitiveData() const noexcept {
    return primitiveData_ && docks_ &&
           docks_->IsActiveInGroup(MaterialEditorCustomPrimitiveDataTab);
}

bool MaterialEditorWindow::AddPrimitiveDataNodes(Guid& shown) noexcept {
    nodegraph::GraphCommandList list(allocator_);
    {
        auto read = model_->Read();
        nodegraph::GraphIdSource* ids = model_->Ids();
        if (!read || ids == nullptr) {
            return false;
        }

        const nodegraph::GraphReadView view = read.Value().View();
        const MaterialGraphEditContext context{.view = view,
                                               .layout = read.Value().Layout(),
                                               .catalog = *nodeCatalog_,
                                               .ids = *ids,
                                               .allocator = allocator_,
                                               .graph = canvas_->Graph()};
        const Vec2 center = canvas_->View().Center(canvas_->GetGeometry().size);
        for (const PrimitiveCheckNode& spec : PrimitiveCheckNodes) {
            const bool isShown = &spec == &PrimitiveCheckNodes[PrimitiveCheckShownNode];
            MaterialNodeDraft draft(allocator_);
            if (!MakeMaterialNodeDraft(context, spec.type, center + spec.place, draft) ||
                !FillPrimitiveCheckNode(allocator_, spec, draft) ||
                !list.InsertNode(context.graph, draft.node, draft.layout)) {
                return false;
            }

            if (isShown) {
                shown = draft.node.id;
            }
        }
    }

    return model_->Execute(list, Text(Invariant("Add the parameters of the check"))).IsSuccess();
}

usize MaterialEditorWindow::PreviewPrimitiveDataCount() const noexcept {
    usize count = 0;
    if (EditorPreviewScene* scene = preview_->Scene()) {
        (void)scene->GetWorld().With<rocks::MeshComponent>(
            preview_->MeshComponent(), [&count](rocks::MeshComponent& mesh) noexcept {
                count = mesh.CustomPrimitiveData().Size();
                return Result<void>::Success();
            });
    }

    return count;
}

bool MaterialEditorWindow::SelfCheckPrimitivePicture(const PanelSelfCheckContext& context,
                                                     Guid node) noexcept {
    if (!viewing_->IsAvailable() || !context.keptImage.IsBound()) {
        return true;
    }

    // 파라미터 노드만 메시에 보인다. 값이 없으면 0이라 검다. 표의 칸이 바뀌지 않게 값을 직접
    // 준다: 창 그림의 차이가 메시의 색뿐이다.
    viewing_->Toggle(node);
    Update();
    bool passed = viewing_->ViewedNode() == node &&
                  preview_->SelfCheckPicture(context, {}, false) &&
                  context.keptImage.Execute(true, 0) >= 0.0f;
    preview_->SetCustomPrimitiveData(PrimitiveCheckPictureValues);
    passed = passed && preview_->SelfCheckPicture(context, PrimitiveCheckPictureCapture, true);
    const float away = passed ? context.keptImage.Execute(false, 0) : 0.0f;
    preview_->SetCustomPrimitiveData({});
    passed = passed && preview_->SelfCheckPicture(context, {}, true);
    const float back = passed ? context.keptImage.Execute(false, 0) : 0.0f;
    passed = passed && back >= 0.0f && back <= away * PrimitiveCheckPictureRest;
    if (!passed) {
        Log::Error(LogEditorMaterial,
                   "The preview picture changed by {Away} with custom primitive data and by {Back} "
                   "after it was removed",
                   away, back);
    }

    viewing_->Toggle(node);
    Update();
    return passed && preview_->SelfCheckPicture(context, {}, false);
}

bool MaterialEditorWindow::SelfCheckPrimitiveData(const PanelSelfCheckContext& context) noexcept {
    if (!preview_->CanSelfCheck(context) || !HasModel() || canvas_->Model()->IsReadOnly()) {
        return true;
    }

    bool passed = true;
    const auto expect = [&passed](bool condition, StringView what) noexcept {
        if (!condition) {
            Log::Error(LogEditorMaterial,
                       "Material custom primitive data self check failed: {Check}", what);
            passed = false;
        }

        return condition;
    };
    const auto draw = [&]() noexcept {
        // self-test의 프레임은 확장의 갱신을 부르지 않을 수 있다.
        Update();
        return context.drawFrames.Execute();
    };
    MaterialPrimitiveDataPanel& panel = *primitiveData_->Panel();
    const bool wasOpen = docks_->IsOpen(MaterialEditorCustomPrimitiveDataTab);
    const bool isOpened = docks_->OpenTab(MaterialEditorCustomPrimitiveDataTab).IsOk() && draw();
    Guid shownNode;
    const bool isAdded = expect(panel.Slots().IsEmpty(),
                                "the checked material reads no custom primitive data yet") &&
                         AddPrimitiveDataNodes(shownNode);
    if (expect(isOpened && isAdded && draw() && IsShowingPrimitiveData() &&
                   panel.Slots().Size() == PrimitiveCheckRowCount,
               "the tab lists the slots of every parameter")) {
        usize overlaps = 0;
        for (const MaterialPrimitiveDataSlot& slot : panel.Slots()) {
            overlaps += slot.isOverlapping ? 1 : 0;
        }

        expect(overlaps == 2, "two parameters overlap on one slot");
        panel.CopyDefaults();
        expect(PreviewPrimitiveDataCount() == 0, "the preview ignores the values until asked");
        panel.SetUsesPreviewValues(true);
        expect(draw() && PreviewPrimitiveDataCount() == PrimitiveCheckValueCount &&
                   context.capture.Execute(PrimitiveCheckCapture),
               "the preview mesh takes the values of the tab");
        const ui::Geometry& geometry = panel.GetGeometry();
        expect(panel.OpenMenu(geometry.render.Apply(geometry.size * 0.5f)) && draw() &&
                   context.capture.Execute(PrimitiveCheckMenuCapture),
               "the menu of the preview values opens");
        panel.Menu()->Close();
        panel.SetUsesPreviewValues(false);
        expect(PreviewPrimitiveDataCount() == 0, "the preview mesh drops the values");
        panel.ClearValues();
        expect(SelfCheckPrimitivePicture(context, shownNode),
               "the preview draws the values and drops them again");
    }

    if (isAdded) {
        expect(canvas_->UndoEdit() && draw() && panel.Slots().IsEmpty(),
               "the tab follows the undo");
    }

    canvas_->ClearSelection();
    expect((wasOpen || docks_->CloseTab(MaterialEditorCustomPrimitiveDataTab).IsOk()) &&
               docks_->ActivateTab(MaterialEditorDetailsTab).IsOk() && draw(),
           "the tab closes");
    return passed;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
