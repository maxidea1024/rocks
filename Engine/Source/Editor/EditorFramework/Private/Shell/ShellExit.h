#pragma once

#include <EditorShellApi/EditorShell.h>

namespace rocks::editor {

// 셸 종료 코드다(호스트가 그대로 돌려준다 — Docs/Design/RocksStrata 16.6절, 모두 255 이하).
enum class ShellExit : int32 {
    Success = 0,
    InvalidArguments = ShellInvalidArgumentsExitCode,
    DeviceFailed = 3,
    LaneFailed = 4,
    WindowFailed = 5,
    LoopFailed = 6,
    FontsFailed = 8,
    SelfTestFailed = 9,
    SnapshotFailed = 10,
    // 종료 때 배치를 저장하지 못했다(Docs/Design/RocksStrata 20.2절 STD35 — 원인은 로그).
    LayoutSaveFailed = 11,
    // 준 프로젝트(또는 엔진 전용 배치)를 열지 못했다(Docs/Design/RocksStrata 22.2절 STD43 — 원인은
    // 로그, 엔진 전용으로 조용히 넘어가지 않는다).
    ProjectOpenFailed = ShellProjectOpenFailedExitCode,
    // 프로젝트 게임 모듈을 적재하지 못했다(사람 없는 실행 — 30장 STD124).
    ProjectModulesIncompatible = ShellProjectModulesIncompatibleExitCode
};

inline int32 ExitCode(ShellExit exit) noexcept {
    return static_cast<int32>(exit);
}

} // namespace rocks::editor
