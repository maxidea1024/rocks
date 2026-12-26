#include "TagEffectResponder.h"

#include "AbilitySystemState.h"
#include "AbilityTemplateStore.h"

#include <Abilities/AbilitiesLog.h>
#include <Abilities/AbilitySystemComponent.h>
#include <Abilities/AbilityTemplateSet.h>
#include <Abilities/AbilityWorldSubsystem.h>
#include <Abilities/TagEffectTable.h>
#include <Base/InitializerList.h>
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
    if (auto made = MakeEntries(*templates, entries_); !made) {
        ReportTagEffectTable(component, asset_, made.Error());
        return;
    }

    templates_ = Move(templates);
    mustCount_ = true;
}

Result<void> TagEffectResponder::MakeEntries(const AbilityTemplateSet& templates,
                                             Array<Entry>& out) noexcept {
    for (const TagEffectTemplate& entry : templates.TagEffects()) {
        auto added = out.TryEmplaceBack(out.GetAllocator());
        auto sized = added ? added.Value()->positive.TryResize(entry.positive.effects.Size())
                           : Result<void>::Failure(added.Error());
        if (sized) {
            sized = added.Value()->opposing.TryResize(entry.opposing.effects.Size());
        }

        if (!sized) {
            return sized;
        }
    }

    return Result<void>::Success();
}

void TagEffectResponder::FollowTemplates() noexcept {
    const SharedPtr<AbilityWorldState>& world = owner_.WorldState();
    if (!templates_ || !world || world->templates == nullptr) {
        return;
    }

    next_ = world->templates->NewestOf(*templates_);
    if (next_) {
        // 효과를 떼고 거는 일은 Flush의 순서 안에서 한다.
        mustCount_ = true;
        owner_.Flush();
    }
}

bool TagEffectResponder::SwitchTable() noexcept {
    const SharedPtr<const AbilityTemplateSet> next = next_;
    Array<Entry> entries(entries_.GetAllocator());
    if (auto made = MakeEntries(*next, entries); !made) {
        next_.Reset();
        const AbilitySystemComponent& component = owner_.Component();
        Log::Error(LogAbilities,
                   "The ability system of actor {Owner} can't use the new version of Tag Effect "
                   "Table {Asset}: {Error}. The previous version stays in use",
                   component.GetWorld().GetEntityId(component.GetOwner()), asset_,
                   ErrorCodeName(made.Error()));
        return true;
    }

    bool removedAll = true;
    for (Entry& entry : entries_) {
        removedAll = Remove(entry.positive) && removedAll;
        removedAll = Remove(entry.opposing) && removedAll;
    }

    if (!templates_ || !removedAll) {
        return false;
    }

    templates_ = next;
    entries_ = Move(entries);
    if (next_.Get() == next.Get()) {
        next_.Reset();
    }

    return true;
}

bool TagEffectResponder::Owns(uint64 serial) const noexcept {
    for (const Entry& entry : entries_) {
        for (const Array<Response>* const side : {&entry.positive, &entry.opposing}) {
            for (const Response& response : *side) {
                if (response.serial == serial) {
                    return true;
                }
            }
        }
    }

    return false;
}

void TagEffectResponder::Restart() noexcept {
    for (Entry& entry : entries_) {
        for (Array<Response>* const side : {&entry.positive, &entry.opposing}) {
            for (Response& response : *side) {
                response = {};
            }
        }
    }

    mustCount_ = static_cast<bool>(templates_);
}

void TagEffectResponder::Close() noexcept {
    lease_.Reset();
    // Review가 도는 가운데일 수 있어 entries_는 그대로 둔다.
    templates_.Reset();
    next_.Reset();
}

void TagEffectResponder::BeginFlush() noexcept {
    ++flush_;
    mustCount_ = mustCount_ || retry_;
    retry_ = false;
}

