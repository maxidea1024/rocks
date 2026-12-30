#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialEditorWindow.h"

#include "Code/MaterialCodeTab.h"
#include "EditorMaterialLog.h"
#include "MaterialDiagnosis.h"
#include "MaterialSelfCheckMenus.h"
#include "MaterialStatsListing.h"
#include "PlatformStats/MaterialPlatformCode.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorFramework/MessageLog/MessageLogListView.h>
#include <EditorFramework/Panels/PanelIcons.h>
#include <EditorFramework/Shell/PanelSelfCheckContext.h>
#include <EditorFramework/Shell/ShellAppliedEdits.h>
#include <EditorMaterial/MaterialEditorIds.h>
#include <Localization/Loc.h>
#include <PlatformWindow/Clipboard.h>
#include <ToolElements/Code/CodeEditor.h>
#include <ToolElements/Controls/ActionButton.h>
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
constexpr StringView CodeCheckPlatformCapture = "MaterialHlslCodePlatform.ppm";
constexpr StringView CodeCheckPlatformRow = "Vulkan SM5";
constexpr StringView CodeCheckQualityRow = "Low Quality";
constexpr StringView CodeCheckMenuRow = "Show in HLSL Code";

} // namespace

Result<void> MaterialEditorWindow::BuildCode(const MaterialEditorWindowArgs& args) noexcept {
    auto tab = SharedPtr<MaterialCodeTab>::TryMake(allocator_, allocator_);
    if (!tab) {
        return Result<void>::Failure(tab.Error());
    }

    // 진단이 없으면 그래프를 언제 읽을지도 알 수 없어 콤보를 두지 않는다.
    if (diagnosis_ && args.platforms) {
        EditorAssetSession& assets = *args.editor->details.assets;
        auto code = UniquePtr<MaterialPlatformCode>::TryMake(
            allocator_, allocator_,
            MaterialPlatformSources{.packages = assets.Packages(),
                                    .index = assets.Service().Index(),
                                    .catalog = *args.catalog,
                                    .material = material_,
                                    .platforms = args.platforms,
                                    .titles = titles_.Get(),
                                    .applied = args.editor->appliedEdits,
                                    .edited = asset_});
        if (!code) {
            return Result<void>::Failure(code.Error());
        }

        platformCode_ = Move(code.Value());
    }

    if (auto started =
            tab.Value()->Start({.diagnosis = diagnosis_.Get(),
                                .platformCode = platformCode_.Get(),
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

    platformCode_.Reset();
}

bool MaterialEditorWindow::IsShowingCode() const noexcept {
    return code_ && docks_ && docks_->IsActiveInGroup(MaterialEditorHlslCodeTab);
}

void MaterialEditorWindow::UpdateCode() noexcept {
    const bool isShown = IsShowingCode();
    if (platformCode_) {
        platformCode_->Update(TranslationRevision(), CanReadGraph(), isShown);
    }

    if (code_) {
        code_->Update(isShown);
    }
}

bool MaterialEditorWindow::CodeNeedsFrames() const noexcept {
    const bool isShown = IsShowingCode();
    return (platformCode_ &&
            platformCode_->NeedsFrames(TranslationRevision(), CanReadGraph(), isShown)) ||
           (code_ && code_->NeedsFrames(isShown));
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
    const bool isPlatformShown = isShown && SelfCheckPlatformCode(context);
    const bool isRestored = docks_->CloseTab(MaterialEditorHlslCodeTab).IsOk() &&
                            docks_->ActivateTab(MaterialEditorStatsTab).IsOk() &&
                            context.drawFrames.Execute();
    if (!isClosed || !isShown || !isRestored) {
        Log::Error(LogEditorMaterial,
                   "Material code self check failed: the HLSL Code tab starts closed and shows the "
                   "shader code");
        return false;
    }

    return isPlatformShown;
}

bool MaterialEditorWindow::SelfCheckPlatformCode(const PanelSelfCheckContext& context) noexcept {
    ui::ActionButton* combo = code_->PlatformButton();
    ui::MenuRow* platform = combo != nullptr && combo->Open() && context.drawFrames.Execute()
                                ? FindMenuRow(combo->MenuContent(), CodeCheckPlatformRow)
                                : nullptr;
    ui::MenuRow* quality = platform != nullptr && platform->Open() && context.drawFrames.Execute()
                               ? FindMenuRow(platform->MenuContent(), CodeCheckQualityRow)
                               : nullptr;
    const bool isCaptured =
        quality != nullptr &&
        (!context.capture.IsBound() || context.capture.Execute(CodeCheckPlatformCapture));
    if (quality != nullptr) {
        quality->Invoke();
    }

    if (combo != nullptr) {
        combo->Close();
    }

    Update();
    const bool isShown = isCaptured && platformCode_->Platform() != nullptr &&
                         !platformCode_->IsPending() && !code_->IsShowingNotice() &&
                         context.drawFrames.Execute();
    code_->Choose(nullptr, material::MaterialQualityLevel::High);
    Update();
    if (!isShown || code_->IsShowingNotice() || !context.drawFrames.Execute()) {
        Log::Error(LogEditorMaterial, "Material code self check failed: a chosen platform and "
                                      "quality shows its shader code");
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
