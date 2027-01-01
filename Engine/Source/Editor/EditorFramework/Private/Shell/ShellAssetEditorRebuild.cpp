#include "ShellAssetEditors.h"

#include "ShellAssetEditing.h"
#include "ShellStatusBar.h"

#include <EditorFramework/EditorFrameworkLog.h>

#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Diagnostics/Log.h>
#include <EditorBackend/AssetEditing/AssetDocument.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <Localization/Loc.h>
#include <Object/ObjectRegistry.h>
#include <ToolElements/Docking/DockManager.h>
#include <ToolElements/Docking/DockWindowController.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Layout/Overlay.h>
#include <UiWindowHost/Window/UiWindow.h>

// 에셋 창의 내용을 같은 문서로 다시 만든다(Docs/Design/Font 17.4절 —
// AssetEditorWindow::RequestContentRebuild).
namespace rocks::editor {

namespace {

constexpr TextLiteral AssetEditorRebuildFailedText =
    Loc("AssetWindow.Error.Rebuild",
        "The asset window could not be updated and was closed ({Error}). Your changes are kept. "
        "Open the asset again to continue.");

} // namespace

void ShellAssetEditors::RebuildContent(Entry& entry) noexcept {
    // 물음의 주인이 버릴 내용이다. 답이 온 뒤의 Tick에서 한다.
    if (asking_ == &entry || askingSave_ == &entry) {
        return;
    }

    CommitFocus(entry);
    entry.rebuildRequested = false;
    // 확정이 이 창을 닫게 했을 수 있다.
    if (entry.document == nullptr || entry.closing) {
        return;
    }

    ReleaseContent(entry);
    // 탭을 닫거나 내용을 놓으며 패키지가 닫혔을 수 있다.
    if (entry.document == nullptr || entry.closing) {
        return;
    }

    // 놓은 화면이 열어 둔 편집은 끝낼 곳이 없다.
    Result<void> ready = editing_.CancelInteractions(*entry.document);
    if (ready) {
        ready = TakeOutContent(entry);
    }

    if (ready) {
        ready = PutNewContent(entry);
    }

    if (ready) {
        Log::Info(LogEditorFramework, "The asset editor '{Editor}' for {Id} was built again",
                  entry.editorName.View(), entry.id);
        return;
    }

    Log::Error(LogEditorFramework,
               "The asset editor '{Editor}' for {Id} could not be built again ({Error}); its "
               "window closes and the changes stay in the package",
               entry.editorName.View(), entry.id, ErrorCodeName(ready.Error()));
    // 되살리지 못한 배치로 사용자 파일을 덮지 않는다.
    entry.layoutSaved = true;
    ReleaseDocument(entry);
    entry.closing = true;
    ShowError(Text::Format(AssetEditorRebuildFailedText,
                           {{"Error", Text::FromValue(ErrorCodeName(ready.Error()))}}));
}

Result<void> ShellAssetEditors::TakeOutContent(Entry& entry) noexcept {
    // 막대와 툴바의 칸은 명령 목록을 날 포인터로 가리킨다. 열린 메뉴까지 먼저 닫는다.
    if (auto hidden = entry.menuBar->SetShown(false); !hidden) {
        return hidden;
    }

    entry.toolBarRow.Reset();
    if (entry.content.commands) {
        entry.menuBar->RemoveCommands(*entry.content.commands);
    }

    if (entry.content.elementCommands) {
        entry.menuBar->RemoveCommands(*entry.content.elementCommands);
    }

    entry.menuContext.commands = nullptr;
    entry.menuContext.docks = nullptr;
    // 띄운 창과 독 영역을 놓는다. 창 갱신 앞(Tick)이라 바로 빼도 된다.
    if (services_.docks != nullptr) {
        services_.docks->Detach(*entry.window);
    }

    entry.tabs.Clear();
    (void)entry.contentCell->RemoveChild(*entry.content.element);
    (void)entry.toolBarCell->RemoveChild(*entry.toolBarLine);
    entry.toolBarLine.Reset();
    entry.toolBarHost.Reset();
    entry.toolBarEndCell.Reset();
    entry.readOnlyBadge.Reset();

    auto kept = replaced_.TryPushBack(Move(entry.content));
    entry.content = {};
    return kept;
}

Result<void> ShellAssetEditors::PutNewContent(Entry& entry) noexcept {
    EditorPackageSet& set = editing_.Assets().Packages();
    auto object = set.Registry().FindChild(set.Access(), entry.document->Package(), "");
    if (!object) {
        return Result<void>::Failure(object.Error());
    }

    Result<void> ready = MakeContent(entry, object.Value());
    if (ready) {
        ready = entry.contentCell->TryAddSlot(entry.content.element, ShellDrawerCellContentLayer);
    }

    if (ready) {
        ready = PlaceToolBarLine(entry);
    }

    if (!ready) {
        return ready;
    }

    entry.menuContext.commands = entry.content.commands.Get();
    entry.menuContext.docks = entry.content.docks.Get();
    if (entry.content.commands) {
        ready = entry.menuBar->AddCommands(*entry.content.commands);
    }

    if (ready && entry.content.elementCommands) {
        ready = entry.menuBar->AddCommands(*entry.content.elementCommands);
    }

    // 창은 먼저 붙은 명령 목록의 단축키를 먼저 찾는다. 처음 열 때와 같은 차례로 다시 붙인다: 막대의
    // 가속키, 창의 명령, 내용의 명령.
    if (ready) {
        RemoveCommands(entry, *entry.window);
        ready = entry.menuBar->SetShown(true);
    }

    if (ready) {
        ready = AddWindowCommands(entry, *entry.window);
    }

    if (ready) {
        ready = AttachDocks(entry);
    }

    // 새 내용의 배치 묶음을 되살린다. 창을 처음 열 때처럼 독 창 제어에 붙인 뒤다.
    if (ready) {
        entry.layoutSaved = false;
        RestoreLayout(entry);
        ready = BuildToolBar(entry);
    }

    return ready;
}

} // namespace rocks::editor
