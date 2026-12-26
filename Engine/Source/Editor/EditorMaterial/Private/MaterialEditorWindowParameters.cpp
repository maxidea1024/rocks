#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialEditorWindow.h"

#include "EditorMaterialLog.h"
#include "GraphTools/MaterialNodeOpener.h"
#include "Parameters/MaterialCalledParameters.h"
#include "Parameters/MaterialParameterGroups.h"
#include "Parameters/MaterialParametersTab.h"

#include <AssetDatabase/AssetService.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorBackend/Commands/CommandTypes.h>
#include <EditorBackend/GraphEditing/GraphNodePropertyEdit.h>
#include <EditorFramework/Panels/PanelIcons.h>
#include <EditorFramework/Shell/ShellAppliedEdits.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <EditorMaterial/MaterialEditorIds.h>
#include <GraphView/GraphCanvas.h>
#include <GraphView/GraphSessionModel.h>
#include <ToolElements/Docking/DockManager.h>
#include <ToolElements/Docking/DockTabSpawners.h>

// 머티리얼 편집기 창의 Parameters 탭이다(Docs/Design/MaterialEditor 13.5절).
namespace rocks::editor {

namespace {

constexpr TextLiteral MaterialEditorParametersText =
    Loc("MaterialEditor.Tab.Parameters", "Parameters");

} // namespace

Result<void> MaterialEditorWindow::BuildParameters(const MaterialEditorWindowArgs& args) noexcept {
    auto groups =
        UniquePtr<MaterialParameterGroups>::TryMake(allocator_, allocator_, model_, *args.nodes);
    if (!groups) {
        return Result<void>::Failure(groups.Error());
    }

    parameterGroups_ = Move(groups.Value());
    auto made = SharedPtr<MaterialParametersTab>::TryMake(allocator_, allocator_);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    const AssetEditorArgs& editor = *args.editor;
    MaterialParametersTabArgs tab;
    tab.details = editor.details;
    tab.makeDetails = AssetDetailsFactory::CreateLambda(
        [extensions = args.extensions](const AssetDetailsArgs& details) noexcept {
            return extensions->MakeAssetDetails(details);
        });
    tab.asset = asset_;
    tab.graphs = editor.graphs;
    tab.graphCommands = editor.graphCommands;
    tab.catalog = args.nodes;
    tab.suggestions = parameterGroups_.Get();
    tab.model = model_;
    tab.canvas = WeakPtr<GraphCanvas>(canvas_);
    tab.adjust = GraphNodeEditing::PropertyChangeHandler::CreateLambda(
        [this](GraphNodePropertyChange& change) noexcept { return AdjustNodeEdit(change); });
    tab.rejected = GraphNodeEditing::RejectedHandler::CreateLambda(
        [this, window = editor.window](StringView, const CommandResult& result) noexcept {
            NotifyNodeEditRejected(window, result);
        });
    tab.readPath = Delegate<Result<void>(String&)>::CreateLambda(
        [this](String& out) noexcept { return ReadAssetPath(out); });
    auto called = UniquePtr<MaterialCalledParameters>::TryMake(
        allocator_, allocator_,
        MaterialGraphSources{.assets = *nodeAssets_,
                             .packages = assets_->Packages(),
                             .index = assets_->Service().Index(),
                             .catalog = *args.nodes,
                             .registry = *args.registry,
                             .applied = editor.appliedEdits});
    if (!called) {
        return Result<void>::Failure(called.Error());
    }

    tab.called = Move(called.Value());
    tab.openCalled =
        Delegate<void(AssetId, Guid)>::CreateLambda([this](AssetId function, Guid node) noexcept {
            // 실패는 opener가 알린다.
            (void)opener_->OpenFunctionNode(function, node);
        });
    tab.window = editor.window;
    tab.isFunction = IsFunctionWindow();
    if (auto started = made.Value()->Start(Move(tab)); !started) {
        if (started.Error() != ErrorCode::Unsupported) {
            return started;
        }

        Log::Warning(LogEditorMaterial,
                     "The asset details cannot change their target; the material editor has no "
                     "Parameters tab");
        return Result<void>::Success();
    }

    parameters_ = Move(made.Value());
    return Result<void>::Success();
}

Result<void> MaterialEditorWindow::RegisterParameters(const SharedPtr<ui::TextShaper>& shaper,
                                                      ui::DockManager& area) noexcept {
    if (!parameters_) {
        return Result<void>::Success();
    }

    auto spawner = ui::MakeDockTabSpawner(allocator_, shaper, MaterialEditorParametersText,
                                          parameters_->Element(), parameters_->Lease());
    if (!spawner) {
        return Result<void>::Failure(spawner.Error());
    }

    Result<void> ready =
        area.RegisterSpawner(MaterialEditorParametersTab, Text(MaterialEditorParametersText), {},
                             ui::DockRole::Panel, true, true, Move(spawner.Value()));
    return ready ? area.SetTabIcon(MaterialEditorParametersTab, panel_icons::Parameters)
                 : Move(ready);
}

void MaterialEditorWindow::ReleaseParameters() noexcept {
    if (parameters_) {
        parameters_->Stop();
    }
}

bool MaterialEditorWindow::IsShowingParameters() const noexcept {
    return parameters_ && docks_ && docks_->IsActiveInGroup(MaterialEditorParametersTab);
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
