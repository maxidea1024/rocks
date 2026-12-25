#pragma once

#include <Abilities/AbilityRemoval.h>
#include <Abilities/AbilityTemplateLease.h>
#include <Abilities/AbilityTemplateSet.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Meta/TypeSchema.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>

namespace rocks::detail {

// 컴포넌트가 받은 AbilityKit 하나다(Docs/Design/Abilities 11.2.1절).
struct GivenKit {
    enum class State : uint8 {
        // 에셋을 읽고 있거나, 읽었지만 컴포넌트가 깨어나기를 기다린다.
        Reading,
        // 주는 가운데다.
        Giving,
        Given,
        // 빼기로 했다. 주는 가운데였으면 주던 쪽이 거둔다.
        Removed,
    };

    // 이것이 가진 수치 묶음이다.
    struct Set {
        // 에셋에 적힌 클래스다. 다른 AbilityKit이 준 파생 클래스를 함께 가진 것일 수 있다.
        TypeId type{};
        ObjectHandle object{};
    };

    // 건 효과 하나다. 붙지 않았으면 모두 0이다.
    struct Effect {
        uint64 serial = 0;
        // 이것이 늘린 쌓인 수다.
        uint32 stacks = 0;
    };

    explicit GivenKit(Allocator& allocator) noexcept
        : sets(allocator), effects(allocator), abilities(allocator) {
    }

    // 저장하고 복구하는 것인지다. 에셋이 없으면 저장이 가리킬 수 없다.
    bool IsSaved() const noexcept {
        return savable && !asset.IsNull();
    }

    // 사본이 준비된 뒤에만 부른다.
    const AbilityKitTemplate& Data() const noexcept {
        return *templates->Kit();
    }

    // 수치 묶음 object를 가졌는지다.
    bool Holds(ObjectHandle object) const noexcept {
        for (const Set& set : sets) {
            if (set.object == object) {
                return true;
            }
        }

        return false;
    }

    // 상태를 복구하며 효과와 능력을 모두 지웠다. 준 것이면 다시 줄 때까지 기다린다. 수치 묶음은
    // 남는다. 할당하지 않는다.
    void WaitAgain() noexcept {
        if (state != State::Given) {
            return;
        }

        state = State::Reading;
        isAgain = true;
        for (Effect& effect : effects) {
            effect = {};
        }

        for (uint64& ability : abilities) {
            ability = 0;
        }
    }

    // 사본의 목록만큼 자리를 잡는다. 그 뒤로 적는 일은 할당하지 않는다. 오류: 할당 실패.
    Result<void> Reserve() noexcept {
        if (auto reserved = sets.TryReserve(Data().sets.Size()); !reserved) {
            return reserved;
        }

        if (auto sized = effects.TryResize(Data().effects.Size()); !sized) {
            return sized;
        }

        return abilities.TryResize(Data().abilities.Size());
    }

    uint64 serial = 0;
    AssetId asset{};
    ObjectHandle sourceObject{};
    AbilityTemplateLease lease{};
    SharedPtr<const AbilityTemplateSet> templates{};
    State state = State::Reading;
    // AbilityKitOptions::savable이다. 거짓이면 상태를 복구해도 목록에 남는다.
    bool savable = true;
    // 복구가 효과와 능력을 지워 다시 준다. 즉시 효과가 바꾼 값은 저장한 수치에 이미 들었다.
    bool isAgain = false;
    // 뺄 때 능력을 거두는 법이다.
    AbilityRemoval removal = AbilityRemoval::Cancel;
    // 지금 붙이고 있는 수치 묶음의 클래스다. 붙이며 부른 게임 코드가 돌 때 sets에는 아직 없다.
    TypeId adding{};
    // 거두기로 한 것들의 다음 것이다(AbilityKitList).
    SharedPtr<GivenKit> nextLeaving{};

    Array<Set> sets;
    // 준 것이면 Data().effects와 짝이 맞는다. 복구한 것이면 저장에 있던 것만 있다.
    Array<Effect> effects;
    // 준 것이면 Data().abilities와 짝이 맞는 능력의 번호다. 복구한 것이면 저장에 있던 것만 있다.
    // 주지 못했으면 0이다.
    Array<uint64> abilities;
};

} // namespace rocks::detail
