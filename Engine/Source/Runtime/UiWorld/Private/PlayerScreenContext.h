#pragma once

#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Object/ObjectRegistry.h>

namespace rocks {

class GameViewportUiSubsystem;
class InputIconSubsystem;
class PlayerScreenInfo;

// 위젯이 그 플레이어에서 찾는 화면 동작 문맥이다(Docs/Design/UiToolkit 51.7절 "플레이어 문맥과 모듈
// 배치", "UG3c 구현 세부" 3항).
// - info: 그 플레이어의 PlayerScreenInfo다(늘 있다).
// - icons: 엔진의 InputIconSubsystem이다(없으면 null — 아이콘만 접힌다).
// - viewports: 엔진의 GameViewportUiSubsystem이다(PlayerScreenUi가 있으면 늘 있다 — 플레이어
//   목록·추가 제거 알림).
// 두 포인터는 엔진 Subsystem 정리 전까지만 유효하다 — 위젯은 Element를 놓을 때(그 전) 구독을
// 끊는다.
struct PlayerScreenContext {
    SharedPtr<PlayerScreenInfo> info;
    InputIconSubsystem* icons = nullptr;
    GameViewportUiSubsystem* viewports = nullptr;
};

// objects(엔진 Registry)의 LocalPlayer handle로 문맥을 찾는다. OwnerAccess scope를 연다(겹쳐도
// 된다). 오류: player가 비었거나 LocalPlayer가 아니면 그 Resolve 오류(InvalidArgument·NotFound·
// TypeMismatch), 그 플레이어에 PlayerScreenUi가 없거나 Initialize 전이면 NotFound.
Result<PlayerScreenContext> FindPlayerScreenContext(ObjectRegistry& objects,
                                                    ObjectHandle player) noexcept;

} // namespace rocks
