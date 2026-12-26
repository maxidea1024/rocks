#pragma once

#include "AttributeAggregate.h"

#include <Abilities/AttributeCause.h>
#include <Abilities/AttributeKey.h>
#include <Abilities/AttributeStackRule.h>
#include <Abilities/AttributeValue.h>
#include <Core/Containers/Array.h>
#include <Core/Optional.h>
#include <Core/Text/Name.h>
#include <Core/Text/StringView.h>
#include <Object/ObjectFieldShape.h>

namespace rocks::detail {

class AttributeTable;
class IAttributeDependent;
struct AttributeSetRecord;

// 다시 셀 순서를 정하는 동안의 표시다(AttributeSolver).
enum class AttributeVisit : uint8 {
    None,
    // 지금 따라가는 길 위에 있다.
    Open,
    Done,
};

// 컴포넌트 하나의 수치 하나다. 변경과 의존은 묶음이 떨어져도 남는다. 그래서 묶음을 다시 붙이면
// 살아 있는 효과가 그대로 듣는다(Docs/Design/Abilities 2.2절). 주소는 바뀌지 않고,
// 이 수치를 잡은 다른 컴포넌트의 효과가 함께 갖는다.
struct AttributeNode {
    AttributeNode(AttributeTable& owner, const AttributeKey& attribute,
                  Allocator& allocator) noexcept
        : table(&owner), key(attribute), aggregate(allocator), dependents(allocator) {
    }

    // 묶음이 붙어 있어 값이 있는지다.
    bool HasValue() const noexcept {
        return set != nullptr;
    }

    // 컴포넌트가 World를 떠나면 null이다. 그 뒤에는 이 수치를 잡아 둔 효과만 마지막 값을 읽는다.
    AttributeTable* table;
    AttributeKey key;
    // 이 수치를 바꾸는 살아 있는 변경이다.
    AttributeAggregate aggregate;
    // 이 수치를 읽어 자기 크기를 정하는 것들이다.
    Array<IAttributeDependent*> dependents;

    // 이 수치가 든 묶음이다. AttributeTable이 갖는다.
    AttributeSetRecord* set = nullptr;
    // 필드 이름이다. 묶음 클래스의 lease가 살아 있는 동안 유효하다.
    StringView name;
    // Sparks에 주는 AttributeRef의 이름이다. 이름 pool이 없는 World면 비었다.
    Name scriptName;
    // 붙일 때의 필드 형식이다. 스크립트를 다시 읽으면 같은 필드의 형식이 바뀔 수 있다.
    ObjectFieldShape shape{};
    // 묶음의 필드에도 적은 값이다.
    AttributeValue value{};
    // 다음에 셀 때 쓸 바탕값이다. 세고 나면 value.baseValue와 같다.
    float base = 0.0f;
    // 묶음을 붙일 때 되풀이해 세면서 앞 차례의 지금 값을 적는다.
    float attachValue = 0.0f;
    // 감시자에게 마지막으로 알린 지금 값이다.
    float reported = 0.0f;
    AttributeStackRule rule = AttributeStackRule::All;
    AttributeVisit visit = AttributeVisit::None;
    // 바탕값이나 변경이 바뀌어 다시 세야 한다.
    bool dirty = false;
    // 0으로 나누는 변경을 이미 알렸다.
    bool dividedByZero = false;
    // 되풀이해 자르는 동안 ClampBase가 바탕값을 바꿨다.
    bool baseClamped = false;
    // 알림을 기다린다.
    bool pending = false;
    // 바탕값을 마지막에 바꾼 효과다. 알림을 기다리는 동안만 있다.
    Optional<AttributeCause> cause{};
    // 저장한 상태에서 돌아온 값이다(10.3절). 알림을 기다리는 동안만 있다. 묶음의 hook에는 이 값에서
    // 더 바뀐 것만 알린다.
    Optional<float> restored{};
    AttributeNode* nextPending = nullptr;
};

} // namespace rocks::detail
