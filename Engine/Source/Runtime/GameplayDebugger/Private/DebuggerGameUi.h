#pragma once

#include <Object/ObjectHandle.h>

namespace rocks {

class World;

namespace detail {

// 플레이어 하나의 게임 UI를 숨기고 되돌린다(Docs/Design/GameplayDebugger 5.4절). 바꾸기 전의 값을
// 기억해 두었다가 디버거가 끝나면 돌려놓는다. 그 사이 게임이 바꾸었으면 게임의 값을 따른다.
class DebuggerGameUi {
public:
    void SetHidden(World& world, ObjectHandle controller, bool isHidden) noexcept;
    // controller에 바꾸기 전의 값을 돌려준다. 고른 값은 남아 Apply가 다음 PlayerController에
    // 넣는다.
    void Leave(World& world, ObjectHandle controller) noexcept;
    void Apply(World& world, ObjectHandle controller) noexcept;
    // 돌려주고 고른 값도 잊는다.
    void Reset(World& world, ObjectHandle controller) noexcept;

private:
    // 디버거가 정한 값이 있다.
    bool isChosen_ = false;
    bool isHidden_ = false;
    bool wasHidden_ = false;
};

} // namespace detail
} // namespace rocks
