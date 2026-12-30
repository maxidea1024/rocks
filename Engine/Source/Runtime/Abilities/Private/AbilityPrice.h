#pragma once

#include "AttributeTable.h"
#include "EffectSpecState.h"

#include <Abilities/AbilityEffectTemplate.h>
#include <Abilities/AttributeKey.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>

namespace rocks::detail {

// 비용 하나가 수치 하나에 하는 일이다(Docs/Design/Abilities 6.5절).
struct AbilityPrice {
    // 비용을 더하면 0보다 작아지지 않는지다. 줄이지 않는 변경은 언제나 낼 수 있다.
    bool IsCovered() const noexcept {
        return attribute != nullptr &&
               (total >= 0.0f || attribute->value.currentValue + total >= 0.0f);
    }

    const EffectModifierTemplate* modifier = nullptr;
    // 소유자의 수치다. 그 수치가 없으면 null이다.
    const AttributeNode* attribute = nullptr;
    // 같은 수치의 변경을 모두 더한 것이다.
    float total = 0.0f;
};

// 셈한 비용이 바꾸는 수치마다 visit(price)를 한 번 부른다. 태그 조건이 맞지 않는 변경은 뺀다.
// visit이 거짓이면 멈춘다. 반환: 끝까지 갔는지다.
template <class Visit>
bool ForEachPrice(const AttributeTable& attributes, const EffectSpecState& cost,
                  const Visit& visit) noexcept {
    const Array<EffectModifierTemplate>& modifiers = cost.Effect().modifiers;
    const auto applies = [&](usize index) noexcept {
        return modifiers[index].sourceTags.Matches(cost.SourceTags()) &&
               modifiers[index].targetTags.Matches(cost.TargetTags());
    };
    for (usize index = 0; index < modifiers.Size(); ++index) {
        AbilityPrice price{&modifiers[index]};
        bool isFirst = applies(index);
        for (usize other = 0; other < modifiers.Size() && isFirst; ++other) {
            if (modifiers[other].attribute == modifiers[index].attribute && applies(other)) {
                isFirst = other >= index;
                price.total += cost.Modifiers()[other].stacked;
            }
        }

        if (!isFirst) {
            continue;
        }

        const AttributeNode* const node = attributes.Find(modifiers[index].attribute);
        price.attribute = node != nullptr && node->HasValue() ? node : nullptr;
        if (!visit(price)) {
            return false;
        }
    }

    return true;
}

} // namespace rocks::detail
