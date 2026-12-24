#pragma once

#include <Abilities/AbilityEffectTemplate.h>
#include <Abilities/AbilityTemplateSet.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Core/Result.h>

namespace rocks::detail {

// 붙은 효과 하나가 준 능력들이다(Docs/Design/Abilities 5.9절). 무엇을 주는지는 붙을 때의 사본이
// 정하고 효과가 떨어질 때까지 바뀌지 않는다. 에셋을 고쳐 다시 읽은 효과가 쌓여도 그대로다.
struct AttachedAbilities {
    AttachedAbilities(SharedPtr<const AbilityTemplateSet> set, uint32 effectIndex,
                      Allocator& allocator) noexcept
        : templates(Move(set)), index(effectIndex), serials(allocator) {
    }

    // set의 effectIndex번째 효과가 능력을 주지 않으면 null이다. 오류: 할당 실패.
    static Result<UniquePtr<AttachedAbilities>>
    TryMake(const SharedPtr<const AbilityTemplateSet>& set, uint32 effectIndex,
            Allocator& allocator) noexcept {
        using Made = Result<UniquePtr<AttachedAbilities>>;
        const usize count = set->Effect(effectIndex).grantedAbilities.Size();
        if (count == 0) {
            return Made::Success(UniquePtr<AttachedAbilities>{});
        }

        auto made = UniquePtr<AttachedAbilities>::TryMake(allocator, set, effectIndex, allocator);
        if (!made) {
            return made;
        }

        auto sized = made.Value()->serials.TryResize(count);
        return sized ? Move(made) : Made::Failure(sized.Error());
    }

    const Array<EffectAbilityGrantTemplate>& Grants() const noexcept {
        return templates->Effect(index).grantedAbilities;
    }

    SharedPtr<const AbilityTemplateSet> templates;
    uint32 index = 0;
    // Grants와 짝이 맞는, 준 능력의 번호다. 주지 않았거나 거두었으면 0이다. WhenEnded로
    // 거둔 것은 끝나기 전에 다시 줄 수 있어 번호를 남긴다.
    Array<uint64> serials;
};

} // namespace rocks::detail
