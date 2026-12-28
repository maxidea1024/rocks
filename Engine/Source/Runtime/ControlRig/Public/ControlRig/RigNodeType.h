#pragma once

#include <Base/TypeTraits.h>
#include <Base/Types.h>
#include <ControlRig/RigNodePin.h>
#include <ControlRig/RigStateUse.h>
#include <ControlRig/RigValueSlot.h>
#include <ControlRig/RigValueType.h>
#include <ControlRig/RigValueView.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Core/Traits.h>
#include <Meta/TypeSchema.h>
#include <NodeGraph/NodeTypeDescriptor.h>

namespace rocks::nodegraph {

class NodePropertyReader;

} // namespace rocks::nodegraph

namespace rocks {

class RigExecutionContext;
class RigNodeContext;
class RigNodePinList;
class RigSettingsReader;

// 노드가 하는 일이다(Docs/Design/ControlRig 3.3절). 이벤트와 분기와 반복은 여기에 없다. 컴파일러가
// 명령으로 바꾼다(8.5절).
enum class RigNodeKind : uint8 {
    // 값을 계산한다. 계층을 읽기만 한다.
    Pure,
    // 실행 차례에 따라 계층을 바꾸거나 밖으로 알린다.
    Execution
};

// 속성 struct의 schema를 주는 함수다. 예: &GeneratedType<MyProperties>::Schema
using RigPropertiesSchemaFn = const TypeSchema& (*)() noexcept;

// 속성에 따라 달라지는 핀을 pins 뒤에 더한다. 같은 속성에는 늘 같은 핀을 낸다.
using RigDescribePinsFn = Result<void> (*)(nodegraph::NodePropertyReader& properties,
                                           RigNodePinList& pins) noexcept;

// 속성을 settings에 읽는다. settings는 settingsSize와 settingsAlign에 맞는 빈 메모리다.
// ReadRigSettings로 만든다.
using RigReadSettingsFn = Result<void> (*)(RigSettingsReader& reader, void* settings) noexcept;

// 값을 계산한다. inputs는 입력 값 핀의 순서이고 outputs는 Output과 InOut 핀의 순서다. Output은
// 기본값으로 채워져 있다. 할당하거나 막히는 일을 하지 않는다. 여러 캐릭터를 여러 스레드가 함께
// 계산하므로 전역 상태를 바꾸지 않는다.
using RigEvaluateFn = void (*)(RigNodeContext& context, const void* settings,
                               Span<const RigValueView> inputs,
                               Span<const RigValueSlot> outputs) noexcept;

// 실행 노드의 함수다. 규칙은 RigEvaluateFn과 같고, 계층을 쓸 수 있다.
using RigExecuteFn = void (*)(RigExecutionContext& context, const void* settings,
                              Span<const RigValueView> inputs,
                              Span<const RigValueSlot> outputs) noexcept;

// 노드 종류 하나의 서술이다. 문서의 노드와 실행 함수를 함께 정한다. 도구가 이 내용으로 편집기의
// 노드를 만든다.
//
// 가리키는 글자와 배열은 노드 모듈의 정적 자료여야 한다. 등록할 때 복사하지 않는다.
//
// 사용 예(게임 모듈의 값 노드):
//   void EvaluateSquare(RigNodeContext&, const void*, Span<const RigValueView> inputs,
//                       Span<const RigValueSlot> outputs) noexcept {
//       const double value = inputs[0].Get<double>();
//       outputs[0].Get<double>() = value * value;
//   }
//
//   constexpr RigNodePin SquarePins[] = {
//       RigInputPin("Value", RigValueType::Float),
//       RigOutputPin("Result", RigValueType::Float),
//   };
//
//   RigNodeType square;
//   square.key = "Game.Square";
//   square.pins = SquarePins;
//   square.evaluate = &EvaluateSquare;
//   square.displayName = "Square";
//   square.category = "Math";
//   auto registered = EngineRigNodes().Register(square, moduleLease);
struct RigNodeType {
    // 문서와 프로그램에 적는 이름이다. "모듈.이름" 모양을 권한다. 영문자, 숫자, '.', '_'만 쓴다.
    StringView key;
    // 핀, 속성, 계산의 뜻이 바뀌면 올린다. 1보다 크면 migrate가 있어야 한다.
    uint32 version = 1;
    RigNodeKind kind = RigNodeKind::Pure;
    Span<const RigNodePin> pins;
    // properties가 있어야 쓸 수 있다.
    RigDescribePinsFn describePins = nullptr;
    // Any 핀이 받을 수 있는 타입이다. Any 핀이 있으면 비어 있지 않아야 한다.
    Span<const RigValueType> anyTypes;
    // 없으면 속성이 없는 노드다.
    RigPropertiesSchemaFn properties = nullptr;
    // 옛 버전의 노드를 옮긴다. 실행 중에는 지금 버전만 읽는다.
    nodegraph::MigrateFn migrate = nullptr;
    // 0이면 설정이 없고 함수가 nullptr을 받는다.
    uint32 settingsSize = 0;
    uint32 settingsAlign = 1;
    RigReadSettingsFn readSettings = nullptr;
    // 프레임을 넘는 상태의 크기다(RigNodeContext::State). 0으로 채워 만들고 소멸자를 부르지 않는다.
    uint32 stateSize = 0;
    uint32 stateAlign = 1;
    // 상태를 어디에 쓰는지다. 상태가 없으면 기본값이어야 한다.
    RigStateUse stateUse = RigStateUse::Continuous;
    // 입력이 같아도 시간이나 World의 자리에 따라 결과가 달라지는지다. 이런 노드가 있는 rig는 입력이
    // 그대로여도 다시 푼다. 상태를 갖는 노드는 켜지 않아도 그렇게 본다.
    bool changesOverTime = false;
    // 보이기만 하는 노드다. 배포용 쿠킹에서 뺄 수 있도록 Execution이어야 하고 값을 내지 않는다.
    bool isDebug = false;
    // Pure에만 있고, 꼭 있어야 한다.
    RigEvaluateFn evaluate = nullptr;
    // Execution에만 있고, 꼭 있어야 한다.
    RigExecuteFn execute = nullptr;
    // 영어다.
    StringView displayName;
    StringView category;
    // 메뉴에서 찾을 때 이름과 함께 보는 말이다. 빈칸으로 나눈다. 다른 엔진에서 쓰는 이름을 넣는다.
    StringView keywords;
    StringView tooltip;
};

// 타입이 있는 읽기 함수를 readSettings에 넣을 수 있게 바꾼다. T는 기본 생성할 수 있고 소멸자가
// 없어야 한다.
//
// 사용 예:
//   type.settingsSize = sizeof(EaseSettings);
//   type.settingsAlign = alignof(EaseSettings);
//   type.readSettings = &ReadRigSettings<EaseSettings, &ReadEaseSettings>;
template <typename T, Result<void> (*Read)(RigSettingsReader&, T&) noexcept>
Result<void> ReadRigSettings(RigSettingsReader& reader, void* settings) noexcept {
    static_assert(IsTriviallyDestructibleV<T>, "Rig settings have no destructor");
    return Read(reader, *InitializeAt<T>(settings));
}

} // namespace rocks
