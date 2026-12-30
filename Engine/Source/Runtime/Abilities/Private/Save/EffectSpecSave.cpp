// EffectSpecState의 저장과 복구 부분이다(Docs/Design/Abilities 10.2·10.3절).

#include "../AbilitySystemAccess.h"
#include "../AbilitySystemState.h"
#include "../EffectSpecState.h"
#include "AbilitySavedValues.h"

#include <Abilities/AbilitySystemComponent.h>
#include <Abilities/Save/AbilitySavedCapture.h>
#include <Abilities/Save/AbilitySavedEffect.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Tags/TagValues.h>

namespace rocks::detail {

namespace {

// capture에 맞는 저장한 수치다. 에셋이 굳히는지를 바꿨으면 값만이라도 쓴다. 없으면 null이다.
const AbilitySavedCapture* FindSavedCapture(const Array<AbilitySavedCapture>& saved,
                                            const AttributeCapture& capture) noexcept {
    const AbilitySavedCapture* found = nullptr;
    for (const AbilitySavedCapture& entry : saved) {
        const bool matches = entry.attribute == capture.attribute.field &&
                             entry.side == capture.side && math::IsFinite(entry.baseValue) &&
                             math::IsFinite(entry.currentValue);
        if (matches && entry.snapshot == capture.snapshot) {
            return &entry;
        }

        found = matches && found == nullptr ? &entry : found;
    }

    return found;
}

} // namespace

Result<void> EffectSpecState::SaveTo(const AbilitySystemComponent& owner,
                                     AbilitySavedEffect& out) const noexcept {
    out.level = level;
    out.stacks = stackCount;
    if (auto saved = AbilitySavedValues::SaveCallerValues(
            owner, effects_->Dictionary(), callerValues_.View(), *allocator_, out.callerValues);
        !saved) {
        return saved;
    }

    struct SavedTags {
        const tags::TagIdSet& from;
        tags::TagSet& to;
    };
    const SavedTags sets[] = {{grantedTags, out.grantedTags},
                              {addedAssetTags_, out.assetTags},
                              {sourceActorTags_, out.sourceActorTags},
                              {extraSourceTags_, out.extraSourceTags},
                              {targetTags_, out.targetTags}};
    for (const SavedTags& set : sets) {
        if (auto saved = tags::TryFromTagIdSet(set.from, set.to); !saved) {
            return saved;
        }
    }

    const Array<AttributeCapture>& captures = Effect().captures;
    for (usize index = 0; index < captured_.Size(); ++index) {
        const CapturedAttribute& captured = captured_[index];
        if (captured.IsMissing()) {
            continue;
        }

        const AbilitySavedCapture saved{
            .attribute = captures[index].attribute.field,
            .side = captures[index].side,
            .snapshot = captures[index].snapshot,
            .baseValue = captured.Read(AttributeCaptureValue::Base, Query()),
            .currentValue = captured.Read(AttributeCaptureValue::Current, Query())};
        if (auto added = out.captures.TryPushBack(saved); !added) {
            return added;
        }
    }

    struct SavedObject {
        ObjectHandle from;
        AbilitySavedObject& to;
    };
    const SavedObject objects[] = {{context.sourceComponent, out.source},
                                   {context.instigator, out.instigator},
                                   {context.causer, out.causer},
                                   {context.sourceObject, out.sourceObject}};
    for (const SavedObject& object : objects) {
        if (auto saved = AbilitySavedValues::SaveObject(owner, object.from, object.to); !saved) {
            return saved;
        }
    }

    out.hasOrigin = context.origin.HasValue();
    out.origin = context.origin.ValueOr(Vec3d{});
    return Result<void>::Success();
}

Result<AbilityEffectContext>
EffectSpecState::ReadContext(const AbilitySystemComponent& owner,
                             const AbilitySavedEffect& saved) noexcept {
    using Read = Result<AbilityEffectContext>;
    AbilityEffectContext context;
    struct ReadObject {
        const AbilitySavedObject& from;
        ObjectHandle& to;
    };
    const ReadObject objects[] = {{saved.source, context.sourceComponent},
                                  {saved.instigator, context.instigator},
                                  {saved.causer, context.causer},
                                  {saved.sourceObject, context.sourceObject}};
    for (const ReadObject& object : objects) {
        const auto found = AbilitySavedValues::FindObject(owner, object.from);
        if (!found) {
            return Read::Failure(found.Error());
        }

        object.to = found.Value();
    }

    if (saved.hasOrigin) {
        context.origin.Emplace(saved.origin);
    }

    return Read::Success(Move(context));
}

Result<void> EffectSpecState::RestoreCaptures(const AbilitySavedEffect& saved,
                                              AbilitySystemState* source,
                                              AbilitySystemState& target) noexcept {
    const Array<AttributeCapture>& captures = Effect().captures;
    if (auto resized = captured_.TryResize(captures.Size()); !resized) {
        return resized;
    }

    for (usize index = 0; index < captures.Size(); ++index) {
        const AttributeCapture& capture = captures[index];
        AbilitySystemState* const owner =
            capture.side == AttributeCaptureSide::Source ? source : &target;
        const SharedPtr<AttributeNode> live = owner != nullptr
                                                  ? owner->Attributes().Share(capture.attribute)
                                                  : SharedPtr<AttributeNode>{};
        const AbilitySavedCapture* const known = FindSavedCapture(saved.captures, capture);
        // 굳힌 수치는 원본이 그대로 있어도 저장한 값이다. 살아 있는 수치는 주인이 없을 때만 그렇다.
        const bool freezes = known != nullptr && (capture.snapshot || !live);
        auto captured =
            freezes ? captured_[index].Freeze(known->baseValue, known->currentValue, *allocator_)
                    : captured_[index].Take(live, capture.snapshot, *allocator_);
        if (!captured) {
            return captured;
        }
    }

    return CaptureDurationScales(source, target);
}

Result<SharedPtr<EffectSpecState>>
EffectSpecState::TryRestore(const SharedPtr<const AbilityTemplateSet>& effects,
                            const AbilitySavedEffect& saved, AbilitySystemState& target,
                            uint32& skippedTags, Allocator& allocator) noexcept {
    using Restored = Result<SharedPtr<EffectSpecState>>;
    if (!math::IsFinite(saved.level)) {
        return Restored::Failure(ErrorCode::InvalidArgument);
    }

    const AbilitySystemComponent& owner = target.Component();
    auto context = ReadContext(owner, saved);
    if (!context) {
        return Restored::Failure(context.Error());
    }

    const ObjectHandle sourceComponent = context.Value().sourceComponent;
    auto made = SharedPtr<EffectSpecState>::TryMake(allocator, effects, AbilityTemplateSet::Root,
                                                    saved.level, Move(context.Value()), allocator);
    if (!made) {
        return made;
    }

    EffectSpecState& spec = *made.Value();
    spec.stackCount = math::Max(saved.stacks, 1u);
    if (auto read = AbilitySavedValues::ReadCallerValues(
            owner, effects->Dictionary(), saved.callerValues, spec.callerValues_, skippedTags);
        !read) {
        return Restored::Failure(read.Error());
    }

    struct ReadSet {
        const tags::TagSet& from;
        tags::TagIdSet& to;
    };
    const ReadSet sets[] = {{saved.grantedTags, spec.grantedTags},
                            {saved.assetTags, spec.addedAssetTags_},
                            {saved.sourceActorTags, spec.sourceActorTags_},
                            {saved.extraSourceTags, spec.extraSourceTags_},
                            {saved.targetTags, spec.targetTags_}};
    for (const ReadSet& set : sets) {
        if (auto read = AbilitySavedValues::ReadTags(set.from, set.to, skippedTags); !read) {
            return Restored::Failure(read.Error());
        }
    }

    if (auto updated = spec.UpdateSourceTags(); !updated) {
        return Restored::Failure(updated.Error());
    }

    const SharedPtr<AbilitySystemState> source =
        AbilitySystemAccess::StateOf(owner.GetWorld(), sourceComponent);
    if (auto captured = spec.RestoreCaptures(saved, source.Get(), target); !captured) {
        return Restored::Failure(captured.Error());
    }

    return made;
}

} // namespace rocks::detail
