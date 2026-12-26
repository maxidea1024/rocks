#pragma once

#include <Abilities/AbilityEffectEventKind.h>
#include <Abilities/AbilityEffectHandle.h>
#include <Abilities/AbilityEffectRemoval.h>
#include <Base/Types.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>

namespace rocks {

struct AbilityEffectContext;
struct AbilityEffectQuery;
struct AbilityEffectTemplate;

namespace detail {
class EffectSpecState;
} // namespace detail

namespace tags {
class TagIdSet;
} // namespace tags

// 효과의 알림이다(Docs/Design/Abilities 4.7절). 참조는 부르는 동안만 유효하다.
struct ROCKS_ABILITIES_API AbilityEffectEvent {
    // 알린 적용이 query에 맞는지다. ignored에 effect가 있으면 맞지 않는다. Blocked의 effect는 막은
    // 효과다. 오류: 태그 조건이 있는 질의의 사전이 World와 다르면 InvalidArgument, 할당 실패.
    //
    // 사용 예(독에 걸린 때만 듣는다):
    //   const auto poisoned = event.Matches(poisonQuery_);
    //   if (poisoned && poisoned.Value()) { ... }
    Result<bool> Matches(const AbilityEffectQuery& query) const noexcept;

    // 적용할 때 원본과 대상이 가졌던 태그다. 원본의 태그에는 효과와 능력의 태그도 든다.
    const tags::TagIdSet& SourceTags() const noexcept;
    const tags::TagIdSet& TargetTags() const noexcept;

    AbilityEffectEventKind kind = AbilityEffectEventKind::Applied;
    // 즉시 효과면 비었다. Blocked면 막은 효과다.
    AbilityEffectHandle effect{};
    // 효과가 적용된 AbilitySystemComponent다.
    ObjectHandle target{};
    const AbilityEffectTemplate& data;
    const AbilityEffectContext& context;
    // 위의 함수들이 쓴다.
    const detail::EffectSpecState& spec;
    float level = 0.0f;
    // StacksChanged면 앞에 알린 수다. 아니면 stacks와 같다.
    uint32 oldStacks = 0;
    // 부르는 때의 수다. 앞의 알림이 효과를 고쳤으면 고친 뒤의 수다.
    uint32 stacks = 0;
    bool inhibited = false;
    // Removed일 때만 정해진다.
    AbilityEffectRemoval removal = AbilityEffectRemoval::None;
};

} // namespace rocks
