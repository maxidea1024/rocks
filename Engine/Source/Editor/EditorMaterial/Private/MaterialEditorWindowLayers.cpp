#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialEditorWindow.h"

#include "EditorMaterialLog.h"
#include "Instances/MaterialCheckGrid.h"
#include "Layers/MaterialCheckLayers.h"
#include "Layers/MaterialLayerEdits.h"
#include "Layers/MaterialLayersTab.h"
#include "MaterialEditorIcons.h"
#include "MaterialSelfCheckMenus.h"
#include "Preview/MaterialPreview.h"

#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/AssetService.h>
#include <Base/InitializerList.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorBackend/Commands/CommandTypes.h>
#include <EditorFramework/Shell/PanelSelfCheckContext.h>
#include <EditorFramework/Shell/ShellAppliedEdits.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <EditorMaterial/MaterialEditorIds.h>
#include <GraphView/GraphCanvas.h>
#include <GraphView/GraphSessionModel.h>
#include <Localization/Loc.h>
#include <ToolElements/Docking/DockManager.h>
#include <ToolElements/Docking/DockTabSpawners.h>
#include <ToolElements/PropertyGrid/PropertyGrid.h>
#include <ToolElements/PropertyGrid/PropertyGridSource.h>
#include <UiFramework/Controls/ComboButton.h>
#include <UiFramework/Layout/Frame.h>

