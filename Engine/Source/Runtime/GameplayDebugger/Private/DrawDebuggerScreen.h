#pragma once

namespace rocks {

class DebugTextBatch;

namespace detail {

class DebuggerPlayer;
struct DebuggerKeys;

// 켜진 디버거의 글을 out 끝에 넣는다: 안내 줄, 대상과 시각, 카메라와 게임 UI, 항목 줄, 켠 항목의
// 보고서(Docs/Design/GameplayDebugger 3.5절). gameSeconds는 World의 게임 시각이다.
void DrawDebuggerScreen(const DebuggerPlayer& player, const DebuggerKeys& keys, double gameSeconds,
                        DebugTextBatch& out) noexcept;

} // namespace detail
} // namespace rocks
