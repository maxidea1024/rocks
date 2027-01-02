#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Text/StringView.h>
#include <Plume/PlumeCompiledSpecifierData.h>
#include <Plume/PlumeCompiledVariadicPin.h>

namespace rocks {

// 포트 함수 하나의 VM 결합 요청이다(Docs/Design/Plume/09-DataPorts/09.10-Pu8dPortRuntime.ko.md
// 9.10.2절, UE FVMExternalFunctionBindingInfo). 실행 객체는 자기 서명 테이블(서술 functions)로 이
// 값을 맞춰 보고 함수를 고른다.
// - function·functionVersion·specifiers: 컴파일 결과 외부 함수 선언 그대로(09.8.8절
//   PlumeCompiledExternalData).
// - inputCount·outputCount: VM 선언의 펼친 입력·출력 성분 수(가변 핀 성분 포함).
// - variadicInputs·variadicOutputs: 가변 핀(12-GameplayIntegration/12.15-Pu11c1ChannelPorts.ko.md
//   12.15.3절). 성분은 고정 인자 성분 뒤에 이 차례로 온다.
//
// 사용 예(Bind 안):
//   if (info.function == "Scale" && info.inputCount == 1 && info.outputCount == 1) { ... }
//
// 수명: 값 타입이고 Bind 동안만 유효하다(글·Span은 컴파일 결과를 가리킨다).
struct PlumePortBindInfo {
    StringView function;
    uint32 functionVersion = 0;
    Span<const PlumeCompiledSpecifierData> specifiers;
    uint32 inputCount = 0;
    uint32 outputCount = 0;
    Span<const PlumeCompiledVariadicPin> variadicInputs;
    Span<const PlumeCompiledVariadicPin> variadicOutputs;
};

} // namespace rocks
