#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialInstanceWindow.h"

#include "../EditorMaterialLog.h"
#include "../NodeTitles/MaterialAssetTitles.h"
#include "../PlatformStats/MaterialPlatformChoice.h"
#include "../PlatformStats/MaterialPlatformStatsPanel.h"
#include "MaterialInstanceEditing.h"

#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/AssetService.h>
#include <Core/Delegate.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorFramework/Shell/AssetEditorExtension.h>
#include <EditorFramework/Shell/PanelSelfCheckContext.h>
#include <EditorFramework/Shell/ShellAppliedEdits.h>
#include <EditorMaterial/MaterialEditorIds.h>
#include <MaterialCook/MaterialCookCatalog.h>
#include <ShaderCompiler/DevelopmentShaderStatistics.h>
#include <ToolElements/Docking/DockManager.h>
#include <UiFramework/Application/Commands.h>

// 인스턴스 창의 Platform Stats 탭이다(Docs/Design/MaterialEditor 15.5b절).
namespace rocks::editor {

namespace {

constexpr StringView InstanceCheckStatsCaptureName = "MaterialInstanceStats.ppm";

} // namespace

Result<void>
MaterialInstanceWindow::BuildPlatformStats(const MaterialInstanceWindowArgs& args) noexcept {
    auto panel = UniquePtr<MaterialPlatformStatsPanel>::TryMake(allocator_, allocator_);
    if (!panel) {
        return Result<void>::Failure(panel.Error());
    }

    platformStats_ = Move(panel.Value());
    MaterialPlatformStatsPanel::Args panelArgs{.choice = args.platformChoice,
                                               .shaper = args.editor->details.shaper};
    // 셰이더 형식을 읽지 못했으면 탭이 안내만 보인다.
    if (!args.platforms || args.platformChoice == nullptr) {
        return platformStats_->Build(Move(panelArgs));
    }

    MaterialPlatformStats::Sources sources{
        .translation = {.packages = assets_->Packages(),
                        .index = assets_->Service().Index(),
                        .catalog = *args.catalog,
                        .material = instance_,
                        .platforms = args.platforms,
                        .applied = args.editor->appliedEdits},
        .choice = *args.platformChoice,
        .table = shader::DevelopmentShaderStatistics(),
        .readName = Delegate<Result<void>(String&)>::CreateLambda([this](String& out) noexcept {
            const auto named = ReadMaterialAssetName(allocator_, assets_->Service().Index(),
                                                     assets_->Packages(), asset_, out);
            return named ? Result<void>::Success() : Result<void>::Failure(named.Error());
        })};
    panelArgs.sources = &sources;
    return platformStats_->Build(Move(panelArgs));
}

MaterialPlatformStatsPanel::Input MaterialInstanceWindow::PlatformStatsInput() const noexcept {
    // 끄는 중의 값은 놓은 뒤에 읽는다.
    const uint64 revision = editing_->Revision();
    return {.materialRevision = revision,
            .documentRevision = revision,
            .canRead = !editing_->IsDragging()};
}

void MaterialInstanceWindow::UpdatePlatformStats() noexcept {
    if (platformStats_) {
        platformStats_->Update(PlatformStatsInput());
    }
}

bool MaterialInstanceWindow::PlatformStatsNeedFrames() const noexcept {
    return platformStats_ && platformStats_->NeedsFrames(PlatformStatsInput());
}

bool MaterialInstanceWindow::CheckPlatformStats(const PanelSelfCheckContext& context) noexcept {
    const bool isOpened = !docks_->IsOpen(MaterialInstanceEditorPlatformStatsTab) &&
                          commands_->Execute(MaterialInstanceEditorPlatformStatsCommand) &&
                          commands_->IsChecked(MaterialInstanceEditorPlatformStatsCommand) &&
                          platformStats_->IsShown();
    const MaterialPlatformStats* stats = platformStats_->Stats();
    if (!isOpened || stats == nullptr) {
        return false;
    }

    // 사용자가 고른 것을 읽지도 바꾸지도 않는다.
    MaterialPlatformChoice& choice = *platformStats_->Choice();
    choice.BeginTrial();
    const usize columns = platformStats_->ChosenColumns();
    bool isShown =
        columns != 0 &&
        platformStats_->WaitForCheck(
            context, Delegate<void()>::CreateRaw(this, &MaterialInstanceWindow::Update)) &&
        stats->View().columns.Size() == columns;
    for (const MaterialPlatformColumn& column : stats->View().columns) {
        isShown = isShown && !column.HasErrors();
    }

    isShown = isShown && context.capture.Execute(InstanceCheckStatsCaptureName);
    choice.EndTrial();
    return commands_->Execute(MaterialInstanceEditorPlatformStatsCommand) &&
           !docks_->IsOpen(MaterialInstanceEditorPlatformStatsTab) &&
           context.drawFrames.Execute() && isShown;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
