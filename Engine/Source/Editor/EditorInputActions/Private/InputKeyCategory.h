#pragma once

#include <Base/Types.h>
#include <InputActions/InputKey.h>
#include <Localization/Text.h>

namespace rocks::editor {

// 키 고르기 목록의 분류다(Docs/Design/InputActions 9.5절). 적힌 차례가 목록의 차례다. UE도 앞의
// 셋을 고정하고 나머지를 뒤에 둔다.
enum class InputKeyCategory : uint8 {
    Gamepad,
    Keyboard,
    Mouse,
    Touch,
    Gesture,
    // 키를 비우는 항목이다. 분류 없이 목록 맨 끝에 놓인다.
    Unbound,
    Count
};

inline constexpr uint32 InputKeyCategoryCount = static_cast<uint32>(InputKeyCategory::Count);

// key의 분류다. 잘못된 키는 Unbound다.
InputKeyCategory InputKeyCategoryOf(input::InputKey key) noexcept;

// 분류의 표시 이름이다. Unbound는 비우는 항목의 이름("None")과 같다. 범위 밖 값은 Fatal이다.
Text InputKeyCategoryName(InputKeyCategory category) noexcept;

} // namespace rocks::editor
