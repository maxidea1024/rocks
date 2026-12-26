#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialPlatformStatsPanel.h"

#include "../EditorMaterialLog.h"
#include "MaterialPlatformChoice.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorFramework/Panels/PanelIcons.h>
#include <EditorFramework/Shell/PanelSelfCheckContext.h>
#include <Localization/Loc.h>
#include <Platform/Clock.h>
#include <PlatformWindow/Clipboard.h>
#include <ToolElements/Docking/DockManager.h>
#include <ToolElements/Docking/DockTabSpawners.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::editor {

namespace {

constexpr TextLiteral PlatformStatsTabText =
    Loc("MaterialEditor.Tab.PlatformStats", "Platform Stats");
// 셰이더 컴파일을 기다리는 한도다(초). 캐시가 빈 첫 실행은 오래 걸린다.
constexpr double PlatformStatsCheckSeconds = 300.0;

} // namespace

MaterialPlatformStatsPanel::MaterialPlatformStatsPanel(Allocator& allocator) noexcept
    : allocator_(allocator) {
}

MaterialPlatformStatsPanel::~MaterialPlatformStatsPanel() noexcept {
    Release();
}

Result<void> MaterialPlatformStatsPanel::Build(Args&& args) noexcept {
    if (tab_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    bool hasDerivedInstances = false;
    if (args.sources != nullptr && args.choice != nullptr) {
        hasDerivedInstances = args.sources->listDerived.IsBound();
        auto stats =
            UniquePtr<MaterialPlatformStats>::TryMake(allocator_, allocator_, Move(*args.sources));
        if (!stats) {
            return Result<void>::Failure(stats.Error());
        }

        stats_ = Move(stats.Value());
    }

    auto tab = SharedPtr<MaterialPlatformStatsTab>::TryMake(allocator_, allocator_);
    if (!tab) {
        return Result<void>::Failure(tab.Error());
    }

    if (auto started =
            tab.Value()->Start({.stats = stats_.Get(),
                                .choice = args.choice,
                                .hasDerivedInstances = hasDerivedInstances,
                                .shaper = args.shaper,
                                .platform = {.writeClipboardText = &platform::WriteClipboardText}});
        !started) {
        return started;
    }

    tab_ = Move(tab.Value());
    shaper_ = Move(args.shaper);
    choice_ = args.choice;
    return Result<void>::Success();
}

Result<void> MaterialPlatformStatsPanel::Register(const SharedPtr<ui::DockManager>& docks,
                                                  StringView tab) noexcept {
    if (!tab_ || !docks) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    auto spawner =
        ui::MakeDockTabSpawner(allocator_, shaper_, PlatformStatsTabText, tab_->Content());
    if (!spawner) {
        return Result<void>::Failure(spawner.Error());
    }

    Result<void> ready =
        docks->RegisterSpawner(tab, Text(PlatformStatsTabText), {}, ui::DockRole::Panel, true, true,
                               Move(spawner.Value()));
    if (ready) {
        ready = docks->SetTabIcon(tab, panel_icons::PlatformStats);
    }

    if (ready) {
        docks_ = docks;
        name_ = tab;
    }

    return ready;
}

void MaterialPlatformStatsPanel::Release() noexcept {
    if (tab_) {
        tab_->Stop();
    }

    // 요청을 거둔다.
    stats_.Reset();
    choice_ = nullptr;
    docks_.Reset();
}

bool MaterialPlatformStatsPanel::IsShown() const noexcept {
    return docks_ && docks_->IsActiveInGroup(name_);
}

void MaterialPlatformStatsPanel::Update(const Input& input) noexcept {
    const bool isShown = IsShown();
    materialRevision_ = input.materialRevision;
    if (stats_) {
        stats_->Update(input.materialRevision, input.documentRevision, input.canRead, isShown,
                       platform::MonotonicNanoseconds());
    }

    if (tab_) {
        tab_->Update(isShown);
    }
}

bool MaterialPlatformStatsPanel::NeedsFrames(const Input& input) const noexcept {
    const bool isShown = IsShown();
    return (stats_ &&
            stats_->NeedsFrames(input.materialRevision, input.documentRevision, input.canRead,
                                isShown, platform::MonotonicNanoseconds())) ||
           (tab_ && tab_->NeedsFrames(isShown));
}

usize MaterialPlatformStatsPanel::ChosenColumns() const noexcept {
    if (!stats_) {
        return 0;
    }

    usize platforms = 0;
    for (const MaterialPlatform& platform : stats_->Platforms().items) {
        platforms += choice_->IsShown(platform) ? 1 : 0;
    }

    usize qualities = 0;
    for (const material::MaterialQualityLevel quality : MaterialPlatformQualities) {
        qualities += choice_->IsShown(quality) ? 1 : 0;
    }

    return platforms * qualities;
}

bool MaterialPlatformStatsPanel::WaitForCheck(const PanelSelfCheckContext& context,
                                              const Delegate<void()>& update) const noexcept {
    if (!stats_) {
        return false;
    }

    const double frequency = static_cast<double>(platform::MonotonicTickFrequency());
    const uint64 start = platform::MonotonicTicks();
    // self-test의 프레임은 확장의 갱신을 부르지 않을 수 있다.
    for (update.Execute(); stats_->IsWorking(materialRevision_); update.Execute()) {
        if (!stats_->View().isServed) {
            Log::Error(LogEditorMaterial,
                       "The shaders of the Platform Stats tab cannot be compiled in this shell");
            return false;
        }

        const double elapsed = static_cast<double>(platform::MonotonicTicks() - start) / frequency;
        if (elapsed > PlatformStatsCheckSeconds || !context.drawFrames.Execute()) {
            return false;
        }
    }

    return context.drawFrames.Execute();
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
