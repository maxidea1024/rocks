#include "AbilitiesDebuggerCategory.h"

#include "../AbilityGrant.h"
#include "../AbilityList.h"
#include "../AbilitySystemAccess.h"
#include "../AbilitySystemState.h"
#include "../AbilityText.h"
#include "../ActiveEffect.h"
#include "../AttributeNode.h"
#include "../AttributeSetRecord.h"
#include "../TagCountMap.h"

#include <Abilities/AbilitySystemComponent.h>
#include <Abilities/FindAbilitySystem.h>
#include <Core/Algorithms.h>
#include <Core/Math/MathUtility.h>
#include <GameplayDebugger/GameplayDebuggerContext.h>
#include <GameplayDebugger/GameplayDebuggerReport.h>
#include <Object/TypeRegistry.h>
#include <World/ObjectName.h>
#include <World/World.h>

namespace rocks::detail {

namespace {

// 부분의 이름이고 AbilitiesDebuggerCategory::Part의 차례다.
constexpr StringView DebuggerPartNames[] = {"Tags", "Abilities", "Effects", "Attributes"};
constexpr Color DebuggerOffColor(128, 128, 128);
// 태그의 한 줄은 이보다 길지 않다(UE MaxLineLength).
constexpr usize TagLineBytes = 100;
constexpr StringView TagIndent = "  ";
constexpr StringView TagSeparator = ", ";
constexpr usize TagCountBytes = 32;
constexpr usize AttributeColumns = 3;
// 수치의 열 하나의 폭이다(픽셀).
constexpr float AttributeColumnWidth = 380.0f;
constexpr usize ObjectNameBytes = 128;

// "  source: Guard#12"다. 스스로 준 것이면 쓰지 않는다.
void AddSource(World& world, ObjectHandle source, ObjectHandle owner,
               GameplayDebuggerLine& line) noexcept {
    if (source.IsNull() || source == owner) {
        return;
    }

    char buffer[ObjectNameBytes];
    FixedStringBuilder name(buffer);
    AppendObjectName(world, source, name);
    line.Text("  source: ").Value(name.View());
}

void AddLevel(float level, GameplayDebuggerLine& line) noexcept {
    if (level != 1.0f) {
        line.Text("  level: ").Value(level);
    }
}

} // namespace

AbilitiesDebuggerCategory::AbilitiesDebuggerCategory(Allocator& allocator) noexcept
    : names_(allocator), abilities_(allocator), attributes_(allocator) {
}

Span<const GameplayDebuggerKey> AbilitiesDebuggerCategory::Keys() noexcept {
    static constexpr GameplayDebuggerKey keys[] = {
        {.key = input::Key::Digit1, .shift = true, .help = "Show or hide the owned tags"},
        {.key = input::Key::Digit2, .shift = true, .help = "Show or hide the abilities"},
        {.key = input::Key::Digit3, .shift = true, .help = "Show or hide the active effects"},
        {.key = input::Key::Digit4, .shift = true, .help = "Show or hide the attributes"}};
    static_assert(sizeof(keys) / sizeof(keys[0]) == PartCount);
    return Span<const GameplayDebuggerKey>(keys);
}

void AbilitiesDebuggerCategory::OnKey(const GameplayDebuggerContext&, usize key) noexcept {
    if (key < PartCount) {
        shown_[key] = !shown_[key];
    }
}

StringView AbilitiesDebuggerCategory::NameOf(const NamedAbility& ability) const noexcept {
    return names_.View().SliceBytes(ability.nameBegin, ability.nameSize);
}

void AbilitiesDebuggerCategory::Collect(const GameplayDebuggerContext& context,
                                        GameplayDebuggerReport& out) noexcept {
    const SharedPtr<AbilitySystemState> state = AbilitySystemAccess::StateOf(
        context.world, FindAbilitySystem(context.world, context.target));
    if (!state || state->IsClosed()) {
        out.Line().Text("Ability system: ").Value("none");
        return;
    }

    AddParts(out);
    if (Shows(Part::Tags)) {
        AddTags(*state, out);
    }

    if (Shows(Part::Abilities)) {
        AddAbilities(context.world, *state, out);
    }

    if (Shows(Part::Effects)) {
        AddEffects(context.world, *state, out);
    }

    if (Shows(Part::Attributes)) {
        AddAttributes(*state, out);
    }
}

void AbilitiesDebuggerCategory::AddParts(GameplayDebuggerReport& out) const noexcept {
    GameplayDebuggerLine line = out.Line();
    for (usize part = 0; part < PartCount; ++part) {
        line.Text(part == 0 ? "[Shift+" : "  [Shift+")
            .Text(part + 1)
            .Text("] ")
            .Colored(shown_[part] ? Color::Green() : DebuggerOffColor, DebuggerPartNames[part]);
    }
}

void AbilitiesDebuggerCategory::AddTags(const AbilitySystemState& state,
                                        GameplayDebuggerReport& out) noexcept {
    // 태그 사전이 없는 World다.
    const TagCountMap* const counts = state.Tags();
    if (counts == nullptr) {
        out.Line().Text("Owned tags: ").Value("not available");
        return;
    }

    const Span<const tags::TagId> owned = counts->Owned().Tags();
    out.Line().Text("Owned tags: ").Value(owned.Size());
    names_.Clear();
    const auto flush = [&]() noexcept {
        if (!names_.Status()) {
            out.MarkIncomplete();
        }

        if (!names_.IsEmpty()) {
            out.Line().Value(names_.View());
        }

        names_.Clear();
    };
    for (const tags::TagId tag : owned) {
        const uint32 count = counts->GrantedCount(tag, TagGrant::Loose) +
                             counts->GrantedCount(tag, TagGrant::Effect) +
                             counts->GrantedCount(tag, TagGrant::Ability);
        char buffer[TagCountBytes];
        FixedStringBuilder times(buffer);
        if (count > 1) {
            times.AppendFormat(" (x{})", count);
        }

        const StringView name = counts->Dictionary().Name(tag);
        const usize added = TagSeparator.ByteCount() + name.ByteCount() + times.ByteCount();
        if (names_.ByteCount() + added > TagLineBytes) {
            flush();
        }

        names_.Append(names_.IsEmpty() ? TagIndent : TagSeparator)
            .Append(name)
            .Append(times.View());
    }

    flush();
}

void AbilitiesDebuggerCategory::AddAbilities(World& world, const AbilitySystemState& state,
                                             GameplayDebuggerReport& out) noexcept {
    names_.Clear();
    abilities_.Clear();
    usize count = 0;
    usize active = 0;
    for (const SharedPtr<AbilityGrant>& grant : state.Abilities().Grants()) {
        if (grant->gone) {
            continue;
        }

        const usize begin = names_.ByteCount();
        AppendAbilityName(world, *grant, names_);
        const NamedAbility named{grant.Get(), begin, names_.ByteCount() - begin};
        if (!abilities_.TryPushBack(named)) {
            out.MarkIncomplete();
        }

        ++count;
        active += grant->IsActive() ? 1u : 0u;
    }

    if (!names_.Status()) {
        out.MarkIncomplete();
    }

    algo::Sort(abilities_.View(),
               [this](const NamedAbility& left, const NamedAbility& right) noexcept {
                   const int order = StringView::CompareBytes(NameOf(left), NameOf(right));
                   return order != 0 ? order < 0 : left.grant->serial < right.grant->serial;
               });
    GameplayDebuggerLine title = out.Line();
    title.Text("Abilities: ").Value(count).Text("  active: ").Value(active);
    if (state.Abilities().IsInhibited()) {
        title.Colored(Color::Red(), "  activation inhibited");
    }

    const ObjectHandle owner = state.Component().OwnerActor();
    for (const NamedAbility& ability : abilities_) {
        const AbilityGrant& grant = *ability.grant;
        GameplayDebuggerLine line = out.Line();
        line.Text("  ").Colored(grant.IsActive() ? Color::Cyan() : Color::Yellow(),
                                NameOf(ability));
        AddSource(world, grant.sourceObject, owner, line);
        AddLevel(grant.level, line);
        // 빼는 가운데의 능력도 prepared가 꺼져 있다.
        if (!grant.prepared && !grant.IsLeaving()) {
            line.Text("  loading");
        }

        if (const auto cooldown = state.Abilities().CooldownRemaining(grant); cooldown.HasValue()) {
            line.Text("  cooldown: ");
            if (cooldown.Value().endless) {
                line.Value("INF");
            } else {
                line.Value(cooldown.Value().remaining)
                    .Text(" / ")
                    .Value(cooldown.Value().duration)
                    .Text(" s");
            }
        }
    }

    // 모은 뒤에는 가리키는 것이 사라질 수 있다.
    abilities_.Clear();
}

void AbilitiesDebuggerCategory::AddEffects(World& world, const AbilitySystemState& state,
                                           GameplayDebuggerReport& out) noexcept {
    usize count = 0;
    (void)state.Effects().ForEach([&](const ActiveEffect&) noexcept {
        ++count;
        return Result<void>::Success();
    });
    out.Line().Text("Effects: ").Value(count);
    const double now = state.Effects().Now();
    const ObjectHandle owner = state.Component().OwnerActor();
    (void)state.Effects().ForEach([&](const ActiveEffect& effect) noexcept {
        const EffectSpecState& spec = effect.Spec();
        GameplayDebuggerLine line = out.Line();
        line.Text("  ");
        if (effect.IsInhibited()) {
            line.Colored(Color::Red(), "!! ");
        }

        line.Value(spec.Effect().name);
        AddSource(world, spec.context.instigator, owner, line);
        line.Text("  duration: ");
        if (effect.HasDuration()) {
            line.Value(math::Max(effect.EndTime() - now, 0.0))
                .Text(" / ")
                .Value(effect.duration)
                .Text(" s");
        } else {
            line.Value("INF");
        }

        if (effect.HasPeriod()) {
            line.Text("  period: ").Value(effect.period).Text(" s");
        }

        if (spec.stackCount > 1) {
            line.Text("  stacks: ").Value(spec.stackCount);
        }

        AddLevel(spec.level, line);
        return Result<void>::Success();
    });
}

void AbilitiesDebuggerCategory::AddAttributes(const AbilitySystemState& state,
                                              GameplayDebuggerReport& out) noexcept {
    attributes_.Clear();
    const auto listed = state.Attributes().ForEachValue(
        [&](const AttributeNode& node) noexcept { return attributes_.TryPushBack(&node); });
    if (!listed) {
        out.MarkIncomplete();
    }

    algo::Sort(attributes_.View(), [](const AttributeNode* left,
                                      const AttributeNode* right) noexcept {
        const int order = StringView::CompareBytes(left->name, right->name);
        return order != 0 ? order < 0
                          : StringView::CompareBytes(ShortTypeName(left->set->type.Name()),
                                                     ShortTypeName(right->set->type.Name())) < 0;
    });
    out.Line().Text("Attributes: ").Value(attributes_.Size());
    // 같은 이름이 여러 묶음에 있을 수 있어 묶음의 이름을 함께 쓴다.
    for (usize first = 0; first < attributes_.Size(); first += AttributeColumns) {
        GameplayDebuggerLine line = out.Line();
        const usize last = math::Min(first + AttributeColumns, attributes_.Size());
        for (usize index = first; index < last; ++index) {
            const AttributeNode& node = *attributes_[index];
            const bool changed = node.value.currentValue != node.value.baseValue;
            names_.Clear();
            names_.Append(changed ? "* " : "  ");
            AppendAttributeName(node, names_);
            line.At(static_cast<float>(index - first) * AttributeColumnWidth)
                .Text(names_.View())
                .Text(": ")
                .Value(node.value.currentValue);
            if (changed) {
                line.Text(" [").Value(node.value.baseValue).Text("]");
            }
        }
    }

    attributes_.Clear();
}

} // namespace rocks::detail
