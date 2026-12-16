#pragma once

#include <Core/Text/StringView.h>

// 스크립트 그래프 고정 핀 이름이다(Docs/Design/Plume/06-ScriptGraphAndCompile.ko.md 6.11.3절 — UE
// 핀 이름과 같다). 노드 종류의 고정 핀 키와 이름을 합친 핀 키의 규칙이다. 동적 핀 함수와 컴파일러
// (PlumeCompiler)가 같은 이름을 쓴다.
//
// 사용 예:
//   auto source = names.TryFind(PlumeSourcePinName);
namespace rocks {

// 매개변수 맵 입력·출력(MapGet·MapSet·Output·Assignment·OutputTag·이벤트·MapFor).
inline constexpr StringView PlumeSourcePinName = "Source";
inline constexpr StringView PlumeDestPinName = "Dest";
inline constexpr StringView PlumeIterationCountPinName = "Iteration Count";
inline constexpr StringView PlumeConditionPinName = "Condition";
inline constexpr StringView PlumeSelectorPinName = "Selector";
// EmitterRef 맵 입력·출력.
inline constexpr StringView PlumeInputMapPinName = "InputMap";
inline constexpr StringView PlumeOutputMapPinName = "OutputMap";
inline constexpr StringView PlumeAutoConvertInPinName = "In";
inline constexpr StringView PlumeAutoConvertOutPinName = "Out";
inline constexpr StringView PlumeInputNodeOutputPinName = "Output";
// 단독 스크립트 선택 매개변수의 기본값 입력 핀이다(UE "Default").
inline constexpr StringView PlumeInputNodeDefaultPinName = "Default";
// MapGet 기본값 입력 핀 키의 접미다("<출력> Default").
inline constexpr StringView PlumeDefaultPinSuffix = " Default";
// 입력과 이름이 같은 호출 출력 핀 키의 접미다("<이름>#Out" — 6.11.3절 핀 세부, PUD100).
inline constexpr StringView PlumeCallSharedOutputPinSuffix = "#Out";
// 분기 노드 경우 입력 핀 키의 가운데다("<출력> if <경우>").
inline constexpr StringView PlumeCasePinInfix = " if ";

} // namespace rocks
