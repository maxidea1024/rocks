#pragma once

#include <Base/Types.h>

namespace rocks::ui {

// 목록(ListView)이 행의 모양을 어디까지 맡는지다(Docs/Design/UiToolkit 53.16.3절).
enum class ListRowPainting : uint8 {
    // 행 뒤에 바탕(짝·홀, 올림, 선택)을 칠하고 행에 글자색을 물려준다. 기본이다(UE STableRow).
    Styled,
    // 글자색만 물려준다. 바탕을 스스로 칠하는 행에 쓴다.
    TextColor,
    // 아무것도 하지 않는다. 게임 목록 위젯의 엔트리처럼 모양이 모두 행의 몫일 때 쓴다(UE
    // SObjectTableRow).
    None
};

} // namespace rocks::ui
