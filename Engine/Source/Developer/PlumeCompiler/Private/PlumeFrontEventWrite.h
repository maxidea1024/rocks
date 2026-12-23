#pragma once

#include <Base/Types.h>

// 단계 스크립트 번역기(PlumeScriptTranslator) 내부 자료다. 모듈 밖에 보이지 않는다.
namespace rocks::plume_compiler_detail {

// Plume.WriteEvent 노드 하나의 커밋 값이다(08.21.3절 — 스크립트 끝에 acquireindex·출력으로
// 낸다). event는 번역기 eventsWritten_ 번호, condition은 조건 값 번호, firstValue·valueCount는
// eventValues_ 안 payload 값 번호 구간(variables 차례)이다.
struct FrontEventWrite {
    uint32 event = 0;
    uint32 condition = 0;
    uint32 firstValue = 0;
    uint32 valueCount = 0;
};

} // namespace rocks::plume_compiler_detail
