#pragma once

#include "AbilityScriptCall.h"

#include <Abilities/AbilityEffectQuery.h>
#include <Abilities/AttributeKey.h>
#include <Abilities/AttributeRef.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <World/World.h>

namespace rocks {

class AbilitySystemComponent;
struct AbilityScriptEffectQuery;

} // namespace rocks

namespace rocks::detail {

// 스크립트가 부르는 AbilitySystemComponent의 함수들이 함께 쓴다(Docs/Design/Abilities 9.4절).
struct AbilitySystemScript {
    static constexpr AbilityScriptCall Call(StringView function) noexcept {
        return {"AbilitySystemComponent", function};
    }

    // 오류: 이름을 쓰지 않는 World면 Unsupported, 나머지는 AttributeRef::Resolve의 것이다.
    static Result<AttributeKey> Key(World& world, const AttributeRef& attribute) noexcept {
        NamePool* const names = world.Objects().Names();
        return names != nullptr ? attribute.Resolve(world.Objects().Types(), *names)
                                : Result<AttributeKey>::Failure(ErrorCode::Unsupported);
    }

    // component의 World에서 쓸 질의다. 오류: 사전에 없는 태그거나 하위 객체를 가리키는 효과면
    // InvalidArgument, Key의 것, 할당 실패.
    static Result<AbilityEffectQuery> EffectQuery(const AbilitySystemComponent& component,
                                                  const AbilityScriptEffectQuery& query) noexcept;
};

} // namespace rocks::detail
