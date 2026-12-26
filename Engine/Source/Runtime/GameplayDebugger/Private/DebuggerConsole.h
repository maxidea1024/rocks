#pragma once

#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class GameplayDebuggerSubsystem;
class World;

namespace detail {

// 콘솔 명령 game.debugger.*가 하는 일이다(Docs/Design/GameplayDebugger 3.6절). 첫 로컬 플레이어의
// 디버거를 다룬다. 결과도 하지 못한 까닭도 out 뒤에 영어 글로 적는다.
//
// 스레드: World의 게임 스레드 전용이다.
class ROCKS_GAMEPLAYDEBUGGER_API DebuggerConsole {
public:
    // 이제부터 world의 디버거를 다룬다. world는 Close까지 산다. 디버거가 없는 World면 명령마다
    // 그렇게 알린다.
    void Open(World& world) noexcept;
    // world를 놓는다. 다루던 World가 아니면 아무 일도 하지 않는다.
    void Close(const World& world) noexcept;

    void Toggle(StringBuilderBase& out) noexcept;
    // actor가 비었으면 보고 있는 Pawn이다. 디버거가 꺼져 있으면 켠다.
    void Select(StringView actor, StringBuilderBase& out) noexcept;
    void SelectPlayer(StringBuilderBase& out) noexcept;
    // state는 "on", "off"이고 비었으면 뒤집는다.
    void SetCategory(StringView category, StringView state, StringBuilderBase& out) noexcept;
    void List(StringBuilderBase& out) noexcept;
    // 자유 카메라와 게임 UI다. state는 SetCategory와 같다. 디버거가 꺼져 있으면 그렇게 알리고
    // 바꾸지 않는다.
    void SetCamera(StringView state, StringBuilderBase& out) noexcept;
    void SetGameUi(StringView state, StringBuilderBase& out) noexcept;

private:
    // 없으면 out에 알리고 null이다.
    GameplayDebuggerSubsystem* FindDebugger(StringBuilderBase& out) noexcept;
    // 켜져 있는 것만 돌려준다.
    GameplayDebuggerSubsystem* FindOpenDebugger(StringBuilderBase& out) noexcept;
    // 디버거를 켜고 target을 알린다. null이면 고르지 못했다고 알린다.
    void ShowTarget(GameplayDebuggerSubsystem& debugger, ObjectHandle target,
                    StringBuilderBase& out) noexcept;

    World* world_ = nullptr;
};

} // namespace detail
} // namespace rocks
