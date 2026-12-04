#pragma once

#include <Base/Types.h>

namespace rocks::ui {

// 체크 상태다(UE ECheckBoxState): 꺼짐·켜짐·미정(여러 대상의 값이 갈림). CheckBox와 체크 상태를
// 들고 다니는 원본(PropertyGrid 편집 조건 등)이 함께 쓴다.
enum class CheckState : uint8 {
    Unchecked,
    Checked,
    Indeterminate,
    // 끝 표지다(값 개수 — Widget 층 미러가 개수를 대조한다).
    Count
};

// bool을 꺼짐·켜짐으로 바꾼다(미정은 만들지 않는다).
inline constexpr CheckState ToCheckState(bool checked) noexcept {
    return checked ? CheckState::Checked : CheckState::Unchecked;
}

} // namespace rocks::ui
