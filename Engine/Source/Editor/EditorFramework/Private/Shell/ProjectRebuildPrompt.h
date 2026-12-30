#pragma once

#include <Base/Types.h>
#include <Localization/Loc.h>
#include <UiFramework/Text/CommonText.h>

namespace rocks::editor {

// 다시 빌드 창 문구다(Docs/Design/RocksStrata 30.4절 7 ST7d3).
inline constexpr TextLiteral ProjectRebuildTitleText =
    Loc("Shell.ProjectRebuild.Title", "Rebuild Project Modules");
inline constexpr TextLiteral ProjectRebuildMessageText =
    Loc("Shell.ProjectRebuild.Message", "The game modules of {Project} could not be loaded.",
        {.note = "Project is the project name."});
inline constexpr TextLiteral ProjectRebuildModulesText = Loc(
    "Shell.ProjectRebuild.Modules", "Rebuilding the project's Editor target makes these modules:");
inline constexpr TextLiteral ProjectRebuildMoreModulesText =
    Loc("Shell.ProjectRebuild.MoreModules", "and {Count} more",
        {.note = "Count is the number of modules not listed."});
inline constexpr TextLiteral ProjectRebuildToolMissingText =
    Loc("Shell.ProjectRebuild.ToolMissing",
        "This Rocks Strata is not part of an installed SDK; open the project with the SDK's Rocks "
        "Strata");
inline constexpr TextLiteral ProjectRebuildBuildingText = Loc(
    "Shell.ProjectRebuild.Building", "Building the Editor target of {Project} ({Configuration})...",
    {.note = "Project is the project name, Configuration the build configuration."});
inline constexpr TextLiteral ProjectRebuildWaitingText =
    Loc("Shell.ProjectRebuild.Waiting", "Waiting for the Sparks compile to stop...");
inline constexpr TextLiteral ProjectRebuildFailedText =
    Loc("Shell.ProjectRebuild.Failed", "The build failed: {Reason}",
        {.note = "Reason is an English message from the build."});
inline constexpr TextLiteral ProjectRebuildCancelledText =
    Loc("Shell.ProjectRebuild.Cancelled", "The build was cancelled");
inline constexpr TextLiteral ProjectRebuildRelaunchingText =
    Loc("Shell.ProjectRebuild.Relaunching", "The build succeeded; restarting Rocks Strata");
inline constexpr TextLiteral ProjectRebuildRelaunchFailedText =
    Loc("Shell.ProjectRebuild.RelaunchFailed",
        "Rocks Strata could not be restarted ({Error}); quit and start it again",
        {.note = "Error is an error code name."});
inline constexpr TextLiteral ProjectRebuildRebuildText =
    Loc("Shell.ProjectRebuild.Rebuild", "Rebuild");
inline constexpr TextLiteral ProjectRebuildOpenWithoutText =
    Loc("Shell.ProjectRebuild.OpenWithout", "Open Without Game Modules");
inline constexpr TextLiteral ProjectRebuildQuitText = Loc("Shell.ProjectRebuild.Quit", "Quit");
inline constexpr TextLiteral ProjectRebuildCancelText = ui::CommonText::Cancel;
// 창을 닫고 엔진 전용으로 계속할 때의 상태 표시줄 글이다.
inline constexpr TextLiteral ProjectRebuildNotLoadedText =
    Loc("Shell.ProjectRebuild.NotLoaded", "Game modules not loaded");

// 다시 빌드 창의 단계다.
enum class ProjectRebuildPhase : uint8 {
    // 처음 또는 빌드가 실패·취소된 뒤 — 고르기를 기다린다.
    Prompt,
    // 빌드 도구가 돈다.
    Building,
    // 빌드가 끝나 새 Strata를 띄웠고 셸 닫기를 요청했다.
    Relaunching,
    // 빌드는 됐지만 새 Strata를 띄우지 못했다(Quit만 남는다).
    RelaunchFailed,
};

// 단추 하나의 보임·켜짐이다.
struct ProjectRebuildButtonState {
    bool visible = false;
    bool enabled = false;
};

// 창 단추 넷의 상태다(창의 단추 순서와 같다).
struct ProjectRebuildButtons {
    ProjectRebuildButtonState rebuild;
    ProjectRebuildButtonState openWithout;
    ProjectRebuildButtonState quit;
    ProjectRebuildButtonState cancel;
};

// 다시 빌드 창의 보기 계산이다(순수 계산 — 창은 ProjectRebuildWindow). 모듈 목록은 UE
// FModuleManager 대화상자 규칙(20개를 넘으면 15개와 "and N more")이다.
class ProjectRebuildPrompt {
public:
    // 목록을 다 보이는 모듈 수 상한과, 넘을 때 보이는 수다.
    static constexpr usize ModuleListLimit = 20;
    static constexpr usize ModuleListShownWhenOver = 15;

    // total개 중 이름을 보이는 수다.
    static constexpr usize ShownModuleCount(usize total) noexcept {
        return total > ModuleListLimit ? ModuleListShownWhenOver : total;
    }

    // "and N more"의 N이다(0이면 그 줄이 없다).
    static constexpr usize MoreModuleCount(usize total) noexcept {
        return total - ShownModuleCount(total);
    }

    // phase와 빌드 도구 유무로 단추 상태를 정한다. Prompt: Rebuild(도구가 있을 때만 켬)·Open
    // Without Game Modules·Quit. Building: Cancel만. Relaunching: 모두 꺼짐(Cancel 숨김).
    // RelaunchFailed: Quit만 켬.
    static ProjectRebuildButtons Buttons(ProjectRebuildPhase phase, bool toolAvailable) noexcept;
};

} // namespace rocks::editor
