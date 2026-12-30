#pragma once

#include <Base/Types.h>
#include <PlumeCompiler/PlumeIrValue.h>

// 단계 스크립트 번역기(PlumeScriptTranslator) 내부 자료다. 모듈 밖에 보이지 않는다.
namespace rocks::plume_compiler_detail {

// seed 난수 호출 번호다(UE RandomCounterDeterministic — PUD60, 6.12.9절 PU4d4d). 분기 밖에서는
// 컴파일 때 수(constant)이고, 두 쪽 셈이 다른 코드 if 뒤에는 입자마다 지난 쪽 번호인 실행
// 값(value)이다(UE도 지난 쪽만 센다).
struct FrontSeedCounter {
    int32 constant = 0;
    PlumeIrValue value;
    bool dynamic = false;
};

} // namespace rocks::plume_compiler_detail
