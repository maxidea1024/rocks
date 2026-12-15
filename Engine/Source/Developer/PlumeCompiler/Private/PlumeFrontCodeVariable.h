#pragma once

#include "PlumeFrontCodeValue.h"

#include <Core/Text/StringView.h>

// 단계 스크립트 번역기(PlumeScriptTranslator) 내부 자료다. 모듈 밖에 보이지 않는다.
namespace rocks::plume_compiler_detail {

// Plume 코드 이름 하나다(지역 변수·입력 핀 사본·출력 핀 — 6.12.9절 PU4d4 이름 찾기). name은 코드
// 원문 또는 노드 낮추기 동안의 핀 이름 버퍼를 빌린다.
struct FrontCodeVariable {
    StringView name;
    FrontCodeValue value;
    // 선언한 블록 깊이다(핀과 몸 맨 바깥 블록은 0).
    uint32 scope = 0;
    // const 지역이다(대입하면 CodeNotAssignable).
    bool readOnly = false;
    // 펼친 for 루프 변수다(읽기 전용 — 대입하면 CodeLoopNotConstant, PU4d4d).
    bool loop = false;
};

} // namespace rocks::plume_compiler_detail
