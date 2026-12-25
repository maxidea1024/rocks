#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialEditorWindow.h"

#include "EditorMaterialLog.h"
#include "MaterialDiagnosis.h"
#include "MaterialEditorCommands.h"
#include "MaterialSelfCheckMenus.h"
#include "NodeTitles/MaterialAssetTitles.h"
#include "PlatformStats/MaterialPlatformChoice.h"
#include "PlatformStats/MaterialPlatformStats.h"
#include "PlatformStats/MaterialPlatformStatsTab.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <EditorFramework/Panels/PanelIcons.h>
#include <EditorFramework/Shell/PanelSelfCheckContext.h>
#include <EditorMaterial/MaterialEditorIds.h>
#include <Localization/Loc.h>
#include <Platform/Clock.h>
#include <PlatformWindow/Clipboard.h>
#include <ShaderCompiler/DevelopmentShaderStatistics.h>
#include <ToolElements/Controls/ActionButton.h>
#include <ToolElements/Docking/DockManager.h>
#include <ToolElements/Docking/DockTabSpawners.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Menus/MenuRow.h>

// 머티리얼 편집기 창의 Platform Stats 탭이다(Docs/Design/MaterialEditor 14.6절 MED93).
namespace rocks::editor {

namespace {

constexpr TextLiteral MaterialEditorPlatformStatsText =
    Loc("MaterialEditor.Tab.PlatformStats", "Platform Stats");

constexpr StringView PlatformCheckCapture = "MaterialPlatformStats.ppm";
constexpr StringView PlatformCheckMenuCapture = "MaterialPlatformStatsMenu.ppm";
constexpr StringView PlatformCheckErrorCapture = "MaterialPlatformStatsError.ppm";
constexpr StringView PlatformCheckCategoryRow = "Desktop";
constexpr StringView PlatformCheckFormatRow = "DirectX SM6";
// self-check가 더 켜는 품질이다. 처음에는 꺼져 있다.
constexpr material::MaterialQualityLevel PlatformCheckQuality = material::MaterialQualityLevel::Low;
// 셰이더 컴파일을 기다리는 한도다(초). 캐시가 빈 첫 실행은 오래 걸린다.
constexpr double PlatformCheckSeconds = 300.0;

} // namespace

Result<void>
MaterialEditorWindow::BuildPlatformStats(const MaterialEditorWindowArgs& args) noexcept {
    // 진단이 없으면(대상을 읽지 못함) 그래프를 언제 읽을지도 알 수 없어 탭이 안내만 보인다.
    if (diagnosis_ && args.platforms && args.platformChoice != nullptr) {
        EditorAssetSession& assets = *args.editor->details.assets;
        auto stats = UniquePtr<MaterialPlatformStats>::TryMake(
            allocator_, allocator_,
            MaterialPlatformStats::Sources{
                .translation = {.packages = assets.Packages(),
                                .index = assets.Service().Index(),
                                .catalog = *args.catalog,
                                .material = material_,
                                .platforms = args.platforms,
                                .titles = titles_.Get()},
                .choice = *args.platformChoice,
                .table = shader::DevelopmentShaderStatistics(),
                .readName = Delegate<Result<void>(String&)>::CreateLambda(
                    [this](String& out) noexcept { return ReadAssetName(out); })});
        if (!stats) {
            return Result<void>::Failure(stats.Error());
        }

        platformStats_ = Move(stats.Value());
    }

    auto tab = SharedPtr<MaterialPlatformStatsTab>::TryMake(allocator_, allocator_);
    if (!tab) {
        return Result<void>::Failure(tab.Error());
    }

    if (auto started =
            tab.Value()->Start({.stats = platformStats_.Get(),
                                .choice = args.platformChoice,
                                .shaper = args.editor->details.shaper,
                                .platform = {.writeClipboardText = &platform::WriteClipboardText}});
        !started) {
        return started;
    }

    platformTab_ = Move(tab.Value());
    platformChoice_ = args.platformChoice;
    return Result<void>::Success();
}

Result<void> MaterialEditorWindow::RegisterPlatformStats(const SharedPtr<ui::TextShaper>& shaper,
                                                         ui::DockManager& area) noexcept {
    auto spawner = ui::MakeDockTabSpawner(allocator_, shaper, MaterialEditorPlatformStatsText,
                                          platformTab_->Content());
    if (!spawner) {
        return Result<void>::Failure(spawner.Error());
    }

    Result<void> ready =
        area.RegisterSpawner(MaterialEditorPlatformStatsTab, Text(MaterialEditorPlatformStatsText),
                             {}, ui::DockRole::Panel, true, true, Move(spawner.Value()));
    return ready ? area.SetTabIcon(MaterialEditorPlatformStatsTab, panel_icons::PlatformStats)
                 : Move(ready);
}

void MaterialEditorWindow::ReleasePlatformStats() noexcept {
    if (platformTab_) {
        platformTab_->Stop();
    }

    // 요청을 거둔다.
    platformStats_.Reset();
    platformChoice_ = nullptr;
}

bool MaterialEditorWindow::IsShowingPlatformStats() const noexcept {
    return platformTab_ && docks_ && docks_->IsActive(MaterialEditorPlatformStatsTab);
}

uint64 MaterialEditorWindow::TranslationRevision() const noexcept {
    return diagnosisCount_ == 0 || !titles_ ? diagnosisCount_
                                            : diagnosisCount_ + titles_->Revision();
}

void MaterialEditorWindow::UpdatePlatformStats() noexcept {
    const bool isShown = IsShowingPlatformStats();
    if (platformStats_) {
        platformStats_->Update(TranslationRevision(), document_->Revision(), CanReadGraph(),
                               isShown, platform::MonotonicNanoseconds());
    }

    if (platformTab_) {
        platformTab_->Update(isShown);
    }
}

bool MaterialEditorWindow::PlatformStatsNeedFrames() const noexcept {
    const bool isShown = IsShowingPlatformStats();
    return (platformStats_ && platformStats_->NeedsFrames(
                                  TranslationRevision(), document_->Revision(), CanReadGraph(),
                                  isShown, platform::MonotonicNanoseconds())) ||
           (platformTab_ && platformTab_->NeedsFrames(isShown));
}

usize MaterialEditorWindow::ChosenPlatformColumns() const noexcept {
    usize platforms = 0;
    for (const MaterialPlatform& platform : platformStats_->Platforms().items) {
        platforms += platformChoice_->IsShown(platform) ? 1 : 0;
    }

    usize qualities = 0;
    for (const material::MaterialQualityLevel quality : MaterialPlatformQualities) {
        qualities += platformChoice_->IsShown(quality) ? 1 : 0;
    }

    return platforms * qualities;
}

bool MaterialEditorWindow::WaitForPlatformStats(const PanelSelfCheckContext& context) noexcept {
    const double frequency = static_cast<double>(platform::MonotonicTickFrequency());
    const uint64 start = platform::MonotonicTicks();
    // self-test의 프레임은 확장의 갱신을 부르지 않을 수 있다.
    for (Update(); platformStats_->IsWorking(TranslationRevision()); Update()) {
        if (!platformStats_->View().isServed) {
            Log::Error(LogEditorMaterial,
                       "The shaders of the Platform Stats tab cannot be compiled in this shell");
            return false;
        }

        const double elapsed = static_cast<double>(platform::MonotonicTicks() - start) / frequency;
        if (elapsed > PlatformCheckSeconds || !context.drawFrames.Execute()) {
            return false;
        }
    }

    return context.drawFrames.Execute();
}

bool MaterialEditorWindow::SelfCheckPlatformStats(const PanelSelfCheckContext& context) noexcept {
    const auto report = [](StringView what) noexcept {
        Log::Error(LogEditorMaterial, "Material platform stats self check failed: {Check}", what);
        return false;
    };
    // 실행 중 컴파일할 수 없는 셸은 번역의 수만 보인다. self-test의 셸은 컴파일한다.
    const bool isOpened = !docks_->IsOpen(MaterialEditorPlatformStatsTab) &&
                          commands_->Execute(MaterialEditorPlatformStatsCommand) &&
                          commands_->IsChecked(MaterialEditorPlatformStatsCommand) &&
                          IsShowingPlatformStats();
    if (!isOpened || !platformStats_) {
        return report("the Platform Stats command opens the tab");
    }

    // 사용자가 고른 것을 읽지도 바꾸지도 않는다.
    platformChoice_->BeginTrial();
    const bool isAdded = platformChoice_->Show(PlatformCheckQuality, true).IsOk();
    const usize columns = ChosenPlatformColumns();
    bool isShown = isAdded && columns != 0 && WaitForPlatformStats(context) &&
                   platformStats_->View().columns.Size() == columns &&
                   !platformTab_->Grid().ColumnWidths().IsEmpty() &&
                   platformTab_->CopyButton()->IsEnabled();
    for (const MaterialPlatformColumn& column : platformStats_->View().columns) {
        isShown = isShown && !column.HasErrors();
    }

    isShown =
        isShown && (!context.capture.IsBound() || context.capture.Execute(PlatformCheckCapture));
    // 갈래의 하위 메뉴까지 펼친 모습이다.
    ui::ActionButton& settings = *platformTab_->SettingsButton();
    ui::MenuRow* category = settings.Open() && context.drawFrames.Execute()
                                ? FindMenuRow(settings.MenuContent(), PlatformCheckCategoryRow)
                                : nullptr;
    const bool isMenuShown =
        category != nullptr && category->Open() && context.drawFrames.Execute() &&
        FindMenuRow(category->MenuContent(), PlatformCheckFormatRow) != nullptr &&
        (!context.capture.IsBound() || context.capture.Execute(PlatformCheckMenuCapture));
    settings.Close();
    platformChoice_->EndTrial();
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
    if (!platformStats_) {
        Log::Error(LogEditorMaterial,
                   "Material platform stats self check failed: the tab has no stats");
        return false;
    }

    platformChoice_->BeginTrial();
    const bool isOpened =
        docks_->OpenTab(MaterialEditorPlatformStatsTab).IsOk() && WaitForPlatformStats(context);
    bool hasErrors = false;
    for (const MaterialPlatformColumn& column : platformStats_->View().columns) {
        hasErrors = hasErrors || column.HasErrors();
    }

    const bool isShown =
        isOpened && hasErrors && platformTab_->NoticeCount() != 0 &&
        (!context.capture.IsBound() || context.capture.Execute(PlatformCheckErrorCapture));
    platformChoice_->EndTrial();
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