bool TagEffectResponder::TakeChange() noexcept {
    const uint64 tags = owner_.Tags()->CountRevision();
    const uint64 stacks = owner_.Effects().StackRevision();
    const bool changed = mustCount_ || tags != seenTags_ || stacks != seenStacks_;
    mustCount_ = false;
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
    if (next_ && !SwitchTable()) {
        return true;
    }

    // 효과를 거는 가운데 컴포넌트가 떠나면 templates_가 빈다.
    const SharedPtr<const AbilityTemplateSet> templates = templates_;
    const Span<const TagEffectTemplate> table = templates->TagEffects();
    for (usize index = 0; index < table.Size() && templates_; ++index) {
        const TagEffectTemplate& entry = table[index];
        Entry& applied = entries_[index];
        const uint32 positive = CountOf(entry.positive);
        const uint32 opposing = CountOf(entry.opposing);
        // 거두는 것이 먼저다. 두 쪽이 함께 붙어 있는 때가 없다.
        const bool withoutPositive = positive > opposing || Remove(applied.positive);
        const bool withoutOpposing = opposing > positive || Remove(applied.opposing);
        if (positive > opposing && withoutOpposing) {
            Apply(templates, entry.positive, applied.positive, positive - opposing);
        } else if (opposing > positive && withoutPositive) {
            Apply(templates, entry.opposing, applied.opposing, opposing - positive);
        }
    }

    return true;
}

bool TagEffectResponder::Remove(Array<Response>& responses) noexcept {
    bool removedAll = true;
    for (Response& response : responses) {
        if (response.serial == 0 || !templates_) {
            response = {};
            continue;
        }

        if (Failed(response, 0)) {
            removedAll = false;
            continue;
        }

        // 다른 쪽이 이미 지웠을 수 있다.
        const auto removed = owner_.Effects().Remove(response.serial, ActiveEffectList::AllStacks);
        if (removed || removed.Error() == ErrorCode::NotFound) {
            response = {};
            continue;
        }

        Log::Error(LogAbilities, "Tag Effect Table {Asset} could not take away an effect: {Error}",
                   asset_, ErrorCodeName(removed.Error()));
        MarkFailed(response, 0);
        retry_ = true;
        removedAll = false;
    }

    return removedAll;
}

bool TagEffectResponder::Failed(const Response& response, uint32 level) const noexcept {
    return response.failedFlush == flush_ && response.failedLevel == level &&
           (!response.refusedTags.HasValue() ||
            response.refusedTags.Value() == owner_.Tags()->Revision());
}

void TagEffectResponder::MarkFailed(Response& response, uint32 level) noexcept {
    response.failedFlush = flush_;
    response.failedLevel = level;
    response.refusedTags.Reset();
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
    if ((response.serial != 0 && response.level == level) || Failed(response, level)) {
        return;
    }

    const float value = static_cast<float>(level);
    ErrorCode error = ErrorCode::None;
    if (response.serial != 0) {
        const auto changed = owner_.Effects().SetLevel(response.serial, value);
        if (changed) {
            response.level = level;
            return;
        }

        // 다른 쪽이 지운 효과는 다시 걸지 않는다.
        if (changed.Error() == ErrorCode::NotFound) {
            return;
        }

        MarkFailed(response, level);
        // 셈하지 못했다. 까닭은 로그에 있다.
        if (changed.Error() == ErrorCode::InvalidArgument) {
            return;
        }

        error = changed.Error();
    } else {
        AbilitySystemComponent& component = owner_.Component();
        const auto spec = component.MakeEffectSpec(templates, effect, value);
        const auto applied = spec ? component.ApplyEffect(spec.Value())
                                  : Result<AbilityEffectApplied>::Failure(spec.Error());
        if (applied && !applied.Value().effect.IsNull()) {
            response.serial = applied.Value().effect.serial;
            response.level = level;
            return;
        }

        MarkFailed(response, level);
        if (applied) {
            const AbilityEffectRefusal refusal = applied.Value().refusal;
            if (refusal == AbilityEffectRefusal::Rule) {
                response.refusedTags.Emplace(owner_.Tags()->Revision());
            }

            // 까닭은 로그에 있다.
            retry_ = retry_ || refusal == AbilityEffectRefusal::TooDeep;
            return;
        }

        error = applied.Error();
    }

    // 게임 코드가 컴포넌트를 World에서 뺐다.
    if (!templates_) {
        return;
    }

    retry_ = true;
    Log::Error(LogAbilities,
               "Tag Effect Table {Asset} could not apply Ability Effect ({Effect}): {Error}",
               asset_, templates->Effect(effect).name, ErrorCodeName(error));
}

} // namespace rocks::detail
