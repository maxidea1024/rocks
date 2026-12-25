#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/StringBuilder.h>
#include <GameplayDebugger/GameplayDebuggerCategory.h>
#include <GameplayDebugger/GameplayDebuggerCategoryType.h>

namespace rocks {

class GameplayDebuggerReport;

namespace detail {

class AbilitySystemState;
struct AbilityGrant;
struct AttributeNode;

// 대상의 능력 컴포넌트를 태그, 능력, 효과, 수치의 네 부분으로 보인다(UE
// FGameplayDebuggerCategory_Abilities — Docs/Design/GameplayDebugger 4.3절). 부분마다 키로 켜고
// 끈다.
class AbilitiesDebuggerCategory final : public GameplayDebuggerCategory {
public:
    explicit AbilitiesDebuggerCategory(Allocator& allocator) noexcept;

    // Keys의 차례가 부분의 번호다.
    static Span<const GameplayDebuggerKey> Keys() noexcept;

    void Collect(const GameplayDebuggerContext& context,
                 GameplayDebuggerReport& out) noexcept override;
    void OnKey(const GameplayDebuggerContext& context, usize key) noexcept override;

private:
    enum class Part : uint8 {
        Tags,
        Abilities,
        Effects,
        Attributes
    };
    static constexpr usize PartCount = 4;

    // names_ 안의 글이 이름인 능력이다.
    struct NamedAbility {
        const AbilityGrant* grant = nullptr;
        usize nameBegin = 0;
        usize nameSize = 0;
    };

    bool Shows(Part part) const noexcept {
        return shown_[static_cast<usize>(part)];
    }

    StringView NameOf(const NamedAbility& ability) const noexcept;

    void AddParts(GameplayDebuggerReport& out) const noexcept;
    void AddTags(const AbilitySystemState& state, GameplayDebuggerReport& out) noexcept;
    void AddAbilities(World& world, const AbilitySystemState& state,
                      GameplayDebuggerReport& out) noexcept;
    void AddEffects(World& world, const AbilitySystemState& state,
                    GameplayDebuggerReport& out) noexcept;
    void AddAttributes(const AbilitySystemState& state, GameplayDebuggerReport& out) noexcept;

    bool shown_[PartCount] = {true, true, true, true};
    // 아래는 모으는 동안만 쓴다. 메모리를 다시 쓰려고 갖고 있다.
    StringBuilder<> names_;
    Array<NamedAbility> abilities_;
    Array<const AttributeNode*> attributes_;
};

} // namespace detail
} // namespace rocks
