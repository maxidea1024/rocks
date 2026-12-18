#pragma once

#include <Base/Types.h>

namespace rocks::ui {

// UI 애니메이션 등이 고르는 시계
// 종류다(Docs/Design/UiToolkit/53-Ut6Completion/53.06-Uh2Design.ko.md 53.6.1절 4항 — 전체
// 계획 21.3절 시계 선택, UE UMG는 실제 시간만 쓴다).
//
// - Real: Application 프레임 간격(실제 시간). 게임 pause·time dilation과 무관하다.
// - Game: 게임 시간. pause면 멈추고 time dilation을 따른다.
// - GameUndilated: pause면 멈추되 time dilation은 따르지 않는다.
// - Cutscene: 컷씬 재생 시간(시퀀스 재생기가 소스를 단다).
//
// Real이 아닌 시계는 호스트가 UiHostServices::SetClockSource로 소스를 단다.
enum class UiClock : uint8 {
    Real,
    Game,
    GameUndilated,
    Cutscene
};

// 시계 종류 수다(범위 검사·소스 테이블 크기).
inline constexpr uint8 UiClockCount = 4;

} // namespace rocks::ui
