#pragma once

#include <Meta/Annotations.h>

namespace rocks::ui {

// 결합 소스의 종류다(53.5.1절 2항). Definition은 ViewModel 정의(정의 id), Widget은 트리 위젯(안정
// id — UE 위젯 소스), Self는 컨트롤러 UserWidget 자신이다.
ROCKS_ENUM(ScriptType)
enum class ViewModelSourceKind : uint8 {
    Definition = 0,
    Widget = 1,
    Self = 2,
};

} // namespace rocks::ui
