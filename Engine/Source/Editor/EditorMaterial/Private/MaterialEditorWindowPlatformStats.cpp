#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialEditorWindow.h"

#include "EditorMaterialLog.h"
#include "Instances/MaterialDerivedInstances.h"
#include "MaterialDiagnosis.h"
#include "MaterialEditorCVars.h"
#include "MaterialEditorCommands.h"
#include "MaterialSelfCheckMenus.h"
#include "NodeTitles/MaterialAssetTitles.h"
#include "PlatformStats/MaterialPlatformChoice.h"
#include "PlatformStats/MaterialPlatformStatsPanel.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <EditorFramework/Shell/PanelSelfCheckContext.h>
#include <EditorFramework/Shell/ShellAppliedEdits.h>
#include <EditorMaterial/MaterialEditorIds.h>
#include <ShaderCompiler/DevelopmentShaderStatistics.h>
#include <ToolElements/Controls/ActionButton.h>
#include <ToolElements/Docking/DockManager.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Menus/MenuRow.h>

// 머티리얼 편집기 창의 Platform Stats 탭이다(Docs/Design/MaterialEditor 14.6절 MED93).
namespace rocks::editor {

namespace {

constexpr StringView PlatformCheckCapture = "MaterialPlatformStats.ppm";
constexpr StringView PlatformCheckMenuCapture = "MaterialPlatformStatsMenu.ppm";
constexpr StringView PlatformCheckErrorCapture = "MaterialPlatformStatsError.ppm";
constexpr StringView PlatformCheckCategoryRow = "Desktop";
constexpr StringView PlatformCheckFormatRow = "DirectX SM6";
// self-check가 더 켜는 품질이다. 처음에는 꺼져 있다.
constexpr material::MaterialQualityLevel PlatformCheckQuality = material::MaterialQualityLevel::Low;

} // namespace

Result<void>
MaterialEditorWindow::BuildPlatformStats(const MaterialEditorWindowArgs& args) noexcept {
    auto panel = UniquePtr<MaterialPlatformStatsPanel>::TryMake(allocator_, allocator_);
    if (!panel) {
        return Result<void>::Failure(panel.Error());
    }

    platformStats_ = Move(panel.Value());
    MaterialPlatformStatsPanel::Args panelArgs{.choice = args.platformChoice,
                                               .shaper = args.editor->details.shaper};
    // 진단이 없으면(대상을 읽지 못함) 그래프를 언제 읽을지도 알 수 없어 탭이 안내만 보인다.
    if (!diagnosis_ || !args.platforms || args.platformChoice == nullptr) {
        return platformStats_->Build(Move(panelArgs));
    }

    EditorAssetSession& assets = *args.editor->details.assets;
    MaterialPlatformStats::Sources sources{
        .translation = {.packages = assets.Packages(),
                        .index = assets.Service().Index(),
                        .catalog = *args.catalog,
                        .material = material_,
                        .platforms = args.platforms,
                        .titles = titles_.Get(),
                        .applied = args.editor->appliedEdits,
                        .edited = asset_},
        .choice = *args.platformChoice,
        .table = shader::DevelopmentShaderStatistics(),
        .readName = Delegate<Result<void>(String&)>::CreateLambda(
            [this](String& out) noexcept { return ReadAssetName(out); }),
        .listDerived = Delegate<Result<void>(Array<MaterialPlatformSubject>&)>::CreateLambda(
            [this](Array<MaterialPlatformSubject>& out) noexcept {
                return ListMaterialDerivedInstances(assets_->Packages(), assets_->Service().Index(),
                                                    asset_, MaxMaterialDerivedInstances(), out);
            })};
    panelArgs.sources = &sources;
    return platformStats_->Build(Move(panelArgs));
}

MaterialPlatformStatsTab* MaterialEditorWindow::PlatformStats() const noexcept {
    return platformStats_ ? platformStats_->Tab() : nullptr;
}

uint64 MaterialEditorWindow::TranslationRevision() const noexcept {
    return diagnosisCount_ == 0 || !titles_ ? diagnosisCount_
                                            : diagnosisCount_ + titles_->Revision();
}

void MaterialEditorWindow::UpdatePlatformStats() noexcept {
    if (platformStats_) {
        platformStats_->Update({.materialRevision = TranslationRevision(),
                                .documentRevision = document_->Revision(),
                                .canRead = CanReadGraph()});
    }
}

bool MaterialEditorWindow::PlatformStatsNeedFrames() const noexcept {
    return platformStats_ && platformStats_->NeedsFrames({.materialRevision = TranslationRevision(),
                                                          .documentRevision = document_->Revision(),
                                                          .canRead = CanReadGraph()});
}

bool MaterialEditorWindow::SelfCheckPlatformStats(const PanelSelfCheckContext& context) noexcept {
    const auto report = [](StringView what) noexcept {
        Log::Error(LogEditorMaterial, "Material platform stats self check failed: {Check}", what);
        return false;
    };
    // 실행 중 컴파일할 수 없는 셸은 번역의 수만 보인다. self-test의 셸은 컴파일한다.
    MaterialPlatformStats* stats = platformStats_ ? platformStats_->Stats() : nullptr;
    const bool isOpened = !docks_->IsOpen(MaterialEditorPlatformStatsTab) &&
                          commands_->Execute(MaterialEditorPlatformStatsCommand) &&
                          commands_->IsChecked(MaterialEditorPlatformStatsCommand) &&
                          platformStats_ && platformStats_->IsShown();
    if (!isOpened || stats == nullptr) {
        return report("the Platform Stats command opens the tab");
    }

    MaterialPlatformChoice& choice = *platformStats_->Choice();
    MaterialPlatformStatsTab& tab = *platformStats_->Tab();
    const auto update = Delegate<void()>::CreateRaw(this, &MaterialEditorWindow::Update);

    // 사용자가 고른 것을 읽지도 바꾸지도 않는다.
    choice.BeginTrial();
    const bool isAdded = choice.Show(PlatformCheckQuality, true).IsOk();
    const usize columns = platformStats_->ChosenColumns();
    bool isShown = isAdded && columns != 0 && platformStats_->WaitForCheck(context, update) &&
                   stats->View().columns.Size() == columns &&
                   !tab.Grid().ColumnWidths().IsEmpty() && tab.CopyButton()->IsEnabled();
    for (const MaterialPlatformColumn& column : stats->View().columns) {
        isShown = isShown && !column.HasErrors();
    }

    isShown =
        isShown && (!context.capture.IsBound() || context.capture.Execute(PlatformCheckCapture));
    // 갈래의 하위 메뉴까지 펼친 모습이다.
    ui::ActionButton& settings = *tab.SettingsButton();
    ui::MenuRow* category = settings.Open() && context.drawFrames.Execute()
                                ? FindMenuRow(settings.MenuContent(), PlatformCheckCategoryRow)
                                : nullptr;
    const bool isMenuShown =
        category != nullptr && category->Open() && context.drawFrames.Execute() &&
        FindMenuRow(category->MenuContent(), PlatformCheckFormatRow) != nullptr &&
        (!context.capture.IsBound() || context.capture.Execute(PlatformCheckMenuCapture));
    settings.Close();
    choice.EndTrial();
    const bool isRestored = commands_->Execute(MaterialEditorPlatformStatsCommand) &&
                            !docks_->IsOpen(MaterialEditorPlatformStatsTab) &&
                            docks_->ActivateTab(MaterialEditorStatsTab).IsOk() &&
                            context.drawFrames.Execute();
    if (!isShown) {
        return report("every chosen platform and quality has a column without errors");
    }

    if (!isMenuShown) {
        return report("the Settings menu opens");
    }

    return isRestored || report("the Platform Stats command closes the tab");
}

bool MaterialEditorWindow::SelfCheckPlatformErrors(const PanelSelfCheckContext& context) noexcept {
    const MaterialPlatformStats* stats = platformStats_ ? platformStats_->Stats() : nullptr;
    if (stats == nullptr) {
        Log::Error(LogEditorMaterial,
                   "Material platform stats self check failed: the tab has no stats");
        return false;
    }

    platformStats_->Choice()->BeginTrial();
    const bool isOpened =
        docks_->OpenTab(MaterialEditorPlatformStatsTab).IsOk() &&
        platformStats_->WaitForCheck(
            context, Delegate<void()>::CreateRaw(this, &MaterialEditorWindow::Update));
    bool hasErrors = false;
    for (const MaterialPlatformColumn& column : stats->View().columns) {
        hasErrors = hasErrors || column.HasErrors();
    }

    const bool isShown =
        isOpened && hasErrors && platformStats_->Tab()->NoticeCount() != 0 &&
        (!context.capture.IsBound() || context.capture.Execute(PlatformCheckErrorCapture));
    platformStats_->Choice()->EndTrial();
    const bool isRestored = docks_->CloseTab(MaterialEditorPlatformStatsTab).IsOk() &&
                            docks_->ActivateTab(MaterialEditorStatsTab).IsOk() &&
                            context.drawFrames.Execute();
    if (!isShown || !isRestored) {
        Log::Error(LogEditorMaterial, "Material platform stats self check failed: a shader error "
                                      "is told above the table");
        return false;
    }

    return true;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
