#pragma once

#include <ControlRig/RigNodePin.h>
#include <ControlRig/RigNodeType.h>
#include <ControlRig/RigValueType.h>
#include <ControlRigTools/ControlRigFlowKind.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>

namespace rocks {

class ControlRigNodePinList;

// 속성에 따라 달라지는 핀을 pins 뒤에 더한다. 속성이 없는 이름의 열거형을 가리키면 모르는 열거형의
// 핀을 낸다. 그래야 편집기가 노드의 연결을 지우지 않는다.
using ControlRigDescribePinsFn = Result<void> (*)(nodegraph::NodePropertyReader& properties,
                                                  ControlRigNodePinList& pins) noexcept;

// 컴파일러가 명령으로 바꾸는 노드 하나의 서술이다. 실행 등록표에는 없다. 버전은 모두 1이다.
struct ControlRigFlowNodeType {
    ControlRigFlowKind kind = ControlRigFlowKind::Forward;
    StringView key;
    Span<const RigNodePin> pins;
    ControlRigDescribePinsFn describePins = nullptr;
    RigPropertiesSchemaFn properties = nullptr;
    // Any 핀이 받을 수 있는 타입이다.
    Span<const RigValueType> anyTypes;
    // 배열이 아닌 Any 핀이 배열도 받는지다.
    bool anyAcceptsArrays = false;
    // 문서에 하나만 둘 수 있는지다.
    bool isSinglePerDocument = false;
    // 영어다.
    StringView displayName;
    StringView category;
    StringView keywords;
    StringView tooltip;
};

// 모든 종류다. ControlRigFlowKind의 차례다.
ROCKS_CONTROLRIGTOOLS_API Span<const ControlRigFlowNodeType> ControlRigFlowNodes() noexcept;

// 종류 하나의 서술이다.
ROCKS_CONTROLRIGTOOLS_API const ControlRigFlowNodeType&
FindControlRigFlowNode(ControlRigFlowKind kind) noexcept;

} // namespace rocks
