#pragma once

#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Meta/TypeSchema.h>

namespace rocks {

struct AssetId;
class World;

} // namespace rocks

namespace rocks::ui {

class UiWindow;
class UiWindowSet;

} // namespace rocks::ui

namespace rocks::config {

class ConfigContext;

} // namespace rocks::config

namespace rocks::editor {

class ShellAssets;
class ShellExtensions;
class ShellLevels;
class ShellSceneRendering;
class ShellTryout;

// 셸 Tryout self-test다(Docs/Design/RocksStrata 35.13절 6·35.14절 5 — ST10b3·ST10c, self-test
// 프로젝트에서만). 키는 주 창 Application으로 보낸다(실제 단축키 경로). 레벨 없이는 Play·Stop이
// 꺼져 있고 Esc·Pause 키가 지나간다. 레벨을 만들어 열고 Actor 둘을 Spawn한 뒤 Alt+P를 누르면 다음
// 셸 프레임에 세션이 Running이고 편입 Actor가 둘이며 Play는 꺼지고 Stop이 켜진다. Pause 키 → pause
// 동안 게임 시간 그대로 → Skip 한 tick → Resume 뒤 다시 진행. Esc 뒤 다음 프레임에 세션이 없고
// Play가 다시 켜진다. 다시 Play한 뒤 레벨을 닫으면 다음 프레임에 세션이 끝난다. 고정 프레임 delta로
// 돈다. 세션 동안 Tryout 설정 문맥(39장 STD218·ES4b)을 본다: Tryout Engine 문맥이 셸 settings와
// 다른 Tryout 문맥이고, EngineAssets가 에디터 에셋 원천으로 읽으며, 셸에만 바꾼 값을 Tryout 프레임
// 뒤 셸 스레드가 그대로 읽는다. 등록된 Tryout 확장의 Subsystem이 모두 그 Engine에 있고,
// ShellTryoutHost로 도는 세션에 닿고 그 자리에서 끝낸다. 실패한 검사마다 Error 로그를 남기고
// 거짓이다. 끝나면 레벨이 닫혀 있다.
//
// pickDirector가 묶여 있으면 Actor를 둔 뒤 Play 전에 부른다(41장 41.6절 1 — 셸 검사가 Sparks
// 콤보로 World override Director를 고르고 그 형을 돌려준다. 빈 TypeId면 건너뜀). 고른 형이 있으면
// Play 뒤 Tryout World의 Director가 그 형이고, Stop 뒤 undo 하나가 override를 비우는지 본다.
using TryoutDirectorPick = Delegate<TypeId()>;
bool RunTryoutSelfTest(Allocator& allocator, ui::UiWindowSet& windows, ui::UiWindow& primary,
                       ShellAssets& assets, ShellLevels& levels, ShellTryout& tryout,
                       ShellExtensions& extensions, config::ConfigContext* settings,
                       const TryoutDirectorPick& pickDirector) noexcept;

// Tryout 게임 화면 self-test다(53장 — ST10e1). level은 열린 빈 레벨의 편집 World다. 검사하는 동안만
// 상자 메시(box)와 하늘을 놓는다. Play하면 레벨 viewport 자리에 게임 화면이 붙고 플레이어 카메라를
// 찾는다. 게임 World의 에셋과 장면 로드가 끝난 뒤(상태로 판정하고 시간은 실패 판정만) 게임 화면
// 타깃이 거의 검지 않은지 보고 창을 찍는다. Stop 뒤에는 게임 화면과 그 view 등록·렌더 타깃이 남지
// 않는다. 레벨은 열린 채 둔다. settings는 셸의 설정 문맥이고 검사하는 동안만 바꾼다. 실패한
// 검사마다 Error 로그를 남기고 거짓이다. checkEjected는 Simulate가 조종을 놓은 채 돌 때 한 번
// 부르는 레벨 viewport 패널의 검사다(고르기와 기즈모 — 54.5절).
bool RunTryoutViewSelfTest(Allocator& allocator, ui::UiWindowSet& windows, ui::UiWindow& primary,
                           ShellTryout& tryout, ShellSceneRendering& scenes,
                           config::ConfigContext* settings, World& level, AssetId box,
                           const Delegate<bool()>& checkEjected) noexcept;

} // namespace rocks::editor
