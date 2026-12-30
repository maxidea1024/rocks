#pragma once

#include <Base/Types.h>

// 단계 스크립트 번역기(PlumeScriptTranslator) 내부 자료다. 모듈 밖에 보이지 않는다.
namespace rocks::plume_compiler_detail {

// 호출 하나의 히스토리 등록 구간이다(06.12.17 PU4f2d1b — UE MapNodeVariableMetaData). 호출 틀
// 경로(표의 경로 자리 — 단계부터 호출·EmitterRef 노드 Guid 차례)와 변수 자리 [first, last)다.
struct FrontEntryRange {
    uint32 pathOffset = 0;
    uint32 pathCount = 0;
    uint32 first = 0;
    uint32 last = 0;
};

} // namespace rocks::plume_compiler_detail
