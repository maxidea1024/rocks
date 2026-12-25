#include "AbilityKitList.h"
#include "AbilityList.h"
#include "AbilitySystemAccess.h"
#include "AbilitySystemState.h"
#include "AbilityText.h"
#include "ActiveEffect.h"
#include "AttributeNode.h"
#include "TagCountMap.h"

#include <Abilities/AbilitySystemComponent.h>
#include <Abilities/DescribeAbilities.h>
#include <Core/Algorithms.h>
#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeRegistry.h>
#include <World/World.h>

namespace rocks {

namespace {

using detail::AbilityGrant;
using detail::AbilityInstance;
using detail::AbilityList;
using detail::AbilitySystemState;
using detail::ActiveEffect;
using detail::ActiveEffectList;
using detail::AttributeAggregate;
using detail::AttributeNode;
using detail::AttributeSetRecord;
using detail::GivenKit;
using detail::InputTagCounts;
using detail::TagCountMap;
using detail::TagGrant;

const char* AttributeOpName(AttributeOp op) noexcept {
    switch (op) {
    case AttributeOp::Add:
        return "Add";
    case AttributeOp::Multiply:
        return "Multiply";
    case AttributeOp::Divide:
        return "Divide";
    case AttributeOp::MultiplyCompound:
        return "MultiplyCompound";
    case AttributeOp::AddFinal:
        return "AddFinal";
    case AttributeOp::Override:
        return "Override";
    }

    return "Unknown";
}

// node의 id번 변경을 준 효과다. 없으면 null이다.
const ActiveEffect* FindGiver(const ActiveEffectList& effects, const AttributeNode& node,
                              uint64 id) noexcept {
    const ActiveEffect* giver = nullptr;
    (void)effects.ForEach([&](const ActiveEffect& effect) noexcept {
        giver = giver == nullptr && effect.attachment->Gives(node, id) ? &effect : giver;
        return Result<void>::Success();
    });
    return giver;
}

// 값이 있는 수치를 묶음이 붙은 순서로, 묶음 안에서는 이름 순서로 모은다. 클래스가 아는 순서는 필드
// ID의 것이라 읽는 사람에게 뜻이 없다.
Result<void> ListAttributes(const AbilitySystemState& state,
                            Array<const AttributeNode*>& out) noexcept {
    for (const UniquePtr<AttributeSetRecord>& set : state.Attributes().Sets()) {
        const usize first = out.Size();
        auto listed = state.Attributes().ForEachValue([&](const AttributeNode& node) noexcept {
            return node.set == set.Get() ? out.TryPushBack(&node) : Result<void>::Success();
        });
        if (!listed) {
            return listed;
        }

        algo::Sort(out.View().Slice(first, out.Size() - first),
                   [](const AttributeNode* left, const AttributeNode* right) noexcept {
                       return StringView::CompareBytes(left->name, right->name) < 0;
                   });
    }

    return Result<void>::Success();
}

Result<void> DescribeAttributes(const AbilitySystemState& state, StringBuilderBase& out) noexcept {
    out.Append("attributes\n");
    Array<const AttributeNode*> nodes(out.GetAllocator());
    if (auto listed = ListAttributes(state, nodes); !listed) {
        return listed;
    }

    for (const AttributeNode* const listed : nodes) {
        const AttributeNode& node = *listed;
        const AttributeValue& value = node.value;
        out.Append("  ");
        detail::AppendAttributeName(node, out);
        out.AppendFormat(" {:.6g}", value.currentValue);
        if (value.baseValue != value.currentValue || !node.aggregate.IsEmpty()) {
            out.AppendFormat(" (base {:.6g})", value.baseValue);
        }

        out.Append("\n");
        node.aggregate.ForEach(
            [&](uint64 id, const AttributeAggregate::Contribution& change) noexcept {
                out.AppendFormat("    {} {:.6g}", AttributeOpName(change.op), change.magnitude);
                if (change.channel != 0) {
                    out.AppendFormat(" in channel {}", change.channel);
                }

                if (const ActiveEffect* const giver = FindGiver(state.Effects(), node, id)) {
                    out.AppendFormat(" from {} (effect {})", giver->Spec().Effect().name,
                                     giver->serial);
                }

                if (!change.active) {
                    out.Append(" (off)");
                } else if (!node.aggregate.IsCounted(id, value.baseValue, node.rule)) {
                    out.Append(" (not counted)");
                }

                out.Append("\n");
            });
    }

    return Result<void>::Success();
}

// 다음 주기가 효과가 끝나기 전에 오는지다. 끝날 때 기간을 다시 세는 효과면 언제나 온다.
bool RunsNextPeriod(const ActiveEffect& effect) noexcept {
    const AbilityEffectTemplate& data = effect.Spec().Effect();
    const bool refreshes = data.stacking != EffectStacking::None &&
                           data.stackExpiration != EffectStackExpiration::Clear;
    return !effect.HasDuration() || refreshes ||
           effect.NextPeriodTime() <= effect.EndTime() + ActiveEffect::SameTimeSeconds;
}

// 효과가 억제된 까닭을 적는다.
void DescribeInhibition(const ActiveEffect& effect, StringBuilderBase& out) noexcept {
    using Inhibition = ActiveEffect::Inhibition;
    if (effect.IsInhibitedBy(Inhibition::Conditions)) {
        out.Append(", inhibited by its tag conditions");
    }

    if (effect.IsInhibitedBy(Inhibition::Rule)) {
        out.Append(", inhibited by a rule");
    }

    if (effect.IsInhibitedBy(Inhibition::Attaching)) {
        out.Append(", still being applied");
    }
}

void DescribeEffects(World& world, const AbilitySystemState& state,
                     StringBuilderBase& out) noexcept {
    const double now = state.Effects().Now();
    const ObjectHandle owner = state.Component().OwnerActor();
    out.Append("effects\n");
    (void)state.Effects().ForEach([&](const ActiveEffect& effect) noexcept {
        const detail::EffectSpecState& spec = effect.Spec();
        out.AppendFormat("  {} {}: level {:.6g}", effect.serial, spec.Effect().name, spec.level);
        if (spec.stackCount != 1) {
            out.AppendFormat(", stacks {}", spec.stackCount);
        }

        if (effect.HasDuration()) {
            out.AppendFormat(", {:.1f} of {:.1f} s left", math::Max(effect.EndTime() - now, 0.0),
                             effect.duration);
        } else {
            out.Append(", endless");
        }

        if (effect.HasPeriod() && RunsNextPeriod(effect)) {
            out.AppendFormat(", next period in {:.1f} s",
                             math::Max(effect.NextPeriodTime() - now, 0.0));
        }

        DescribeInhibition(effect, out);
        const tags::TagIdSet& granted = spec.Effect().grantedTags;
        const Span<const tags::TagId> added = spec.grantedTags.Tags();
        if (!granted.IsEmpty() || added.Size() != 0) {
            out.Append(", grants ");
            detail::AppendTagNames(granted.Dictionary(), granted.Tags(), out);
            out.Append(granted.IsEmpty() || added.Size() == 0 ? "" : ", ");
            detail::AppendTagNames(granted.Dictionary(), added, out);
        }

        if (!(spec.context.instigator == owner)) {
            out.Append(", from ");
            detail::AppendObjectName(world, spec.context.instigator, out);
        }

        out.Append("\n");
        return Result<void>::Success();
    });
}

// grant가 지금 도는 수다.
usize CountRunning(const AbilityGrant& grant) noexcept {
    usize running = grant.primary && grant.primary->IsActive() ? 1u : 0u;
    for (const SharedPtr<AbilityInstance>& instance : grant.executions) {
        running += instance->IsActive() ? 1u : 0u;
    }

    return running;
}

void DescribeAbility(const World& world, const AbilityList& abilities, const AbilityGrant& grant,
                     const tags::TagDictionary& dictionary, StringBuilderBase& out) noexcept {
    out.AppendFormat("  {} ", grant.serial);
    detail::AppendAbilityName(world, grant, out);
    out.AppendFormat(": level {:.6g}", grant.level);
    // 빼는 가운데의 능력도 prepared가 꺼져 있다.
    if (!grant.prepared && !grant.IsLeaving()) {
        out.Append(", loading");
    }

    if (const usize running = CountRunning(grant); running == 1) {
        out.Append(", running");
    } else if (running > 1) {
        out.AppendFormat(", running {} times", running);
    }

    if (const auto cooldown = abilities.CooldownRemaining(grant); cooldown.HasValue()) {
        if (cooldown.Value().endless) {
            out.Append(", cooldown with no end time");
        } else {
            out.AppendFormat(", cooldown {:.1f} of {:.1f} s", cooldown.Value().remaining,
                             cooldown.Value().duration);
        }
    }

    if (grant.inputTag.IsValid()) {
        out.AppendFormat(", input {}{}", dictionary.Name(grant.inputTag),
                         grant.inputPressed ? " (pressed)" : "");
    }

    if (grant.effectSerial != 0) {
        out.AppendFormat(", from effect {}", grant.effectSerial);
    }

    out.Append(grant.IsLeaving() ? ", being removed\n" : "\n");
}

// kit이 준 것을 적는다. 이미 사라진 것은 적지 않는다.
void DescribeKit(World& world, const AbilitySystemState& state, const GivenKit& kit,
                 StringBuilderBase& out) noexcept {
    out.AppendFormat("  {} ", kit.serial);
    if (!kit.templates) {
        detail::AppendAssetPath(world, kit.asset, out);
        out.Append(": loading\n");
        return;
    }

    out.Append(kit.Data().name.View());
    StringView lead = ": ";
    // 앞의 문단이 비었으면 그 이름도 적지 않는다.
    const auto begin = [&](StringView title, bool& isFirst) noexcept {
        if (isFirst) {
            out.Append(lead).Append(title);
            lead = ", ";
            isFirst = false;
        }
    };
    bool isFirst = true;
    for (const GivenKit::Set& set : kit.sets) {
        if (const auto type = world.Objects().Types().Acquire(set.type)) {
            begin("sets", isFirst);
            out.Append(" ").Append(detail::ShortTypeName(type.Value().Name()));
        }
    }

    isFirst = true;
    for (const GivenKit::Effect& effect : kit.effects) {
        if (effect.stacks != 0 && state.Effects().Find(effect.serial) != nullptr) {
            begin("effects", isFirst);
            out.AppendFormat(" {}", effect.serial);
        }
    }

    isFirst = true;
    for (const uint64 ability : kit.abilities) {
        if (ability != 0 && state.Abilities().Find(ability) != nullptr) {
            begin("abilities", isFirst);
            out.AppendFormat(" {}", ability);
        }
    }

    if (!kit.sourceObject.IsNull()) {
        out.Append(lead).Append("from ");
        detail::AppendObjectName(world, kit.sourceObject, out);
    }

    out.Append("\n");
}

// 태그마다 준 쪽과 수를 적는다.
void DescribeTags(const TagCountMap& counts, StringBuilderBase& out) noexcept {
    for (const tags::TagId tag : counts.Owned().Tags()) {
        out.AppendFormat("  {}:", counts.Dictionary().Name(tag));
        StringView separator = " ";
        const auto describe = [&](TagGrant grant, StringView giver) noexcept {
            if (const uint32 count = counts.GrantedCount(tag, grant); count != 0) {
                out.Append(separator).AppendFormat("{} {}", giver, count);
                separator = ", ";
            }
        };
        describe(TagGrant::Loose, "code");
        describe(TagGrant::Effect, "effects");
        describe(TagGrant::Ability, "abilities");
        out.Append("\n");
    }
}

Result<void> Describe(World& world, const AbilitySystemState& state,
                      StringBuilderBase& out) noexcept {
    const AbilitySystemComponent& component = state.Component();
    out.Append("owner ");
    detail::AppendObjectName(world, component.OwnerActor(), out);
    out.Append(", avatar ");
    detail::AppendObjectName(world, component.AvatarActor(), out);
    const AbilityList& abilities = state.Abilities();
    out.Append(abilities.IsInhibited() ? ", activation inhibited\n" : "\n");
    if (auto described = DescribeAttributes(state, out); !described) {
        return described;
    }

    DescribeEffects(world, state, out);
    out.Append("abilities\n");
    // 태그 사전이 없으면 능력도 효과의 태그도 없다.
    const TagCountMap* const owned = state.Tags();
    if (owned == nullptr) {
        return out.Status();
    }

    for (const SharedPtr<AbilityGrant>& grant : abilities.Grants()) {
        if (!grant->gone) {
            DescribeAbility(world, abilities, *grant, owned->Dictionary(), out);
        }
    }

    if (const auto kits = state.Kits().Kits(); kits.Size() != 0) {
        out.Append("kits\n");
        for (const SharedPtr<GivenKit>& kit : kits) {
            DescribeKit(world, state, *kit, out);
        }
    }

    out.Append("tags\n");
    DescribeTags(*owned, out);
    if (const TagCountMap* const blocked = abilities.BlockedTags();
        blocked != nullptr && !blocked->Owned().IsEmpty()) {
        out.Append("blocked ability tags\n");
        DescribeTags(*blocked, out);
    }

    if (const InputTagCounts& inputs = abilities.BlockedInputs(); !inputs.IsEmpty()) {
        out.Append("blocked inputs\n");
        inputs.ForEach([&](tags::TagId tag, uint32 count) noexcept {
            out.AppendFormat("  {}: {}\n", owned->Dictionary().Name(tag), count);
        });
    }

    return out.Status();
}

} // namespace

Result<void> DescribeAbilities(World& world, ObjectHandle component,
                               StringBuilderBase& out) noexcept {
    const SharedPtr<AbilitySystemState> state =
        detail::AbilitySystemAccess::StateOf(world, component);
    if (!state || state->IsClosed()) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    // 가운데서 실패하면 out이 그대로이게 따로 쓴다.
    StringBuilder<> text(out.GetAllocator());
    auto written = Describe(world, *state, text);
    return written ? out.TryAppend(text.View()) : Move(written);
}

} // namespace rocks
