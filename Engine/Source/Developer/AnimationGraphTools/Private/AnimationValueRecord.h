#pragma once

#include <AnimationGraph/AnimationGraphValue.h>
#include <AnimationGraph/AnimationNodeType.h>
#include <AnimationGraph/AnimationValueSlot.h>
#include <AnimationGraph/AnimationValueType.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringView.h>
#include <NodeGraph/GraphDocument.h>

// 문서에 적힌 값과 이름을 읽는다(Docs/Design/AnimationGraph 13.2절). 편집기의 핀 값과 컴파일러가
// 함께 쓴다.
namespace rocks {

// AnimationGraphValue Record에서 읽은 것이다. 타입이 쓰는 칸만 채운다.
struct AnimationValueFields {
    bool boolValue = false;
    int32 intValue = 0;
    float components[AnimationValueSlot::ComponentCount] = {};
    // Record의 바이트를 가리킨다.
    StringView name;
};

// 오류: Record를 읽을 수 없거나 값이 유한하지 않으면 CorruptData, 할당 실패.
Result<AnimationValueFields> ReadAnimationValueFields(AnimationValueType type,
                                                      Span<const uint8> record,
                                                      Allocator& allocator) noexcept;

// 위와 같고 이름을 names에 넣는다. 타입이 쓰지 않는 칸은 기본값이다.
Result<AnimationGraphValue> ReadAnimationGraphValue(AnimationValueType type,
                                                    Span<const uint8> record, NamePool& names,
                                                    Allocator& allocator) noexcept;

// 속성 machine으로 상태 기계를 가리키는 값 노드인지다.
bool ReadsAnimationStateMachine(StringView nodeKey) noexcept;

// 그 가운데 속성 state로 상태도 가리키는 노드인지다.
bool ReadsAnimationState(StringView nodeKey) noexcept;

// 저장한 자세, 읽기, 파라미터 노드의 속성에 있는 이름이다. 노드의 바이트를 가리킨다.
//
// 오류: 속성을 읽을 수 없음, 할당 실패.
Result<StringView> ReadAnimationNodeName(const nodegraph::GraphNode& node,
                                         const AnimationNodeType& type,
                                         Allocator& allocator) noexcept;

// 슬롯 노드의 속성에 있는 슬롯의 이름이다. 위와 같다.
Result<StringView> ReadAnimationSlotName(const nodegraph::GraphNode& node,
                                         const AnimationNodeType& type,
                                         Allocator& allocator) noexcept;

} // namespace rocks
