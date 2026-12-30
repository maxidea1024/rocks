#pragma once

#include <Base/Types.h>

namespace rocks::ui {

// 손잡이를 끌 때 뒤쪽 칸에 크기를 나누는 방식이다(UE ESplitterResizeMode — 26.4절).
enum class SplitterResizeMode : uint8 {
    // 손잡이 바로 뒤 조절 가능 칸이 받는다(기본).
    FixedPosition,
    // 마지막 조절 가능 칸이 받는다.
    FixedSize,
    // 뒤 조절 가능 칸 모두에 고르게 나눈다.
    Fill,
    // 각 내용 크기 칸의 끝을 독립적으로 끈다. 마지막 칸에도 손잡이를 두며 전체 길이가 바뀐다.
    Independent
};

} // namespace rocks::ui
