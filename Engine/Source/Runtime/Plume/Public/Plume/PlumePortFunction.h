#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Text/StringView.h>
#include <Plume/PlumePortArgument.h>
#include <Plume/PlumePortFunctionFlags.h>
#include <Plume/PlumePortSpecifier.h>
#include <Plume/PlumePortTargets.h>
#include <Plume/PlumePortText.h>

namespace rocks {

// 포트 함수 서명 하나다(Docs/Design/Plume/09-DataPorts/09.7-Pu8aPortFoundation.ko.md 9.7.2절, UE
// FNiagaraFunctionSignature). 포트 클래스 서술(PlumePortClassDesc)의 정적 테이블 원소다.
// - name: 포트 안 고유, 비지 않음, '.' 없음(찾기는 대소문자 구별).
// - inputs: 멤버 포트 핀·exec 핀은 넣지 않는다(호출 노드가 앞에 붙인다).
// - version: 함수 판이다(UE FunctionVersion). 호출 노드가 저장하고, 서술 판이 더 높으면 클래스
//   서술의 upgrade가 옛 호출을 고친다.
// - roles: PlumeScriptRole bit(1u << role)이고 0이면 모든 단계 자리다(UE ModuleUsageBitmask).
// - variadicTypes: 가변 핀(flag VariadicInputs·VariadicOutputs)이 받는 타입 이름이다. 비면 static이
//   아닌 등록 타입 모두다(12-GameplayIntegration/12.15-Pu11c1ChannelPorts.ko.md 12.15.3절).
//
// 사용 예(입력 하나·출력 하나인 순수 함수):
//   constexpr PlumePortArgument ScaleInputs[] = {{"value", "float", {}, {}, {}}};
//   constexpr PlumePortArgument ScaleOutputs[] = {{"result", "float", {}, {}, {}}};
//   constexpr PlumePortFunction Functions[] = {{.name = "Scale", .inputs = ScaleInputs,
//                                              .outputs = ScaleOutputs}};
// 수명: 서술과 같다(정적 저장소).
struct PlumePortFunction {
    StringView name;
    Span<const PlumePortArgument> inputs;
    Span<const PlumePortArgument> outputs;
    Span<const PlumePortSpecifier> specifiers;
    PlumePortText description;
    // Experimental일 때 노드에 표시한다(UE ExperimentalMessage).
    PlumePortText experimentalMessage;
    uint32 version = 0;
    PlumePortTargets targets = PlumePortTargets::Cpu;
    uint32 roles = 0;
    PlumePortFunctionFlags flags = PlumePortFunctionFlags::Member;
    Span<const StringView> variadicTypes;
};

} // namespace rocks
