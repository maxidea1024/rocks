#pragma once

#include <Core/Lifetime/ModuleLease.h>
#include <Core/Result.h>
#include <EditorFramework/Shell/ShellExtensionToken.h>
#include <EditorViewport/Modes/EditorModeListener.h>

namespace rocks::editor {

class LevelViewportTracker;
class ShellExtensions;

// Modes 패널을 셸에 올리고 활성 모드에 맞춰 열고 닫는다(Docs/Design/RocksStrata/
// 51-EditorModes.ko.md 51.7절). 화면이 있는 모드를 켜면 열고 탭 이름을 그 모드 이름으로 바꾼다.
// Selection이나 화면이 없는 모드로 바뀌면 닫는다. 사용자가 탭을 닫거나 Window 메뉴로 열어도 모드는
// 그대로다.
//
// 사용 예(LevelEditor 모듈):
//   auto started = modesTab_.Start({.modes = &modes_.Manager(),
//                                   .extensions = &shell->Extensions(),
//                                   .tracker = &viewportTracker_, .lease = context.Lease()});
//   modesTab_.Stop();   // Shutdown — 모드 관리자와 추적기보다 먼저
//
// 수명: Args가 가리키는 것은 Stop까지 산다. 셸 UI 스레드 전용이다.
class EditorModesTab final : private EditorModeListener {
public:
    struct Args {
        EditorModeManager* modes = nullptr;
        ShellExtensions* extensions = nullptr;
        const LevelViewportTracker* tracker = nullptr;
        ModuleLease lease{};
    };

    EditorModesTab() noexcept = default;
    ~EditorModesTab() noexcept;

    EditorModesTab(const EditorModesTab&) = delete;
    EditorModesTab& operator=(const EditorModesTab&) = delete;

    // 패널을 등록한다(열지는 않는다). 두 번이면 AlreadyExists, 나머지는 등록과 할당 오류다.
    // 실패하면 아무것도 남기지 않는다.
    Result<void> Start(const Args& args) noexcept;
    // 열린 패널을 닫고 등록을 놓는다. 시작하지 않았으면 아무 일도 없다.
    void Stop() noexcept;

private:
    void OnActiveModeChanged(EditorModeManager& modes, StringView previous) noexcept override;

    void Open(EditorModeManager& modes) noexcept;
    void Close() noexcept;

    Args args_;
    ShellExtensionToken panel_;
};

} // namespace rocks::editor
