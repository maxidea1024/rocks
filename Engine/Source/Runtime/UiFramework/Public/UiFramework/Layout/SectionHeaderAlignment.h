#pragma once

#include <Base/Types.h>

namespace rocks::ui {

// 머리글 내용 자리다(UE SHeader HAlign): Left = "-- 내용 -------", Right = "------- 내용 --",
// Center = "---- 내용 ----"(UE HAlign_Fill도 가운데다).
enum class SectionHeaderAlignment : uint8 {
    Left,
    Center,
    Right
};

} // namespace rocks::ui
