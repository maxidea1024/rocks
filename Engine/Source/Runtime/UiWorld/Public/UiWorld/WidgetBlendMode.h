#pragma once

#include <Meta/Annotations.h>

namespace rocks::ui {

// 월드 공간 위젯을 장면에 섞는 방법이다(UE EWidgetBlendMode — Docs/Design/UiToolkit 53.11.7절).
//   Opaque      — 면 전체를 불투명하게 그린다. 위젯의 빈 곳은 배경색이다.
//   Masked      — 위젯이 그린 곳만 그린다. 깊이를 쓰므로 장면 물체와 바르게 가린다.
//   Transparent — 위젯의 불투명도대로 섞는다. 반투명 순서 규칙을 따른다.
ROCKS_ENUM(ScriptType)
enum class WidgetBlendMode : uint8 {
    Opaque = 0,
    Masked = 1,
    Transparent = 2,
};

} // namespace rocks::ui