// 머티리얼 편집기 창의 Layer Parameters 탭이다(Docs/Design/MaterialEditor 15.8절 "머티리얼 창").
namespace rocks::editor {

namespace {

constexpr TextLiteral MaterialEditorLayersText =
    Loc("MaterialEditor.Tab.LayerParameters", "Layer Parameters");

constexpr StringView LayerNodeMenuName = "Attribute Layers";
constexpr StringView FillLayersTitle = "Fill the layers of the check";
constexpr StringView LayersCheckCapture = "MaterialLayerDefaults.ppm";

} // namespace

Result<void> MaterialEditorWindow::BuildLayers(const MaterialEditorWindowArgs& args) noexcept {
    // 레이어 노드는 함수에 놓을 수 없다.
    if (IsFunctionWindow()) {
        return Result<void>::Success();
    }

    if (args.catalog == nullptr || !details_.retarget.IsBound()) {
        Log::Warning(LogEditorMaterial, "The material editor has no Layer Parameters tab because "
                                        "its services are missing");
        return Result<void>::Success();
    }

    auto tab = UniquePtr<MaterialLayersTab>::TryMake(allocator_, allocator_);
    if (!tab) {
        return Result<void>::Failure(tab.Error());
    }

    MaterialLayersTabArgs parts;
    parts.details = args.editor->details;
    parts.makeDetails = AssetDetailsFactory::CreateLambda(
        [extensions = args.extensions](const AssetDetailsArgs& details) noexcept {
            return extensions->MakeAssetDetails(details);
        });
    parts.packages = &assets_->Packages();
    parts.catalog = args.catalog;
    parts.material = material_;
    parts.asset = asset_;
    parts.model = model_;
    parts.applied = args.editor->appliedEdits;
    parts.readPath = Delegate<Result<void>(AssetId, String&)>::CreateLambda(
        [assets = assets_](AssetId asset, String& out) noexcept {
            const auto entry = assets->Service().Index().FindById(asset);
            return entry ? out.TryAssign(entry.Value()->path.View())
                         : Result<void>::Failure(entry.Error());
        });
    parts.rejected = MaterialInstanceEditing::RejectedHandler::CreateLambda(
        [this, window = args.editor->window](StringView, ErrorCode error) noexcept {
            NotifyNodeEditRejected(window, {.status = CommandStatus::Failed, .error = error});
        });
    if (auto started = tab.Value()->Start(Move(parts)); !started) {
        return started;
    }

    cookCatalog_ = args.catalog;
    layers_ = Move(tab.Value());
    return Result<void>::Success();
}

Result<void> MaterialEditorWindow::RegisterLayers(const SharedPtr<ui::TextShaper>& shaper,
                                                  ui::DockManager& area) noexcept {
    if (!layers_) {
        return Result<void>::Success();
    }

    // 내용은 나중에 같은 세부 공장이 만든다. Details의 lease가 그 코드를 보존한다.
    auto spawner = ui::MakeDockTabSpawner(allocator_, shaper, MaterialEditorLayersText,
                                          SharedPtr<ui::Element>(layers_->Panel()), details_.lease);
    if (!spawner) {
        return Result<void>::Failure(spawner.Error());
    }

    Result<void> ready =
        area.RegisterSpawner(MaterialEditorLayersTab, Text(MaterialEditorLayersText), {},
                             ui::DockRole::Panel, true, true, Move(spawner.Value()));
    return ready ? area.SetTabIcon(MaterialEditorLayersTab, MaterialLayersIcon) : Move(ready);
}

void MaterialEditorWindow::ReleaseLayers() noexcept {
    if (layers_) {
        layers_->Stop();
    }
}

bool MaterialEditorWindow::IsShowingLayers() const noexcept {
    return layers_ && docks_ && docks_->IsActiveInGroup(MaterialEditorLayersTab);
}

bool MaterialEditorWindow::SelfCheckLayers(const PanelSelfCheckContext& context) noexcept {
    if (!layers_ || !preview_->CanSelfCheck(context) || !HasModel() ||
        canvas_->Model()->IsReadOnly()) {
        return true;
    }

    bool passed = true;
    const auto expect = [&passed](bool condition, StringView what) noexcept {
        if (!condition) {
            Log::Error(LogEditorMaterial, "Material layer parameters self check failed: {Check}",
                       what);
            passed = false;
        }

        return condition;
    };
    const auto draw = [&]() noexcept {
        // self-test의 프레임은 확장의 갱신을 부르지 않을 수 있다.
        Update();
        return context.drawFrames.Execute();
    };
    const auto layerCount = [this]() noexcept {
        const MaterialInstanceEditing* editing = layers_->Editing();
        return editing != nullptr ? editing->Layers().own.layers.Size() : 0;
    };
    const bool wasOpen = docks_->IsOpen(MaterialEditorLayersTab);
    const auto functions = MakeMaterialCheckLayers(allocator_, *assets_, *cookCatalog_);
    const bool isOpen =
        expect(functions && docks_->OpenTab(MaterialEditorLayersTab).IsOk() && draw() &&
                   IsShowingLayers() && layers_->Editing() != nullptr && layerCount() == 0,
               "the tab is empty without a layer node");

    canvas_->ClearSelection();
    const bool isAdded =
        isOpen && expect(AddNodeFromMenu({}, LayerNodeMenuName), "the layer node is added");
    // 새 노드를 고르면 다음 프레임에 Details가 앞에 선다. 먼저 끝낸다.
    FlushDetails();
    if (isAdded && expect(docks_->ActivateTab(MaterialEditorLayersTab).IsOk() && draw() &&
                              IsShowingLayers() && layerCount() == 1,
                          "the new node has a background layer")) {
        const MaterialCheckLayers& made = functions.Value();
        const auto filled = layers_->Editing()->EditLayers(
            FillLayersTitle, Delegate<Result<bool>(MaterialLayerStackView&)>::CreateLambda(
                                 [&made](MaterialLayerStackView& stack) noexcept {
                                     const auto done = FillMaterialCheckStack(made, stack);
                                     return done ? Result<bool>::Success(true)
                                                 : Result<bool>::Failure(done.Error());
                                 }));
        const bool isFilled = filled && filled.Value();
        expect(isFilled && draw() && layerCount() == 2, "the tab writes the layers of the node");
        ui::PropertyGrid* grid = FindCheckGrid(*layers_->Panel());
        bool isExpanded = grid != nullptr;
        for (const StringView name : {MaterialCheckMossName, StringView("Layer Parameters"),
                                      StringView("Blend Parameters"), MaterialCheckLayerGroup}) {
            const uint64 key = isExpanded ? FindCheckRow(grid->Source(), 0, name) : 0;
            isExpanded = key != 0 && grid->SetExpanded(key, true);
        }

        expect(isExpanded && draw() && IsShowingLayers() &&
                   context.capture.Execute(LayersCheckCapture),
               "the tab shows the parameters of the layers");
        expect(!isFilled || (canvas_->UndoEdit() && draw() && layerCount() == 1),
               "one undo restores the layers");
    }

    if (isAdded) {
        expect(canvas_->UndoEdit() && draw() && layerCount() == 0, "the tab follows the undo");
    }

    canvas_->ClearSelection();
    expect((wasOpen || docks_->CloseTab(MaterialEditorLayersTab).IsOk()) &&
               docks_->ActivateTab(MaterialEditorDetailsTab).IsOk() && draw(),
           "the tab closes");
    return passed;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
