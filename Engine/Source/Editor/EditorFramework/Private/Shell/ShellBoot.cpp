#include "ShellBoot.h"

#include "../Projects/CreatedProjectPaths.h"
#include "../Projects/RecentProjects.h"

#include <EditorFramework/EditorFrameworkLog.h>
#include <EditorFramework/Style/StrataStyle.h>

#include <ConsoleUi/ConsoleSession.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Text/String.h>
#include <EditorShellApi/EditorShell.h>
#include <HostConfig/HostSettings.h>
#include <PlatformWindow/Window.h>
#include <UiCore/StyleRegistry.h>
#include <UiCore/StyleSet.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiWindowHost/Window/UiWindow.h>
#include <UiWindowHost/Window/UiWindowSet.h>

namespace rocks::editor {

PanelLabelFactory MakeLabelFactory(Allocator& allocator,
                                   const SharedPtr<ui::TextShaper>& shaper) noexcept {
    Allocator* labels = &allocator;
    return PanelLabelFactory::CreateLambda(
        [labels, shaper](const Text& text, const ui::FontStyle& style) noexcept {
            auto label = ui::MakeStyledLabel(*labels, shaper, text, style);
            if (!label) {
                Log::Error(LogEditorFramework, "A shell label could not be made ({Error}): {Text}",
                           ErrorCodeName(label.Error()), text.SourcePattern());
            }

            return label;
        });
}

Result<ShellStyles> MakeShellStyles(Allocator& allocator) noexcept {
    auto registry = ui::CreateStandardStyleRegistry(allocator);
    if (!registry) {
        return Result<ShellStyles>::Failure(registry.Error());
    }

    auto strata = SharedPtr<ui::StyleSet>::TryMake(allocator, allocator);
    if (!strata) {
        return Result<ShellStyles>::Failure(strata.Error());
    }

    Result<void> added = AddStrataStyles(*strata.Value());
    if (added) {
        added = registry.Value()->Register(StrataStyleName, strata.Value());
    }

    if (!added) {
        return Result<ShellStyles>::Failure(added.Error());
    }

    return Result<ShellStyles>::Success({.registry = registry.Value(), .strata = strata.Value()});
}

// UE는 게임 경로가 첫 프레임 뒤 시작 화면을 닫고 에디터는 주 창을 만들기 전에 닫는다 — Strata는
// 게임 경로처럼 늦게 닫는다.
Result<void> ShowAfterSplash(const EditorShellArgs& args, ui::UiWindowSet& windows,
                             ui::UiWindow& primary) noexcept {
    bool painted = false;
    bool shown = false;
    while (!primary.NativeWindow().IsCloseRequested()) {
        auto stepped = windows.Step();
        if (!stepped) {
            Log::Error(LogEditorFramework, "The shell frame failed before showing ({Error})",
                       ErrorCodeName(stepped.Error()));
            args.hideSplash(args.splash);
            return Result<void>::Failure(stepped.Error());
        }

        if (shown && stepped.Value()) {
            args.hideSplash(args.splash);
            return Result<void>::Success();
        }

        painted = painted || stepped.Value();
        if (!shown && painted && args.canHideSplash(args.splash)) {
            // 보이면 창이 다시 그리기를 요청하므로 다음 Step이 그린다.
            primary.NativeWindow().ShowAndActivate();
            shown = true;
            continue;
        }

        if (!stepped.Value()) {
            platform::WaitForMessages(SplashPollMilliseconds);
        }
    }

    args.hideSplash(args.splash);
    return Result<void>::Success();
}

Result<void> ShowFirstFrame(const EditorShellArgs& args, ui::UiWindowSet& windows,
                            ui::UiWindow& primary) noexcept {
    if (args.splash != nullptr) {
        return ShowAfterSplash(args, windows, primary);
    }

    while (!primary.NativeWindow().IsCloseRequested()) {
        auto stepped = windows.Step();
        if (!stepped) {
            Log::Error(LogEditorFramework, "The first shell frame failed ({Error})",
                       ErrorCodeName(stepped.Error()));
            return Result<void>::Failure(stepped.Error());
        }

        if (stepped.Value()) {
            break;
        }

        platform::WaitForMessages(SplashPollMilliseconds);
    }

    return Result<void>::Success();
}

bool LoadRecentProjects(Allocator& allocator, RecentProjects& recent) noexcept {
    String directory(allocator);
    auto found = UserDataDirectory(directory);
    if (found) {
        found = directory.TryAppend(RecentProjectsDirectory);
    }

    if (found) {
        auto loaded = recent.Load(directory.View());
        found = loaded ? Result<void>::Success() : Result<void>::Failure(loaded.Error());
    }

    if (!found) {
        Log::Warning(LogEditorFramework,
                     "The recent project list could not be loaded ({Error}); it is not kept this "
                     "run",
                     ErrorCodeName(found.Error()));
        return false;
    }

    return true;
}

void LoadCreatedProjectPaths(Allocator& allocator, CreatedProjectPaths& created) noexcept {
    String directory(allocator);
    auto found = UserDataDirectory(directory);
    if (found) {
        found = directory.TryAppend(RecentProjectsDirectory);
    }

    if (found) {
        auto loaded = created.Load(directory.View());
        found = loaded ? Result<void>::Success() : Result<void>::Failure(loaded.Error());
    }

    if (!found) {
        Log::Warning(LogEditorFramework,
                     "The created project locations could not be loaded ({Error}); they are not "
                     "kept this run",
                     ErrorCodeName(found.Error()));
    }
}

void LoadConsoleHistory(Allocator& allocator, ui::ConsoleSession& console) noexcept {
    String directory(allocator);
    auto found = UserDataDirectory(directory);
    if (found) {
        found = directory.TryAppend(RecentProjectsDirectory);
    }

    if (!found) {
        Log::Warning(LogEditorFramework,
                     "The console history folder was not found ({Error}); the history is kept for "
                     "this run only",
                     ErrorCodeName(found.Error()));
        return;
    }

    console.EnableHistoryFile(directory.View());
}

} // namespace rocks::editor
