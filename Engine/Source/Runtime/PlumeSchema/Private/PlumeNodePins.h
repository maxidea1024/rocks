#pragma once

#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Meta/TypeSchema.h>
#include <NodeGraph/NodePropertyReader.h>
#include <NodeGraph/NodeTypeDescriptor.h>
#include <PlumeSchema/PlumePinNames.h>
#include <PlumeSchema/PlumePinTypeRef.h>

// 스크립트 그래프 노드의 동적 핀 함수와 공용 도우미다(Docs/Design/Plume/
// 06-ScriptGraphAndCompile.ko.md 6.11.3절). 모든 함수는 상태 없이 같은 입력에 같은 결과를 낸다.
// 속성을 해석할 수 없으면(이름 빈 값·모르는 타입·정적이 될 수 없는 타입·모르는 연산·읽을 수 없는
// 속성) InvalidArgument, 핀 키가 겹치면 PinList의 InvalidArgument다.
//
// 표시 이름: 속성의 핀 이름은 노드 속성 byte를 가리키고(목록보다 오래 산다), 이름을 합친 핀(정적
// 분기 경우 핀 "<출력> if <경우>"·MapGet 기본값 핀)은 표시 이름을 비워 화면이 키 원문을 보인다
// (NodeGraph 10장 경계 핀과 같은 규칙).
namespace rocks::plume_schema_pins {

// 고정 핀 이름이다(공개 정의는 PlumePinNames.h).
inline constexpr StringView SourcePinName = PlumeSourcePinName;
inline constexpr StringView DestPinName = PlumeDestPinName;
inline constexpr StringView IterationCountPinName = PlumeIterationCountPinName;
inline constexpr StringView ConditionPinName = PlumeConditionPinName;
inline constexpr StringView SelectorPinName = PlumeSelectorPinName;
inline constexpr StringView InputMapPinName = PlumeInputMapPinName;
inline constexpr StringView OutputMapPinName = PlumeOutputMapPinName;
inline constexpr StringView AutoConvertInPinName = PlumeAutoConvertInPinName;
inline constexpr StringView AutoConvertOutPinName = PlumeAutoConvertOutPinName;
inline constexpr StringView InputNodeOutputPinName = PlumeInputNodeOutputPinName;
// 단독 스크립트 선택 매개변수의 기본값 입력 핀이다(UE "Default").
inline constexpr StringView InputNodeDefaultPinName = PlumeInputNodeDefaultPinName;
// MapGet 기본값 입력 핀 키의 접미다("<출력> Default").
inline constexpr StringView DefaultPinSuffix = PlumeDefaultPinSuffix;

// 노드 속성을 연다(빈 byte면 기본값 reader). 읽기 오류는 할당 실패만 그대로, 나머지는
// InvalidArgument다.
Result<nodegraph::NodePropertyReader> OpenNodeProperties(const nodegraph::DynamicPinsInput& input,
                                                         Allocator& scratch,
                                                         const TypeSchema& schema) noexcept;

// 타입 이름과 정적 표지를 핀 타입으로 푼다. 이름이 비었거나 모르는 타입·정적이 될 수 없는 타입이면
// InvalidArgument다.
Result<nodegraph::PinTypeId> ResolvePinType(StringView typeName, bool isStatic) noexcept;

// 키 이름을 intern해 핀 하나를 더한다.
Result<void>
AddPin(const nodegraph::DynamicPinsInput& input, nodegraph::PinList& out,
       nodegraph::PinDirection direction, StringView keyText, nodegraph::PinTypeId type,
       StringView displayName,
       nodegraph::PinValuePolicy policy = nodegraph::PinValuePolicy::Editable) noexcept;

// reader의 PlumeGraphPin 배열 필드(field)를 그 방향 핀으로 더한다(키·표시 이름 = 핀 이름).
Result<void> AddListPins(const nodegraph::DynamicPinsInput& input,
                         nodegraph::NodePropertyReader& reader, StringView field,
                         nodegraph::PinDirection direction, nodegraph::PinList& out) noexcept;

// 경우 이름 목록(cases)마다, 출력 목록(field)의 출력마다 "<출력> if <경우>" 입력을 더한다(UE
// UsageSelector 계열 핀 순서 — 경우 바깥, 출력 안).
Result<void> AddCaseInputPins(const nodegraph::DynamicPinsInput& input,
                              nodegraph::NodePropertyReader& reader, StringView field,
                              Span<const StringView> cases, nodegraph::PinList& out) noexcept;

// AddCaseInputPins 다음 출력 목록(field)의 출력 핀을 더한다(선택자 핀이 없는 노드).
Result<void> AddCasePins(const nodegraph::DynamicPinsInput& input,
                         nodegraph::NodePropertyReader& reader, StringView field,
                         Span<const StringView> cases, nodegraph::PinList& out) noexcept;

Result<void> InputNodePins(const nodegraph::DynamicPinsInput& input,
                           nodegraph::PinList& out) noexcept;
Result<void> OutputNodePins(const nodegraph::DynamicPinsInput& input,
                            nodegraph::PinList& out) noexcept;
Result<void> MapGetNodePins(const nodegraph::DynamicPinsInput& input,
                            nodegraph::PinList& out) noexcept;
// 입력 목록만 읽는 노드(MapSet·MapFor)다.
Result<void> PinListInputPins(const nodegraph::DynamicPinsInput& input,
                              nodegraph::PinList& out) noexcept;
Result<void> CallNodePins(const nodegraph::DynamicPinsInput& input,
                          nodegraph::PinList& out) noexcept;
Result<void> AssignmentNodePins(const nodegraph::DynamicPinsInput& input,
                                nodegraph::PinList& out) noexcept;
Result<void> OpNodePins(const nodegraph::DynamicPinsInput& input, nodegraph::PinList& out) noexcept;
Result<void> CustomCodeNodePins(const nodegraph::DynamicPinsInput& input,
                                nodegraph::PinList& out) noexcept;
Result<void> StaticSwitchNodePins(const nodegraph::DynamicPinsInput& input,
                                  nodegraph::PinList& out) noexcept;
Result<void> SelectNodePins(const nodegraph::DynamicPinsInput& input,
                            nodegraph::PinList& out) noexcept;
Result<void> IfNodePins(const nodegraph::DynamicPinsInput& input, nodegraph::PinList& out) noexcept;
Result<void> UsageSelectNodePins(const nodegraph::DynamicPinsInput& input,
                                 nodegraph::PinList& out) noexcept;
Result<void> TargetSelectNodePins(const nodegraph::DynamicPinsInput& input,
                                  nodegraph::PinList& out) noexcept;
Result<void> ConvertNodePins(const nodegraph::DynamicPinsInput& input,
                             nodegraph::PinList& out) noexcept;
Result<void> OutputTagNodePins(const nodegraph::DynamicPinsInput& input,
                               nodegraph::PinList& out) noexcept;
Result<void> ReadEventNodePins(const nodegraph::DynamicPinsInput& input,
                               nodegraph::PinList& out) noexcept;
Result<void> WriteEventNodePins(const nodegraph::DynamicPinsInput& input,
                                nodegraph::PinList& out) noexcept;

} // namespace rocks::plume_schema_pins
