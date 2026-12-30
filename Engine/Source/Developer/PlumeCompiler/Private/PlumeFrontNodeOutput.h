#pragma once

#include <Core/Text/Name.h>

// 단계 스크립트 번역기(PlumeScriptTranslator) 내부 자료다. 모듈 밖에 보이지 않는다.
namespace rocks::plume_compiler_detail {

// 노드 출력 값 하나다.
struct FrontNodeOutput {
    Name pin;
    uint32 value = 0;
};

} // namespace rocks::plume_compiler_detail
