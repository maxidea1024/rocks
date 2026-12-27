#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialEditorWindow.h"

#include "Overview/MaterialOverviewTab.h"
#include "Overview/MaterialTextureList.h"

#include <AssetDatabase/AssetService.h>
#include <Core/Move.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorFramework/Panels/PanelIcons.h>
#include <EditorFramework/Shell/ShellAppliedEdits.h>
#include <EditorMaterial/MaterialEditorIds.h>
#include <GraphView/GraphSessionModel.h>
#include <ToolElements/Docking/DockManager.h>
#include <ToolElements/Docking/DockTabSpawners.h>

// 머티리얼 편집기 창의 Nodes Overview 탭이다(Docs/Design/MaterialEditor 13.5절 MED75).
namespace rocks::editor {

namespace {

// 메뉴의 이름과 탭의 제목이 다르다(UE와 같다).
constexpr TextLiteral MaterialEditorOverviewMenuText =
    Loc("MaterialEditor.Tab.OverviewMenu", "Overview");
constexpr TextLiteral MaterialEditorOverviewText =
    Loc("MaterialEditor.Tab.Overview", "Nodes Overview");

} // namespace

Result<void> MaterialEditorWindow::BuildOverview(const MaterialEditorWindowArgs& args) noexcept {
    EditorAssetSession& assets = *args.editor->details.assets;
    auto tab = UniquePtr<MaterialOverviewTab>::TryMake(allocator_, allocator_);
    if (!tab) {
        return Result<void>::Failure(tab.Error());
    }

    MaterialOverviewTabArgs parts{.sources = {.assets = *nodeAssets_,
                                              .packages = assets.Packages(),
                                              .index = assets.Service().Index(),
                                              .catalog = *args.nodes,
                                              .registry = *args.registry,
                                              .applied = args.editor->appliedEdits},
                                  .document = args.editor->details.document,
                                  .model = model_,
                                  .shaper = args.editor->details.shaper};
    parts.showNode = Delegate<void(const GraphNodePlace&)>::CreateLambda(
        [this](const GraphNodePlace& place) noexcept { ShowNodeInDetails(place); });
    if (auto started = tab.Value()->Start(Move(parts)); !started) {
        return started;
    }

    overview_ = Move(tab.Value());
    return Result<void>::Success();
}

Result<void> MaterialEditorWindow::RegisterOverview(const SharedPtr<ui::TextShaper>& shaper,
                                                    ui::DockManager& area) noexcept {
    auto spawner = ui::MakeDockTabSpawner(allocator_, shaper, MaterialEditorOverviewText,
                                          SharedPtr<ui::Element>(overview_->List()));
    if (!spawner) {
        return Result<void>::Failure(spawner.Error());
    }

    Result<void> ready =
        area.RegisterSpawner(MaterialEditorOverviewTab, Text(MaterialEditorOverviewMenuText), {},
                             ui::DockRole::Panel, true, true, Move(spawner.Value()));
    return ready ? area.SetTabIcon(MaterialEditorOverviewTab, panel_icons::Overview) : Move(ready);
}

void MaterialEditorWindow::ReleaseOverview() noexcept {
    if (overview_) {
        overview_->Stop();
    }
}

bool MaterialEditorWindow::IsShowingOverview() const noexcept {
    return overview_ && docks_ && docks_->IsActiveInGroup(MaterialEditorOverviewTab);
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
