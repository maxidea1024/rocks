#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialEditorWindow.h"

#include "EditorMaterialLog.h"
#include "MaterialEditorCommands.h"
#include "MaterialFindWords.h"

#include <AssetDatabase/AssetService.h>
#include <Core/Diagnostics/Log.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorFramework/Shell/PanelSelfCheckContext.h>
#include <EditorMaterial/MaterialEditorIds.h>
#include <GraphView/GraphCanvas.h>
#include <GraphView/GraphFindResults.h>
#include <GraphView/GraphSessionModel.h>
#include <ToolElements/Docking/DockManager.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Controls/EditableTextBox.h>
#include <UiFramework/Controls/SearchBox.h>
#include <UiFramework/Lists/TreeView.h>

// 머티리얼 편집기 창의 찾기다(Docs/Design/MaterialEditor 10장).
namespace rocks::editor {

namespace {

// 결과 노드의 입력으로 늘 보이는 핀이라 어느 머티리얼에서나 찾는다.
constexpr StringView MaterialFindSelfCheckWord = "\"emissive color\"";
constexpr StringView MaterialFindSelfCheckAbsent = "nothing has this name";
constexpr StringView MaterialFindCapture = "MaterialFindResults.ppm";
constexpr StringView MaterialFindEmptyCapture = "MaterialFindNoResults.ppm";

bool MaterialFindExpect(bool condition, StringView what, bool& passed) noexcept {
    if (!condition) {
        Log::Error(LogEditorMaterial, "Material find self check failed: {Check}", what);
        passed = false;
    }

    return condition;
}

} // namespace

Result<void> MaterialEditorWindow::BuildFind(const MaterialEditorWindowArgs& args) noexcept {
    EditorAssetSession& assets = *args.editor->details.assets;
    auto words = UniquePtr<MaterialFindWords>::TryMake(
        allocator_, allocator_,
        MaterialFindWords::Sources{.assets = *nodeAssets_,
                                   .packages = assets.Packages(),
                                   .index = assets.Service().Index(),
                                   .catalog = *args.nodes,
                                   .registry = *args.registry});
    auto results =
        SharedPtr<GraphFindResults>::TryMake(allocator_, allocator_, args.editor->details.shaper);
    if (!words || !results) {
        return Result<void>::Failure(!words ? words.Error() : results.Error());
    }

    if (auto ready = results.Value()->Initialize(); !ready) {
        return ready;
    }

    findWords_ = Move(words.Value());
    results.Value()->SetSource(findWords_.Get());
    find_ = Move(results.Value());
    return find_->Connect(canvas_);
}

void MaterialEditorWindow::ReleaseFind() noexcept {
    // 요소는 탭 생성기가 쥐어 더 오래 살 수 있다.
    if (find_) {
        find_->SetSource(nullptr);
        (void)find_->Connect({});
    }

    findWords_ = nullptr;
}

bool MaterialEditorWindow::SelfCheckFind(const PanelSelfCheckContext& context) noexcept {
    if (!context.drawFrames.IsBound()) {
        return true;
    }

    bool passed = true;
    const auto expect = [&passed](bool condition, StringView what) noexcept {
        return MaterialFindExpect(condition, what, passed);
    };
    const bool closed = !docks_->IsOpen(MaterialEditorFindResultsTab);
    const bool opened = commands_->IsEnabled(MaterialEditorSearchCommand) &&
                        commands_->Execute(MaterialEditorSearchCommand) &&
                        context.drawFrames.Execute();
    const ui::Application* app = ui::Application::Find(*find_);
    if (!expect(closed && opened && docks_->IsActive(MaterialEditorFindResultsTab) &&
                    app != nullptr && app->HasAnyUserFocus(find_->SearchField()->Box()->Editor()),
                "Search opens the Find Results tab with the search box focused")) {
        return false;
    }

    // 읽기 전용 창의 검사가 같은 이름의 그림을 덮지 않게 한다.
    const bool readOnly = canvas_->Model()->IsReadOnly();
    const auto capture = [&](StringView name) noexcept {
        return readOnly || !context.capture.IsBound() || context.capture.Execute(name);
    };
    const bool missed = find_->Search(MaterialFindSelfCheckAbsent).IsOk() &&
                        find_->ShowsNoResults() && context.drawFrames.Execute();
    expect(missed && capture(MaterialFindEmptyCapture), "a search without matches says so");
    const bool searched =
        find_->Search(MaterialFindSelfCheckWord).IsOk() && context.drawFrames.Execute();
    canvas_->ClearSelection();
    if (expect(searched && !find_->Items().IsEmpty() && capture(MaterialFindCapture),
               "the Emissive Color pin is found")) {
        // 첫 줄을 고른 것과 같은 길이다.
        const GraphFindItem& item = find_->Items()[0];
        const Guid nodes[] = {item.id};
        expect(!item.pins.IsEmpty() && canvas_->ShowNodes(item.graph, nodes) &&
                   canvas_->IsSelected(item.id),
               "a find result leads to its node");
    }

    canvas_->ClearSelection();
    find_->Clear();
    expect(docks_->CloseTab(MaterialEditorFindResultsTab).IsOk() && context.drawFrames.Execute(),
           "the Find Results tab closes");
    return passed;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
