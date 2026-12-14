#pragma once

// 단계 스크립트 번역기(PlumeScriptTranslator) 내부 자료다. 모듈 밖에 보이지 않는다.
namespace rocks::plume_compiler_detail {

// 연산이 가진 계산 꼴이다(6.12.5절 공통 순서 6): 실수 꼴·정수 꼴·논리(Bool만 받는 연산).
struct PlumeOpDomainForms {
    bool real = true;
    bool integer = false;
    bool boolean = false;
};

} // namespace rocks::plume_compiler_detail
