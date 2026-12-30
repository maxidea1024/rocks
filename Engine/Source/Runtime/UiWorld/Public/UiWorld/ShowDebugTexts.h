#pragma once

#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <UiCore/Styles/FontStyle.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks {

class GameViewportUi;
class World;

} // namespace rocks

namespace rocks::ui {

// World의 디버그 글자(DrawDebugString, DebugTextSource)를 게임 화면의 플레이어마다 그 시점으로
// 보인다(Docs/Design/EngineRuntime 45.3절 — UE AHUD::PostRender의 DrawDebugTextList). 게임 화면을
// 가진 호스트가 프레임마다 World Tick 뒤, viewport.Record 전에 한 번 부른다. 시점은
// WorldWidgetSubsystem::SetPlayerView로 정한 것이고, 시점이 없는 플레이어에는 보이지 않는다.
//
// 사용 예:
//   (void)widgets->SetPlayerView(0, view);        // 이 프레임 장면의 시점
//   if (auto shown = ui::ShowDebugTexts(&world, viewport, viewports->TextShaper(), debugFont);
//       !shown) {
//       ... 한 번만 알린다 ...
//   }
//   (void)viewport.Record(window, *buffer);
//
// world가 null이거나 DebugTextSubsystem이 없으면 보이던 글자를 지운다. 화면을 다른
// World로 바꾸거나 World를 없애면 다음 호출이 앞 World의 글자를 바꾸거나 지운다.
//
// font는 글자의 글꼴과 typeface다(DebugTextLayer::SetFont — 크기는 쓰지 않는다). 게임은 시작할 때
// 구한 EngineFontStyle(EngineFontKind::Small)을 준다. 주지 않으면 셰이퍼 기본 글꼴의 Regular다.
//
// 오류: 보일 글자가 있는데 shaper가 null이거나 WorldWidgetSubsystem이 없으면 NotReady, 글자
// 셰이핑 오류, 할당 실패. 한 플레이어가 실패해도 나머지는 보이고
// 첫 오류를 돌려준다. NotReady와 할당 실패에서는 글자의 시간을 재지 않는다(다음에 다시 보인다).
// 글꼴을 아직 읽는 중이라 빈 글자가 있을 때도 그렇다(오류는 아니다). 한 프레임만 보일 글자도 글꼴이
// 준비되면 보인다.
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_UIWORLD_API Result<void> ShowDebugTexts(World* world, GameViewportUi& viewport,
                                              SharedPtr<TextShaper> shaper,
                                              const FontStyle& font = {}) noexcept;

} // namespace rocks::ui
