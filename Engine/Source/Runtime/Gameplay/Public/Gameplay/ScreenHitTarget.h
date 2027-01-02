#pragma once

#include <Gameplay/ScreenPointer.h>
#include <InputActions/InputKey.h>

namespace rocks {

class PlayerController;

// 위젯 없이 화면에 바로 그린 것을 누르게 하는 쪽이다(Docs/Design/ScreenCanvas 6장, UE
// AHUD::UpdateAndDispatchHitBoxClickEvents). World 하나에 하나를
// GameplayWorldSubsystem::SetScreenHitTarget으로 건다. PlayerController가 World의 Actor를 추적하기
// 전에 묻는다. 위젯이 받은 입력은 여기까지 오지 않는다.
//
// 이 안에서 게임 코드를 불러도 된다. 그 코드가 이 대상을 떼거나 바꿔도 된다. PlayerController는
// 부를 때마다 다시 찾는다. World의 게임 스레드에서 불린다.
class ScreenHitTarget {
public:
    // key를 눌렀다. 손가락이면 key가 비어 있다(IsValid가 거짓). 참이면 그 자리의 Actor에 누름을
    // 보내지 않는다.
    virtual bool PressScreen(PlayerController& player, const ScreenPointer& pointer,
                             input::InputKey key) noexcept = 0;
    // key를 놓았다. 화면 밖에서 놓아도 부른다. cancelled는 사람이 뗀 것이 아니다(OS가 끊음, focus
    // 잃음). 참이면 그 자리의 Actor에 놓음을 보내지 않는다.
    virtual bool ReleaseScreen(PlayerController& player, const ScreenPointer& pointer,
                               input::InputKey key, bool cancelled) noexcept = 0;
    // 가리키는 동안 프레임마다 부른다. pointer.isOver가 거짓이면 나간 것이다. 참이면 그 자리의
    // Actor를 가리키지 않는다.
    virtual bool MoveOverScreen(PlayerController& player,
                                const ScreenPointer& pointer) noexcept = 0;
    // pointer로 누르던 것과 가리키던 것을 모두 끝낸다(입력이나 시점을 잃음, UI를 숨김, 플레이어가
    // 떠남). 할 것이 없어도 부른다. 그 뒤의 놓음은 오지 않을 수 있다. 참을 돌려준 누름의 놓음은
    // PlayerController가 기억해 Actor에 보내지 않는다.
    virtual void CancelScreen(PlayerController& player, const ScreenPointer& pointer) noexcept = 0;

protected:
    // 거는 쪽이 지운다.
    ~ScreenHitTarget() = default;
};

} // namespace rocks
