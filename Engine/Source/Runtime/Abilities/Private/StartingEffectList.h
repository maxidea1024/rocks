#pragma once

#include <Abilities/AbilityTemplateLease.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Object/AssetId.h>

namespace rocks {

class AbilitySystemComponent;
class AbilityWorldSubsystem;
struct StartingEffect;

namespace detail {

// 컴포넌트가 시작할 때 걸 효과들이다(Docs/Design/Abilities 3.4절). 등록될 때 읽기 시작하고 시작할
// 때 한 번 건다. 읽거나 걸지 못한 것은 Error를 남기고 뺀다.
class StartingEffectList {
public:
    explicit StartingEffectList(Allocator& allocator) noexcept;

    void Load(const AbilitySystemComponent& component, AbilityWorldSubsystem& abilities,
              const Array<StartingEffect>& effects) noexcept;

    // 읽기가 모두 끝났는지다. 실패한 것도 끝난 것이다.
    bool IsFinished() const noexcept;

    // 적힌 순서로 걸고 목록을 비운다. 걸 때 부른 게임 코드가 component나 그 Actor를 없애라고
    // 했으면 남은 것은 걸지 않는다.
    // 반환: component가 World에 남는지다.
    bool Apply(AbilitySystemComponent& component) noexcept;

private:
    struct Item {
        AssetId asset{};
        float level = 1.0f;
        AbilityTemplateLease lease;
    };

    Array<Item> items_;
};

} // namespace detail
} // namespace rocks
