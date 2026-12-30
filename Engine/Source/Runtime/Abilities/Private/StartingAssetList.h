#pragma once

#include <Abilities/AbilityTemplateLease.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Object/AssetId.h>
#include <Tags/Tag.h>
#include <Tags/TagId.h>

namespace rocks {

class AbilitySystemComponent;
class AbilityWorldSubsystem;
struct StartingAbility;
struct StartingEffect;

namespace detail {

// 컴포넌트가 시작할 때 걸 효과와 받을 능력이다(Docs/Design/Abilities 3.4절, 6.3절). 등록될 때 읽기
// 시작하고 시작할 때 한 번 쓴다. 읽거나 쓰지 못한 것은 Error를 남기고 뺀다.
class StartingAssetList {
public:
    explicit StartingAssetList(Allocator& allocator) noexcept;

    void Load(const AbilitySystemComponent& component, AbilityWorldSubsystem& subsystem,
              const Array<StartingEffect>& effects,
              const Array<StartingAbility>& abilities) noexcept;

    // 읽기가 모두 끝났는지다. 실패한 것도 끝난 것이다.
    bool IsFinished() const noexcept;

    // 효과를 적힌 순서로 걸고, 능력을 적힌 순서로 준다. 능력이 스스로 시작할 때는 처음 수치가 다
    // 정해져 있다. 목록은 비운다. 이때 부른 게임 코드가 component나 그 Actor를 없애라고 했으면
    // 남은 것은 하지 않는다. 반환: component가 World에 남는지다.
    bool Apply(AbilitySystemComponent& component) noexcept;

    // 쓰지 않고 버린다.
    void Clear() noexcept;

private:
    struct Item {
        AssetId asset{};
        float level = 1.0f;
        AbilityTemplateLease lease;
        // 능력이 듣는 입력이다. 효과면 비었다.
        tags::Tag inputTag{};
    };

    // kind는 Error에 적을 에셋의 종류다.
    static void Add(const AbilitySystemComponent& component, const char* kind, AssetId asset,
                    float level, const tags::Tag& inputTag, Result<AbilityTemplateLease> lease,
                    Array<Item>& out) noexcept;
    // 사전에 없는 태그면 Error를 남기고 비었다. 그 능력은 입력 없이 받는다.
    static tags::TagId ResolveInput(const AbilitySystemComponent& component,
                                    const Item& item) noexcept;

    Array<Item> effects_;
    Array<Item> abilities_;
};

} // namespace detail
} // namespace rocks
