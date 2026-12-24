#include "TagEffectResponder.h"

#include "AbilitySystemState.h"

#include <Abilities/AbilitiesLog.h>
#include <Abilities/AbilitySystemComponent.h>
#include <Abilities/AbilityTemplateSet.h>
#include <Abilities/AbilityWorldSubsystem.h>
#include <Abilities/TagEffectTable.h>
#include <Base/NumericLimits.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <World/World.h>

namespace rocks::detail {

namespace {

void ReportTagEffectTable(const AbilitySystemComponent& component, AssetId asset,
                          ErrorCode error) noexcept {
    Log::Error(LogAbilities,
               "The ability system of actor {Owner} starts without Tag Effect Table {Asset}: "
               "{Reason}",
               component.GetWorld().GetEntityId(component.GetOwner()), asset, ErrorCodeName(error));
}

} // namespace

TagEffectResponder::TagEffectResponder(AbilitySystemState& owner, Allocator& allocator) noexcept
    : owner_(owner), entries_(allocator) {
}

void TagEffectResponder::Load(const AbilitySystemComponent& component,
                              AbilityWorldSubsystem& abilities,
                              const SoftObjectRef<TagEffectTable>& table) noexcept {
    if (table.IsNull()) {
        return;
    }

    auto lease = abilities.Preload(table);
    if (!lease) {
        ReportTagEffectTable(component, table.asset, lease.Error());
        return;
    }

    asset_ = table.asset;
    lease_ = Move(lease.Value());
}

bool TagEffectResponder::IsFinished() const noexcept {
    return !lease_.IsValid() || lease_.IsFinished();
}

void TagEffectResponder::Start(const AbilitySystemComponent& component) noexcept {
    const AbilityTemplateLease lease = Move(lease_);
    if (!lease.IsValid()) {
        return;
    }

    if (lease.Error() != ErrorCode::None) {
        ReportTagEffectTable(component, asset_, lease.Error());
        return;
    }

    SharedPtr<const AbilityTemplateSet> templates = lease.Templates();
    for (const TagEffectTemplate& entry : templates->TagEffects()) {
        auto added = entries_.TryEmplaceBack(entries_.GetAllocator());
        auto sized = added ? added.Value()->positive.TryResize(entry.positive.effects.Size())
                           : Result<void>::Failure(added.Error());
        if (sized) {
            sized = added.Value()->opposing.TryResize(entry.opposing.effects.Size());
        }

        if (!sized) {
            ReportTagEffectTable(component, asset_, sized.Error());
            return;
        }
    }

    templates_ = Move(templates);
    isNew_ = true;
}

void TagEffectResponder::Close() noexcept {
    lease_.Reset();
    // Review가 도는 가운데일 수 있어 entries_는 그대로 둔다.
    templates_.Reset();
}

bool TagEffectResponder::TakeChange() noexcept {
    const uint64 tags = owner_.Tags()->CountRevision();
    const uint64 stacks = owner_.Effects().StackRevision();
    const bool changed = isNew_ || tags != seenTags_ || stacks != seenStacks_;
    isNew_ = false;
    seenTags_ = tags;
    seenStacks_ = stacks;
    return changed;
}

uint32 TagEffectResponder::CountOf(const TagEffectTemplate::Side& side) const noexcept {
    if (!side.tag.IsValid()) {
        return 0;
    }

    const uint64 count = owner_.Tags()->Count(side.tag) + owner_.Effects().ExtraStacks(side.tag);
    return static_cast<uint32>(math::Min(count, static_cast<uint64>(side.countLimit)));
}

bool TagEffectResponder::Review(uint32& passes) noexcept {
    if (!templates_ || !TakeChange() || passes == 0) {
        return false;
    }

    --passes;
    // 효과를 거는 가운데 컴포넌트가 떠나면 templates_가 빈다.
    const SharedPtr<const AbilityTemplateSet> templates = templates_;
    const Span<const TagEffectTemplate> table = templates->TagEffects();
    for (usize index = 0; index < table.Size() && templates_; ++index) {
        const TagEffectTemplate& entry = table[index];
        Entry& applied = entries_[index];
        const uint32 positive = CountOf(entry.positive);
        const uint32 opposing = CountOf(entry.opposing);
        // 거두는 것이 먼저다. 두 쪽이 함께 붙어 있는 때가 없다.
        if (positive <= opposing) {
            Remove(applied.positive);
        }

        if (opposing <= positive) {
            Remove(applied.opposing);
        }

        if (positive > opposing) {
            Apply(templates, entry.positive, applied.positive, positive - opposing);
        } else if (opposing > positive) {
            Apply(templates, entry.opposing, applied.opposing, opposing - positive);
        }
    }

    return true;
}

void TagEffectResponder::Remove(Array<Response>& responses) noexcept {
    for (Response& response : responses) {
        const uint64 serial = response.serial;
        response = {};
        if (serial == 0 || !templates_) {
            continue;
        }

        // 다른 쪽이 이미 지웠을 수 있다.
        auto removed = owner_.Effects().Remove(serial, ActiveEffectList::AllStacks);
        if (!removed && removed.Error() != ErrorCode::NotFound) {
            Log::Error(LogAbilities,
                       "Tag Effect Table {Asset} could not take away an effect: {Error}", asset_,
                       ErrorCodeName(removed.Error()));
        }
    }
}

void TagEffectResponder::Apply(const SharedPtr<const AbilityTemplateSet>& templates,
                               const TagEffectTemplate::Side& side, Array<Response>& responses,
                               uint32 level) noexcept {
    for (usize index = 0; index < responses.Size() && templates_; ++index) {
        ApplyOne(templates, side.effects[index], responses[index], level);
    }
}

void TagEffectResponder::ApplyOne(const SharedPtr<const AbilityTemplateSet>& templates,
                                  uint32 effect, Response& response, uint32 level) noexcept {
    if (response.serial != 0 && response.level == level) {
        return;
    }

    const float value = static_cast<float>(level);
    Result<void> done = Result<void>::Success();
    if (response.serial != 0) {
        done = owner_.Effects().SetLevel(response.serial, value);
        // 다른 쪽이 지운 효과는 다시 걸지 않는다. 셈하지 못한 까닭은 로그에 있다.
        if (!done &&
            (done.Error() == ErrorCode::NotFound || done.Error() == ErrorCode::InvalidArgument)) {
            return;
        }
    } else {
        AbilitySystemComponent& component = owner_.Component();
        const auto spec = component.MakeEffectSpec(templates, effect, value);
        const auto applied = spec ? component.ApplyEffect(spec.Value())
                                  : Result<AbilityEffectApplied>::Failure(spec.Error());
        if (applied) {
            // 거절되었으면 비어 있다. 다음에 셀 때 다시 건다.
            response.serial = applied.Value().effect.serial;
        } else {
            done = Result<void>::Failure(applied.Error());
        }
    }

    if (!done) {
        Log::Error(LogAbilities,
                   "Tag Effect Table {Asset} could not apply Ability Effect ({Effect}): {Error}",
                   asset_, templates->Effect(effect).name, ErrorCodeName(done.Error()));
        return;
    }

    response.level = level;
}

} // namespace rocks::detail
