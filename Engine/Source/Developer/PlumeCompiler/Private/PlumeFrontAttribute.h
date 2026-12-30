#pragma once

#include <Core/Text/Name.h>
#include <Plume/PlumeTypeId.h>

// 단계 스크립트 번역기(PlumeScriptTranslator) 내부 자료다. 모듈 밖에 보이지 않는다.
namespace rocks::plume_compiler_detail {

// 데이터셋 속성 자리다.
struct FrontAttribute {
    Name name;
    PlumeTypeId type;
    // 데이터셋 열 저장 타입이다(압축이면 half 계열, 아니면 type).
    PlumeTypeId storage;
    uint32 floatStart = 0;
    uint32 intStart = 0;
    uint32 halfStart = 0;
};

} // namespace rocks::plume_compiler_detail
