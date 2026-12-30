#pragma once

#include <Input/InputEvent.h>

namespace rocks::ui {

// 정지 중(UiWindowSet::HoldFrames)에 버린 누름들이다. 그 짝인 뗌도 UI에 가지 않아야 한다: 누름 없는
// 뗌만으로 메뉴를 열거나 항목을 실행하는 요소가 있다. 정지가 끝난 뒤에 온 뗌도 마찬가지다.
//
//   if (presses.Take(event)) { ... }       // 누름이면 기억하고, 기억한 누름의 뗌이면 지운다
class ROCKS_UIWINDOWHOST_API HeldPresses final {
public:
    // 누름 event를 기억한다. 누름이 아니면 아무 일도 하지 않는다.
    void Add(const input::InputEvent& event) noexcept;
    // event가 기억한 누름의 뗌이면 지우고 참을 돌려준다. 새 누름이면(뗌을 놓쳤다) 지우기만 한다.
    // 창이 초점을 잃으면 모두 지운다.
    bool Take(const input::InputEvent& event) noexcept;
    bool IsEmpty() const noexcept;

private:
    static constexpr uint32 KeyWordBits = 64;

    uint32 buttons_ = 0; // 1 << MouseButton
    uint32 touches_ = 0; // 1 << touchIndex
    uint64 keys_[(input::KeyCount + KeyWordBits - 1) / KeyWordBits] = {};
};

} // namespace rocks::ui
