#pragma once

#include <Core/Result.h>

namespace rocks::editor {

class PanelRegistry;
class RecentProjects;
class ShellProjectSwitch;

// Projects 패널을 등록한다(Docs/Design/RocksStrata 30장 STD126·30.4절 8 ST7c3 — 기본 배치에 열지
// 않는다, Window 메뉴에 든다. 엔진 전용 사람 실행은 셸이 연다). recent·projects는 등록부보다 오래
// 산다. 오류: 등록 오류(Error 로그).
Result<void> RegisterShellProjects(PanelRegistry& panels, RecentProjects& recent,
                                   ShellProjectSwitch& projects) noexcept;

} // namespace rocks::editor
