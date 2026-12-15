#pragma once

#include "PlumeFrontCodeType.h"

// 단계 스크립트 번역기(PlumeScriptTranslator) 내부 자료다. 모듈 밖에 보이지 않는다.
namespace rocks::plume_compiler_detail {

// Plume 코드 식 값 하나다(6.12.9절 PU4d4). 성분 IR 값은 components_[first, first + 성분 수)이고 한
// 번 만들면 바뀌지 않는다(대입은 새 자리를 만든다). 타입이 오류면 메시지를 이미 남긴 오류 값이다.
struct FrontCodeValue {
    FrontCodeType type;
    uint32 first = 0;
    // 상수 정수 식(int 스칼라 — 리터럴, 상수 정수 식으로 초기화한 const 지역, 펼친 루프 변수와 그
    // 정수 산술)이면 참이고 constantValue가 그 값이다(index·for 범위가 쓴다).
    bool constant = false;
    int32 constantValue = 0;

    constexpr bool IsError() const noexcept {
        return !type.IsValid();
    }
};

} // namespace rocks::plume_compiler_detail
