#pragma once

#include "PlumeFrontNone.h"

#include <Core/Text/Name.h>

// 단계 스크립트 번역기(PlumeScriptTranslator) 내부 자료다. 모듈 밖에 보이지 않는다.
namespace rocks::plume_compiler_detail {

// 맵 쓰기 하나다(UE FNiagaraParameterMapHistory 쓰기).
struct FrontMapEntry {
    uint32 parent = FrontNone;
    Name name;
    // values_ 자리.
    uint32 value = 0;
};

} // namespace rocks::plume_compiler_detail
