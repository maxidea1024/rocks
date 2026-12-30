#pragma once

#include <Base/Types.h>

// 단계 스크립트 번역기(PlumeScriptTranslator) 내부 자료다. 모듈 밖에 보이지 않는다.
namespace rocks::plume_compiler_detail {

// Plume 코드 식 후위 순회의 일 하나다(6.12.9절 PU4d4 — 재귀 없는 명시 stack). expanded면 자식 값이
// 값 stack 위에 차례로 있다.
struct FrontCodeWork {
    uint32 node = 0;
    bool expanded = false;
};

} // namespace rocks::plume_compiler_detail
