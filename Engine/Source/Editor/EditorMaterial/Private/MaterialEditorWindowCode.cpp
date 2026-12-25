#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialEditorWindow.h"

#include "Code/MaterialCodeTab.h"
#include "EditorMaterialLog.h"
#include "MaterialDiagnosis.h"
#include "MaterialSelfCheckMenus.h"
#include "MaterialStatsListing.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorFramework/MessageLog/MessageLogListView.h>
#include <EditorFramework/Panels/PanelIcons.h>
#include <EditorFramework/Shell/PanelSelfCheckContext.h>
#include <EditorMaterial/MaterialEditorIds.h>
#include <Localization/Loc.h>
#include <PlatformWindow/Clipboard.h>
#include <ToolElements/Code/CodeEditor.h>
#include <ToolElements/Docking/DockManager.h>
#include <ToolElements/Docking/DockTabSpawners.h>
#include <UiFramework/Menus/MenuRow.h>
#include <UiFramework/Popups/MenuAnchor.h>

// 머티리얼 편집기 창의 HLSL Code 탭이다(Docs/Design/MaterialEditor 14.4절 MED90·MED94).
namespace rocks::editor {

namespace {

constexpr TextLiteral MaterialEditorHlslCodeText = Loc("MaterialEditor.Tab.HlslCode", "HLSL Code");

constexpr StringView CodeCheckCapture = "MaterialHlslCode.ppm";
constexpr StringView CodeCheckMenuCapture = "MaterialStatsRowMenu.ppm";
constexpr StringView CodeCheckErrorCapture = "MaterialHlslCodeError.ppm";
constexpr StringView CodeCheckMenuRow = "Show in HLSL Code";

} // namespace

Result<void> MaterialEditorWindow::BuildCode(const MaterialEditorWindowArgs& args) noexcept {
    auto tab = SharedPtr<MaterialCodeTab>::TryMake(allocator_, allocator_);
    if (!tab) {
        return Result<void>::Failure(tab.Error());
    }

    if (auto started =
            tab.Value()->Start({.diagnosis = diagnosis_.Get(),
                                .shaper = args.editor->details.shaper,
                                .platform = {.readClipboardText = &platform::ReadClipboardText,
                                             .writeClipboardText = &platform::WriteClipboardText}});
        !started) {
        return started;
    }

    code_ = Move(tab.Value());
    stats_->SetCodeTab(code_);
    return Result<void>::Success();
}

Result<void> MaterialEditorWindow::RegisterCode(const SharedPtr<ui::TextShaper>& shaper,
                                                ui::DockManager& area) noexcept {
    auto spawner =
        ui::MakeDockTabSpawner(allocator_, shaper, MaterialEditorHlslCodeText, code_->Content());
    if (!spawner) {
        return Result<void>::Failure(spawner.Error());
    }

    Result<void> ready =
        area.RegisterSpawner(MaterialEditorHlslCodeTab, Text(MaterialEditorHlslCodeText), {},
                             ui::DockRole::Panel, true, true, Move(spawner.Value()));
    return ready ? area.SetTabIcon(MaterialEditorHlslCodeTab, panel_icons::ShaderCode)
                 : Move(ready);
}

void MaterialEditorWindow::ReleaseCode() noexcept {
    if (code_) {
        code_->Stop();
    }
}

bool MaterialEditorWindow::IsShowingCode() const noexcept {
    return code_ && docks_ && docks_->IsActive(MaterialEditorHlslCodeTab);
}

bool MaterialEditorWindow::SelfCheckCode(const PanelSelfCheckContext& context) noexcept {
    const bool isClosed = !docks_->IsOpen(MaterialEditorHlslCodeTab);
    const bool isOpened = docks_->OpenTab(MaterialEditorHlslCodeTab).IsOk();
    // self-test의 프레임은 확장의 갱신을 부르지 않을 수 있다.
    Update();
    const bool isShown = isOpened && IsShowingCode() && !code_->IsShowingNotice() &&
                         code_->Editor()->View().Document().LineCount() > 1 &&
                         context.drawFrames.Execute() &&
                         (!context.capture.IsBound() || context.capture.Execute(CodeCheckCapture));
    const bool isRestored = docks_->CloseTab(MaterialEditorHlslCodeTab).IsOk() &&
                            docks_->ActivateTab(MaterialEditorStatsTab).IsOk() &&
                            context.drawFrames.Execute();
    if (!isClosed || !isShown || !isRestored) {
        Log::Error(LogEditorMaterial,
                   "Material code self check failed: the HLSL Code tab starts closed and shows the "
                   "shader code");
        return false;
    }

    return true;
}

bool MaterialEditorWindow::SelfCheckCodeError(const PanelSelfCheckContext& context) noexcept {
    ui::MenuAnchor& menu = *statsView_->RowMenu();
    const bool isMenuOpen =
        statsView_->SelectRow(0).IsOk() && menu.Open().IsOk() && context.drawFrames.Execute() &&
        (!context.capture.IsBound() || context.capture.Execute(CodeCheckMenuCapture));
    ui::MenuRow* row = isMenuOpen ? FindMenuRow(menu.MenuContent(), CodeCheckMenuRow) : nullptr;
    if (row != nullptr) {
        row->Invoke();
    }

    menu.Close();
    const ui::CodeView& view = code_->Editor()->View();
    const bool isShown =
        row != nullptr && context.drawFrames.Execute() && IsShowingCode() &&
        !view.Diagnostics().IsEmpty() &&
        view.Selection().caret.line + 1 == diagnosis_->SourceLine(0) &&
        (!context.capture.IsBound() || context.capture.Execute(CodeCheckErrorCapture));
    const bool isRestored = docks_->CloseTab(MaterialEditorHlslCodeTab).IsOk() &&
                            docks_->ActivateTab(MaterialEditorStatsTab).IsOk() &&
                            context.drawFrames.Execute();
    if (!isShown || !isRestored) {
        Log::Error(LogEditorMaterial,
                   "Material code self check failed: the menu of a shader error leads to its line");
        return false;
    }

    return true;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
