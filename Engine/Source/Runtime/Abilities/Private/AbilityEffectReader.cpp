#include "AbilityEffectReader.h"

#include "AttributeAggregate.h"
#include "BrokenAssetReference.h"

#include <Abilities/AbilityDefinition.generated.h>
#include <Abilities/AbilityDefinition.h>
#include <Abilities/AbilityEffect.generated.h>
#include <Abilities/AbilityEffect.h>
#include <Abilities/AttributeMagnitude.generated.h>
#include <Abilities/AttributeMagnitude.h>
#include <Abilities/AttributeSet.generated.h>
#include <Abilities/CalculatedMagnitude.generated.h>
#include <Abilities/CalculatedMagnitude.h>
#include <Abilities/CallerMagnitude.generated.h>
#include <Abilities/CallerMagnitude.h>
#include <Abilities/EffectAbilityGrant.generated.h>
#include <Abilities/EffectAbilityGrant.h>
#include <Abilities/EffectAdditional.generated.h>
#include <Abilities/EffectAdditional.h>
#include <Abilities/EffectAssetTags.generated.h>
#include <Abilities/EffectAssetTags.h>
#include <Abilities/EffectBlockAbilities.generated.h>
#include <Abilities/EffectBlockAbilities.h>
#include <Abilities/EffectCancelAbilities.generated.h>
#include <Abilities/EffectCancelAbilities.h>
#include <Abilities/EffectCaptureModifier.generated.h>
#include <Abilities/EffectCaptureModifier.h>
#include <Abilities/EffectChance.generated.h>
#include <Abilities/EffectChance.h>
#include <Abilities/EffectCondition.generated.h>
#include <Abilities/EffectCue.generated.h>
#include <Abilities/EffectCustomCondition.generated.h>
#include <Abilities/EffectCustomCondition.h>
#include <Abilities/EffectDataReader.h>
#include <Abilities/EffectExecution.generated.h>
#include <Abilities/EffectExecutionEntry.generated.h>
#include <Abilities/EffectExecutionEntry.h>
#include <Abilities/EffectGrantAbilities.generated.h>
#include <Abilities/EffectGrantAbilities.h>
#include <Abilities/EffectGrantedTags.generated.h>
#include <Abilities/EffectGrantedTags.h>
#include <Abilities/EffectImmunity.generated.h>
#include <Abilities/EffectImmunity.h>
#include <Abilities/EffectLink.generated.h>
#include <Abilities/EffectLink.h>
#include <Abilities/EffectMagnitude.generated.h>
#include <Abilities/EffectModifier.generated.h>
#include <Abilities/EffectRemoveOther.generated.h>
#include <Abilities/EffectRemoveOther.h>
#include <Abilities/EffectRule.generated.h>
#include <Abilities/EffectTagConditions.generated.h>
#include <Abilities/EffectTagConditions.h>
#include <Abilities/LeveledMagnitude.generated.h>
#include <Abilities/LeveledMagnitude.h>
#include <Abilities/MagnitudeCalculation.generated.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <CurveAssets/CurveTableAsset.generated.h>
#include <Object/NativeClass.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeRegistry.h>
#include <Tags/TagRequirements.h>
#include <Tags/TagValues.h>

namespace rocks {

namespace {

// 어느 레벨에서도 하한보다 짧은 시간인지다. 레벨에 따라 바뀌는 시간은 적용할 때 본다.
bool IsAlwaysTooShort(const LeveledValueTemplate& seconds) noexcept {
    return seconds.IsZero() || (seconds.IsConstant() && seconds.value < AbilityMinimumSeconds);
}

// 효과가 주는 태그가 자기 태그 조건을 반드시 깨는지다. 질의가 얽힌 것은 보지 않는다. 그런 고리는
// 실행할 때 끊는다(Docs/Design/Abilities 5.3절).
bool BreaksItself(const AbilityEffectTemplate& effect) noexcept {
    const tags::ResolvedTagRequirements& removal = effect.removalTags;
    return effect.grantedTags.HasAny(effect.ongoingTags.Ignored()) ||
           (!removal.Required().IsEmpty() && removal.Ignored().IsEmpty() &&
            removal.Query().IsEmpty() && effect.grantedTags.HasAll(removal.Required()));
}

Result<void> JoinOwningTags(AbilityEffectTemplate& effect) noexcept {
    if (auto copied = effect.owningTags.TryCopyFrom(effect.assetTags); !copied) {
        return copied;
    }

    for (const tags::TagId tag : effect.grantedTags.Tags()) {
        if (auto added = effect.owningTags.TryAdd(tag); !added) {
            return Result<void>::Failure(added.Error());
        }
    }

    return Result<void>::Success();
}

} // namespace

Result<void> AbilityEffectReader::Add(Kind kind, const char* problem) noexcept {
    const AbilityEffectIssue issue{kind, part_, item_, problem};
    for (usize index = firstIssue_; index < issues_.Size(); ++index) {
        if (issues_[index] == issue) {
            return Result<void>::Success();
        }
    }

    return issues_.TryPushBack(issue);
}

template <class T, class Fn>
Result<void> AbilityEffectReader::ReadPart(ObjectHandle handle, Fn&& fn) noexcept {
    if (handle.IsNull()) {
        return Add(Kind::Unreadable);
    }

    auto borrowed = assets_.Resolve<T>(access_, handle);
    if (!borrowed) {
        const ErrorCode code = borrowed.Error();
        const bool broken = detail::IsBrokenReference(code);
        return broken ? Add(Kind::Unreadable) : Result<void>::Failure(code);
    }

    auto data = borrowed.Value().Get();
    if (!data) {
        return Result<void>::Failure(data.Error());
    }

    const T& value = *data.Value();
    return fn(value);
}

template <class Base>
Result<void> AbilityEffectReader::ReadType(ObjectHandle handle, TypeId& out) noexcept {
    return ReadPart<Base>(handle, [&](const Base&) noexcept {
        auto lease = assets_.AcquireType(access_, handle);
        if (!lease) {
            return Result<void>::Failure(lease.Error());
        }

        out = lease.Value().Id();
        return Result<void>::Success();
    });
}

Result<void> AbilityEffectReader::Read(ObjectHandle effect, AbilityEffectTemplate& out) noexcept {
    self_ = effect;
    auto borrowed = assets_.Resolve<AbilityEffect>(access_, effect);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    auto data = borrowed.Value().Get();
    return data ? ReadValues(*data.Value(), out) : Result<void>::Failure(data.Error());
}

Result<void> AbilityEffectReader::ReadValues(const AbilityEffect& effect,
                                             AbilityEffectTemplate& out) noexcept {
    out.asset = effect.Id();
    MoveTo(Part::Effect);
    if (out.asset == AssetId{}) {
        if (auto added = Add(Kind::NotMainAsset); !added) {
            return added;
        }
    }

    if (auto read = ReadDuration(effect, out); !read) {
        return read;
    }

    if (auto read = ReadPeriod(effect, out); !read) {
        return read;
    }

    if (auto read = ReadStacking(effect, out); !read) {
        return read;
    }

    const Span<const ObjectHandle> modifiers = effect.modifiers.View();
    if (auto reserved = out.modifiers.TryReserve(modifiers.Size()); !reserved) {
        return reserved;
    }

    for (usize item = 0; item < modifiers.Size(); ++item) {
        MoveTo(Part::Modifier, item);
        if (auto read = ReadModifier(modifiers[item], out); !read) {
            return read;
        }
    }

    const Span<const ObjectHandle> executions = effect.executions.View();
    if (!executions.IsEmpty() && !out.IsInstant() && effect.period.value == 0.0f) {
        MoveTo(Part::Execution);
        if (auto added = Add(Kind::ExecutionNeverRuns); !added) {
            return added;
        }
    }

    for (usize item = 0; item < executions.Size(); ++item) {
        MoveTo(Part::Execution, item);
        if (auto read =
                ReadPart<EffectExecutionEntry>(executions[item],
                                               [&](const EffectExecutionEntry& entry) noexcept {
                                                   return ReadExecution(entry, out);
                                               });
            !read) {
            return read;
        }
    }

    if (auto read = ReadRules(effect, out); !read) {
        return read;
    }

    const Span<const ObjectHandle> cues = effect.cues.View();
    if (auto reserved = out.cues.TryReserve(cues.Size()); !reserved) {
        return reserved;
    }

    for (usize item = 0; item < cues.Size(); ++item) {
        MoveTo(Part::Cue, item);
        if (auto read = ReadCue(cues[item], out); !read) {
            return read;
        }
    }

    out.cueNeedsModifier = effect.cueNeedsModifier;
    out.suppressStackCues = effect.suppressStackCues;
    out.savable = effect.savable;
    return Result<void>::Success();
}

Result<void> AbilityEffectReader::ReadDuration(const AbilityEffect& effect,
                                               AbilityEffectTemplate& out) noexcept {
    out.durationPolicy = effect.durationPolicy;
    if (effect.durationPolicy != EffectDurationPolicy::Timed) {
        // 쓰지 않는 칸이다.
        return Result<void>::Success();
    }

    MoveTo(Part::Duration);
    if (effect.duration.Handle().IsNull()) {
        if (auto added = Add(Kind::MissingDuration); !added) {
            return added;
        }
    } else if (auto read = ReadTime(effect.duration.Handle(), out, out.duration); !read) {
        return read;
    }

    if (effect.maxDuration.Handle().IsNull()) {
        return Result<void>::Success();
    }

    MoveTo(Part::MaxDuration);
    return ReadTime(effect.maxDuration.Handle(), out, out.maxDuration);
}

Result<void> AbilityEffectReader::ReadTime(ObjectHandle handle, AbilityEffectTemplate& effect,
                                           Optional<EffectMagnitudeTemplate>& out) noexcept {
    const usize before = issues_.Size();
    EffectMagnitudeTemplate& time = out.Emplace();
    if (auto read = ReadMagnitude(handle, effect, time); !read || issues_.Size() != before) {
        return read;
    }

    const auto* const leveled = time.TryGet<LeveledMagnitudeTemplate>();
    return leveled != nullptr && IsAlwaysTooShort(leveled->magnitude) ? Add(Kind::TooShort)
                                                                      : Result<void>::Success();
}

Result<void> AbilityEffectReader::ReadPeriod(const AbilityEffect& effect,
                                             AbilityEffectTemplate& out) noexcept {
    out.executeOnApply = effect.executeOnApply;
    out.periodInhibition = effect.periodInhibition;
    if (effect.period.value == 0.0f) {
        // 주기가 없다. 테이블과 행은 쓰지 않는 칸이다.
        return Result<void>::Success();
    }

    MoveTo(Part::Period);
    if (out.IsInstant()) {
        return Add(Kind::InstantPeriod);
    }

    const usize before = issues_.Size();
    if (auto read = ReadLeveled(effect.period, out.period); !read || issues_.Size() != before) {
        return read;
    }

    return IsAlwaysTooShort(out.period) ? Add(Kind::TooShort) : Result<void>::Success();
}

Result<void> AbilityEffectReader::ReadStacking(const AbilityEffect& effect,
                                               AbilityEffectTemplate& out) noexcept {
    out.stacking = effect.stacking;
    // 쌓지 않는 효과도 한 번에 여럿을 적용할 수 있다(AbilityEffectSpec::SetStackCount).
    out.scaleByStacks = effect.scaleByStacks;
    if (effect.stacking == EffectStacking::None) {
        // 나머지는 쓰지 않는 칸이다.
        return Result<void>::Success();
    }

    out.stackLimit = effect.stackLimit;
    out.stackDuration = effect.stackDuration;
    out.stackPeriod = effect.stackPeriod;
    out.stackExpiration = effect.stackExpiration;
    out.denyOverflow = effect.denyOverflow;
    out.clearOnOverflow = effect.clearOnOverflow;

    MoveTo(Part::Effect);
    if (out.IsInstant()) {
        if (auto added = Add(Kind::InstantStacking); !added) {
            return added;
        }
    }

    if (effect.clearOnOverflow && !effect.denyOverflow) {
        if (auto added = Add(Kind::ClearWithoutDeny); !added) {
            return added;
        }
    }

    const Span<const ObjectHandle> effects = effect.overflowEffects.View();
    const bool overflows = !effects.IsEmpty() || effect.denyOverflow || effect.clearOnOverflow;
    if (overflows && effect.stackLimit == 0) {
        if (auto added = Add(Kind::OverflowWithoutLimit); !added) {
            return added;
        }
    }

    for (usize item = 0; item < effects.Size(); ++item) {
        MoveTo(Part::OverflowEffect, item);
        if (auto read = effects[item] == self_ ? Add(Kind::OverflowIntoItself)
                                               : ReadLinked(effects[item], out.overflowEffects);
            !read) {
            return read;
        }
    }

    return Result<void>::Success();
}

template <class Source>
Result<void> AbilityEffectReader::ReadModifierValues(const Source& source,
                                                     AbilityEffectTemplate& effect,
                                                     EffectModifierTemplate& out) noexcept {
    out.op = source.op;
    out.channel = source.channel;
    if (source.channel >= detail::AttributeAggregate::ChannelCount) {
        if (auto added = Add(Kind::InvalidChannel); !added) {
            return added;
        }
    }

    if (auto read = ReadAttribute(source.attribute, out.attribute); !read) {
        return read;
    }

    const ObjectHandle magnitude = source.magnitude.Handle();
    if (auto read = magnitude.IsNull() ? Add(Kind::MissingMagnitude)
                                       : ReadMagnitude(magnitude, effect, out.magnitude);
        !read) {
        return read;
    }

    if (auto read = ReadRequirements(source.sourceTags, out.sourceTags); !read) {
        return read;
    }

    return ReadRequirements(source.targetTags, out.targetTags);
}

Result<void> AbilityEffectReader::ReadModifier(ObjectHandle handle,
                                               AbilityEffectTemplate& out) noexcept {
    return ReadPart<EffectModifier>(handle, [&](const EffectModifier& source) noexcept {
        EffectModifierTemplate modifier(dictionary_, allocator_);
        if (auto read = ReadModifierValues(source, out, modifier); !read) {
            return read;
        }

        return out.modifiers.TryPushBack(Move(modifier));
    });
}

Result<void> AbilityEffectReader::ReadExecution(const EffectExecutionEntry& source,
                                                AbilityEffectTemplate& out) noexcept {
    EffectExecutionTemplate entry(allocator_);
    Array<uint32> captured(allocator_);
    const ObjectHandle execution = source.execution.Handle();
    const usize before = issues_.Size();
    if (!execution.IsNull()) {
        if (auto read = ReadExecutionCalculation(execution, out, entry, captured); !read) {
            return read;
        }
    } else if (source.links.View().IsEmpty()) {
        if (auto added = Add(Kind::EmptyExecution); !added) {
            return added;
        }
    }

    const bool knowsCaptured = issues_.Size() == before;
    for (const ObjectHandle modifier : source.captureModifiers.View()) {
        if (auto read =
                ReadCaptureModifier(modifier, knowsCaptured ? &captured : nullptr, out, entry);
            !read) {
            return read;
        }
    }

    // 계산이 고르는 항목은 자기 자신에 이을 수 있다. 계산이 없으면 늘 걸므로, 걸릴 때마다 실행하는
    // 효과면 끝없이 이어진다.
    const bool executesWhenStacked =
        out.stacking == EffectStacking::None || out.stackPeriod == EffectStackPeriod::Restart;
    const bool executesWhenApplied =
        out.IsInstant() || (out.HasPeriod() && out.executeOnApply && executesWhenStacked);
    const bool always = execution.IsNull() && executesWhenApplied;
    for (const ObjectHandle link : source.links.View()) {
        if (auto read = ReadLink(link, always, out, entry.links); !read) {
            return read;
        }
    }

    return out.executions.TryPushBack(Move(entry));
}

Result<void> AbilityEffectReader::ReadExecutionCalculation(ObjectHandle handle,
                                                           AbilityEffectTemplate& effect,
                                                           EffectExecutionTemplate& out,
                                                           Array<uint32>& captured) noexcept {
    return ReadPart<EffectExecution>(handle, [&](const EffectExecution& source) noexcept {
        EffectDataReader reader(*this, effect, &captured);
        auto made = source.CreateRuntimeExecution(reader);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        out.execution = Move(made.Value());
        return out.execution ? Result<void>::Success() : Add(Kind::NoRuntimeRule);
    });
}

Result<void> AbilityEffectReader::ReadCaptureModifier(ObjectHandle handle,
                                                      const Array<uint32>* captured,
                                                      AbilityEffectTemplate& effect,
                                                      EffectExecutionTemplate& out) noexcept {
    return ReadPart<EffectCaptureModifier>(
        handle, [&](const EffectCaptureModifier& source) noexcept {
            EffectCaptureModifierTemplate change(dictionary_, allocator_);
            change.side = source.side;
            if (auto read = ReadModifierValues(source, effect, change.modifier); !read) {
                return read;
            }

            const AttributeKey& attribute = change.modifier.attribute;
            bool reads = captured == nullptr || !attribute.IsValid();
            for (usize index = 0; !reads && index < captured->Size(); ++index) {
                const AttributeCapture& capture = effect.captures[(*captured)[index]];
                reads = capture.attribute == attribute && capture.side == source.side;
            }

            if (!reads) {
                if (auto added = Add(Kind::UncapturedAttribute); !added) {
                    return added;
                }
            }

            return out.captureModifiers.TryPushBack(Move(change));
        });
}

Result<void> AbilityEffectReader::ReadCue(ObjectHandle handle,
                                          AbilityEffectTemplate& out) noexcept {
    return ReadPart<EffectCue>(handle, [&](const EffectCue& source) noexcept {
        EffectCueTemplate cue(dictionary_, allocator_);
        if (source.tags.tags.IsEmpty()) {
            if (auto added = Add(Kind::MissingCueTag); !added) {
                return added;
            }
        }

        if (auto read = ReadTags(source.tags, cue.tags); !read) {
            return read;
        }

        if (!source.magnitude.IsNull() || !source.magnitude.attribute.IsNone()) {
            if (auto read = ReadAttribute(source.magnitude, cue.magnitude); !read) {
                return read;
            }
        }

        if (auto checked = CheckFinite(source.minLevel); !checked) {
            return checked;
        }

        if (auto checked = CheckFinite(source.maxLevel); !checked) {
            return checked;
        }

        if (source.maxLevel < source.minLevel) {
            if (auto added = Add(Kind::InvalidCueLevels); !added) {
                return added;
            }
        }

        cue.minLevel = source.minLevel;
        cue.maxLevel = source.maxLevel;
        return out.cues.TryPushBack(Move(cue));
    });
}

Result<void> AbilityEffectReader::ReadRules(const AbilityEffect& effect,
                                            AbilityEffectTemplate& out) noexcept {
    const Span<const ObjectHandle> rules = effect.rules.View();
    Array<TypeId> types(allocator_);
    // 태그 조건 규칙의 자리다.
    usize conditions = 0;
    const usize before = issues_.Size();
    for (usize item = 0; item < rules.Size(); ++item) {
        MoveTo(Part::Rule, item);
        TypeId type{};
        if (auto read = ReadType<EffectRule>(rules[item], type); !read) {
            return read;
        }

        if (type == TypeId{}) {
            continue;
        }

        if (types.Contains(type)) {
            if (auto added = Add(Kind::DuplicateRule); !added) {
                return added;
            }

            continue;
        }

        if (auto added = types.TryPushBack(type); !added) {
            return added;
        }

        conditions = type == ObjectTypeIdOf<EffectTagConditions>() ? item : conditions;
        if (auto read = ReadRule(rules[item], type, out); !read) {
            return read;
        }
    }

    if (auto joined = JoinOwningTags(out); !joined) {
        return joined;
    }

    if (issues_.Size() != before || !BreaksItself(out)) {
        return Result<void>::Success();
    }

    MoveTo(Part::Rule, conditions);
    return Add(Kind::RuleBreaksItself);
}

Result<void> AbilityEffectReader::ReadRule(ObjectHandle handle, TypeId type,
                                           AbilityEffectTemplate& out) noexcept {
    if (type == ObjectTypeIdOf<EffectAssetTags>()) {
        return ReadPart<EffectAssetTags>(handle, [&](const EffectAssetTags& source) noexcept {
            return ReadTags(source.tags, out.assetTags);
        });
    }

    if (type == ObjectTypeIdOf<EffectGrantedTags>()) {
        return ReadPart<EffectGrantedTags>(handle, [&](const EffectGrantedTags& source) noexcept {
            if (out.IsInstant() && !source.tags.tags.IsEmpty()) {
                if (auto added = Add(Kind::InstantRule); !added) {
                    return added;
                }
            }

            return ReadTags(source.tags, out.grantedTags);
        });
    }

    if (type == ObjectTypeIdOf<EffectTagConditions>()) {
        return ReadPart<EffectTagConditions>(handle,
                                             [&](const EffectTagConditions& source) noexcept {
                                                 return ReadTagConditions(source, out);
                                             });
    }

    if (type == ObjectTypeIdOf<EffectChance>()) {
        return ReadPart<EffectChance>(handle, [&](const EffectChance& source) noexcept {
            return ReadLeveled(source.chance, out.chance.Emplace());
        });
    }

    if (type == ObjectTypeIdOf<EffectCustomCondition>()) {
        return ReadPart<EffectCustomCondition>(
            handle, [&](const EffectCustomCondition& source) noexcept {
                for (const ObjectHandle condition : source.conditions.View()) {
                    if (auto read = ReadCondition(condition, out); !read) {
                        return read;
                    }
                }

                return Result<void>::Success();
            });
    }

    if (type == ObjectTypeIdOf<EffectImmunity>()) {
        return ReadPart<EffectImmunity>(handle, [&](const EffectImmunity& source) noexcept {
            return ReadImmunity(source, out);
        });
    }

    if (type == ObjectTypeIdOf<EffectRemoveOther>()) {
        return ReadPart<EffectRemoveOther>(handle, [&](const EffectRemoveOther& source) noexcept {
            return ReadRemoveOther(source, out);
        });
    }

    if (type == ObjectTypeIdOf<EffectAdditional>()) {
        return ReadPart<EffectAdditional>(handle, [&](const EffectAdditional& source) noexcept {
            return ReadAdditional(source, out);
        });
    }

    if (type == ObjectTypeIdOf<EffectGrantAbilities>()) {
        return ReadPart<EffectGrantAbilities>(handle,
                                              [&](const EffectGrantAbilities& source) noexcept {
                                                  return ReadGrantAbilities(source, out);
                                              });
    }

    if (type == ObjectTypeIdOf<EffectBlockAbilities>()) {
        return ReadPart<EffectBlockAbilities>(handle,
                                              [&](const EffectBlockAbilities& source) noexcept {
                                                  return ReadBlockAbilities(source, out);
                                              });
    }

    if (type == ObjectTypeIdOf<EffectCancelAbilities>()) {
        return ReadPart<EffectCancelAbilities>(handle,
                                               [&](const EffectCancelAbilities& source) noexcept {
                                                   return ReadCancelAbilities(source, out);
                                               });
    }

    return ReadPart<EffectRule>(
        handle, [&](const EffectRule& source) noexcept { return ReadGameRule(source, out); });
}

Result<void> AbilityEffectReader::ReadTagConditions(const EffectTagConditions& source,
                                                    AbilityEffectTemplate& out) noexcept {
    if (auto read = ReadRequirements(source.application, out.applicationTags); !read) {
        return read;
    }

    if (out.IsInstant() && (!source.ongoing.IsEmpty() || !source.removal.IsEmpty())) {
        if (auto added = Add(Kind::InstantRule); !added) {
            return added;
        }
    }

    if (auto read = ReadRequirements(source.ongoing, out.ongoingTags); !read) {
        return read;
    }

    return ReadRequirements(source.removal, out.removalTags);
}

Result<void> AbilityEffectReader::ReadImmunity(const EffectImmunity& source,
                                               AbilityEffectTemplate& out) noexcept {
    if (out.IsInstant() && !source.queries.IsEmpty()) {
        if (auto added = Add(Kind::InstantRule); !added) {
            return added;
        }
    }

    return ReadQueries(source.queries, out.immunity);
}

Result<void> AbilityEffectReader::ReadRemoveOther(const EffectRemoveOther& source,
                                                  AbilityEffectTemplate& out) noexcept {
    if (out.HasPeriod() && !source.queries.IsEmpty()) {
        if (auto added = Add(Kind::PeriodicRemoveOther); !added) {
            return added;
        }
    }

    return ReadQueries(source.queries, out.removeOther);
}

Result<void> AbilityEffectReader::ReadAdditional(const EffectAdditional& source,
                                                 AbilityEffectTemplate& out) noexcept {
    out.copyCallerData = source.copyCallerData;
    for (const ObjectHandle link : source.onApplied.View()) {
        if (auto read = ReadLink(link, true, out, out.onApplied); !read) {
            return read;
        }
    }

    const bool completes = !source.onCompleteAlways.View().IsEmpty() ||
                           !source.onExpired.View().IsEmpty() ||
                           !source.onRemovedEarly.View().IsEmpty();
    if (out.IsInstant() && completes) {
        if (auto added = Add(Kind::InstantRule); !added) {
            return added;
        }
    }

    if (auto read = ReadLinkedList(source.onCompleteAlways, out.onCompleteAlways); !read) {
        return read;
    }

    if (auto read = ReadLinkedList(source.onExpired, out.onExpired); !read) {
        return read;
    }

    return ReadLinkedList(source.onRemovedEarly, out.onRemovedEarly);
}

Result<void> AbilityEffectReader::ReadGrantAbilities(const EffectGrantAbilities& source,
                                                     AbilityEffectTemplate& out) noexcept {
    const Span<const ObjectHandle> grants = source.grants.View();
    if (out.IsInstant() && !grants.IsEmpty()) {
        if (auto added = Add(Kind::InstantRule); !added) {
            return added;
        }
    }

    for (const ObjectHandle grant : grants) {
        if (auto read = ReadPart<EffectAbilityGrant>(grant,
                                                     [&](const EffectAbilityGrant& entry) noexcept {
                                                         return ReadGrantedAbility(entry, out);
                                                     });
            !read) {
            return read;
        }
    }

    return Result<void>::Success();
}

Result<void> AbilityEffectReader::ReadGrantedAbility(const EffectAbilityGrant& source,
                                                     AbilityEffectTemplate& out) noexcept {
    EffectAbilityGrantTemplate grant;
    grant.removal = source.removal;
    if (!(source.inputTag == tags::Tag{})) {
        grant.inputTag = tags::Resolve(dictionary_, source.inputTag);
        if (!grant.inputTag.IsValid()) {
            if (auto added = Add(Kind::UnknownTag); !added) {
                return added;
            }
        }
    }

    if (auto read = ReadLeveled(source.level, grant.level); !read) {
        return read;
    }

    const ObjectHandle ability = source.ability.Handle();
    return ReadPart<AbilityDefinition>(ability, [&](const AbilityDefinition& definition) noexcept {
        if (definition.Id() == AssetId{}) {
            return Add(Kind::NotMainAsset);
        }

        if (linkedAbilities_.Contains(ability)) {
            return Add(Kind::DuplicateAbility);
        }

        grant.ability = static_cast<uint32>(linkedAbilities_.Size());
        if (auto added = linkedAbilities_.TryPushBack(ability); !added) {
            return added;
        }

        return out.grantedAbilities.TryPushBack(Move(grant));
    });
}

Result<void> AbilityEffectReader::ReadBlockAbilities(const EffectBlockAbilities& source,
                                                     AbilityEffectTemplate& out) noexcept {
    if (out.IsInstant() && !source.tags.tags.IsEmpty()) {
        if (auto added = Add(Kind::InstantRule); !added) {
            return added;
        }
    }

    return ReadTags(source.tags, out.blockedAbilities);
}

Result<void> AbilityEffectReader::ReadCancelAbilities(const EffectCancelAbilities& source,
                                                      AbilityEffectTemplate& out) noexcept {
    out.cancelWhen = source.when;
    if (source.with.tags.IsEmpty() && source.without.tags.IsEmpty()) {
        return Add(Kind::EmptyCancel);
    }

    if (source.when == EffectCancelWhen::Executed && !out.IsInstant() && !out.HasPeriod()) {
        if (auto added = Add(Kind::CancelNeverRuns); !added) {
            return added;
        }
    }

    if (auto read = ReadTags(source.with, out.cancelWith); !read) {
        return read;
    }

    return ReadTags(source.without, out.cancelWithout);
}

Result<void> AbilityEffectReader::ReadLink(ObjectHandle handle, bool always,
                                           const AbilityEffectTemplate& effect,
                                           Array<EffectLinkTemplate>& out) noexcept {
    return ReadPart<EffectLink>(handle, [&](const EffectLink& source) noexcept {
        const ObjectHandle target = source.effect.Handle();
        EffectLinkTemplate link(dictionary_, allocator_);
        link.number = nextLink_++;
        link.endWithOwner = source.endWithOwner;
        link.stacksToRemove =
            source.stacksToRemove == 0 ? EffectLinkTemplate::AllStacks : source.stacksToRemove;
        if (auto read = ReadTags(source.requiredSourceTags, link.requiredSourceTags); !read) {
            return read;
        }

        // 거는 동안 원본의 태그는 거의 바뀌지 않는다. 태그 조건이 있어도 고리는 끊기지 않는다.
        if (always && target == self_) {
            if (auto added = Add(Kind::LinkIntoItself); !added) {
                return added;
            }
        }

        bool instant = effect.IsInstant();
        if (source.endWithOwner && !target.IsNull()) {
            if (auto read = ReadPart<AbilityEffect>(target,
                                                    [&](const AbilityEffect& other) noexcept {
                                                        instant = instant ||
                                                                  other.durationPolicy ==
                                                                      EffectDurationPolicy::Instant;
                                                        return Result<void>::Success();
                                                    });
                !read) {
                return read;
            }
        }

        if (source.endWithOwner && instant) {
            if (auto added = Add(Kind::InstantLink); !added) {
                return added;
            }
        }

        Array<uint32> place(allocator_);
        if (auto read = ReadLinked(target, place); !read || place.IsEmpty()) {
            return read;
        }

        link.effect = place[0];
        return out.TryPushBack(Move(link));
    });
}

Result<void> AbilityEffectReader::ReadLinked(ObjectHandle effect, Array<uint32>& out) noexcept {
    return ReadPart<AbilityEffect>(effect, [&](const AbilityEffect& other) noexcept {
        if (other.Id() == AssetId{}) {
            return Add(Kind::NotMainAsset);
        }

        const uint32 place = static_cast<uint32>(linked_.Size());
        if (auto added = linked_.TryPushBack(effect); !added) {
            return added;
        }

        return out.TryPushBack(place);
    });
}

Result<void> AbilityEffectReader::ReadLinkedList(const ObjectRefArray<AbilityEffect>& source,
                                                 Array<uint32>& out) noexcept {
    for (const ObjectHandle effect : source.View()) {
        if (auto read = ReadLinked(effect, out); !read) {
            return read;
        }
    }

    return Result<void>::Success();
}

Result<void> AbilityEffectReader::ReadQueries(const Array<EffectQuery>& source,
                                              Array<AbilityEffectQuery>& out) noexcept {
    for (const EffectQuery& query : source) {
        auto added = out.TryEmplaceBack(dictionary_, allocator_);
        if (!added) {
            return Result<void>::Failure(added.Error());
        }

        if (auto read = ReadQuery(query, *added.Value()); !read) {
            return read;
        }
    }

    return Result<void>::Success();
}

Result<void> AbilityEffectReader::ReadQuery(const EffectQuery& source,
                                            AbilityEffectQuery& out) noexcept {
    const bool readsAttribute = !source.attribute.IsNull() || !source.attribute.attribute.IsNone();
    if (source.owningTags.IsEmpty() && source.assetTags.IsEmpty() && source.sourceTags.IsEmpty() &&
        !readsAttribute && source.effect.IsNull()) {
        return Add(Kind::EmptyQuery);
    }

    if (auto read = ReadRequirements(source.owningTags, out.owningTags); !read) {
        return read;
    }

    if (auto read = ReadRequirements(source.assetTags, out.assetTags); !read) {
        return read;
    }

    if (auto read = ReadRequirements(source.sourceTags, out.sourceTags); !read) {
        return read;
    }

    if (readsAttribute) {
        if (auto read = ReadAttribute(source.attribute, out.attribute); !read) {
            return read;
        }
    }

    out.effect = source.effect.asset;
    // 효과는 패키지의 대표 에셋이다.
    return source.effect.objectPath.IsEmpty() ? Result<void>::Success() : Add(Kind::NotMainAsset);
}

Result<void> AbilityEffectReader::ReadCondition(ObjectHandle handle,
                                                AbilityEffectTemplate& out) noexcept {
    return ReadPart<EffectCondition>(handle, [&](const EffectCondition& source) noexcept {
        EffectDataReader reader(*this, out);
        auto made = source.CreateRuntimeCondition(reader);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        return made.Value() ? out.conditions.TryPushBack(Move(made.Value()))
                            : Add(Kind::NoRuntimeRule);
    });
}

Result<void> AbilityEffectReader::ReadGameRule(const EffectRule& source,
                                               AbilityEffectTemplate& out) noexcept {
    EffectDataReader reader(*this, out);
    auto made = source.CreateRuntimeRule(reader);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    return made.Value() ? out.rules.TryPushBack(Move(made.Value())) : Add(Kind::NoRuntimeRule);
}

Result<void> AbilityEffectReader::ReadMagnitude(ObjectHandle handle, AbilityEffectTemplate& effect,
                                                EffectMagnitudeTemplate& out) noexcept {
    // 종류를 먼저 본다. 틀린 형식으로 빌리는 것과 읽을 수 없는 것을 가르지 않아도 된다.
    TypeId type{};
    if (auto read = ReadType<EffectMagnitude>(handle, type); !read || type == TypeId{}) {
        return read;
    }

    if (type == ObjectTypeIdOf<LeveledMagnitude>()) {
        return ReadPart<LeveledMagnitude>(handle, [&](const LeveledMagnitude& source) noexcept {
            return ReadLeveled(source.magnitude, out.Emplace<LeveledMagnitudeTemplate>().magnitude);
        });
    }

    if (type == ObjectTypeIdOf<AttributeMagnitude>()) {
        return ReadPart<AttributeMagnitude>(handle, [&](const AttributeMagnitude& source) noexcept {
            return ReadAttributeMagnitude(source, effect, out);
        });
    }

    if (type == ObjectTypeIdOf<CallerMagnitude>()) {
        return ReadPart<CallerMagnitude>(handle, [&](const CallerMagnitude& source) noexcept {
            return ReadCallerMagnitude(source, out);
        });
    }

    if (type == ObjectTypeIdOf<CalculatedMagnitude>()) {
        return ReadPart<CalculatedMagnitude>(
            handle, [&](const CalculatedMagnitude& source) noexcept {
                return ReadCalculatedMagnitude(source, effect, out);
            });
    }

    // 이 모듈이 모르는 종류다.
    return Add(Kind::Unreadable);
}

Result<void> AbilityEffectReader::ReadAttributeMagnitude(const AttributeMagnitude& source,
                                                         AbilityEffectTemplate& effect,
                                                         EffectMagnitudeTemplate& out) noexcept {
    auto& magnitude = out.Emplace<AttributeMagnitudeTemplate>(dictionary_, allocator_);
    magnitude.value = source.value;
    magnitude.channel = source.channel;
    if (source.value == AttributeCaptureValue::UpToChannel &&
        source.channel >= detail::AttributeAggregate::ChannelCount) {
        if (auto added = Add(Kind::InvalidChannel); !added) {
            return added;
        }
    }

    AttributeCapture capture{.side = source.side, .snapshot = source.snapshot};
    if (auto read = ReadAttribute(source.attribute, capture.attribute); !read) {
        return read;
    }

    if (auto added = AddCapture(capture, effect, magnitude.capture); !added) {
        return added;
    }

    if (auto read = ReadCurve(source.curve.table.Handle(), source.curve.row, magnitude.curve);
        !read) {
        return read;
    }

    if (auto read = ReadTags(source.sourceTags, magnitude.sourceTags); !read) {
        return read;
    }

    if (auto read = ReadTags(source.targetTags, magnitude.targetTags); !read) {
        return read;
    }

    if (auto read = ReadLeveled(source.coefficient, magnitude.coefficient); !read) {
        return read;
    }

    if (auto read = ReadLeveled(source.preAdd, magnitude.preAdd); !read) {
        return read;
    }

    return ReadLeveled(source.postAdd, magnitude.postAdd);
}

Result<void> AbilityEffectReader::AddCapture(const AttributeCapture& capture,
                                             AbilityEffectTemplate& effect, uint32& out) noexcept {
    Array<AttributeCapture>& captures = effect.captures;
    usize index = 0;
    while (index < captures.Size() && !(captures[index] == capture)) {
        ++index;
    }

    out = static_cast<uint32>(index);
    return index < captures.Size() ? Result<void>::Success() : captures.TryPushBack(capture);
}

Result<void> AbilityEffectReader::ReadCalculatedMagnitude(const CalculatedMagnitude& source,
                                                          AbilityEffectTemplate& effect,
                                                          EffectMagnitudeTemplate& out) noexcept {
    auto& magnitude = out.Emplace<CalculatedMagnitudeTemplate>(allocator_);
    const ObjectHandle calculation = source.calculation.Handle();
    if (calculation.IsNull()) {
        if (auto added = Add(Kind::MissingCalculation); !added) {
            return added;
        }
    } else if (auto read = ReadPart<MagnitudeCalculation>(
                   calculation,
                   [&](const MagnitudeCalculation& value) noexcept {
                       EffectDataReader reader(*this, effect, &magnitude.captures);
                       auto made = value.CreateRuntimeCalculation(reader);
                       if (!made) {
                           return Result<void>::Failure(made.Error());
                       }

                       magnitude.calculation = Move(made.Value());
                       return magnitude.calculation ? Result<void>::Success()
                                                    : Add(Kind::NoRuntimeRule);
                   });
               !read) {
        return read;
    }

    if (auto read = ReadLeveled(source.coefficient, magnitude.coefficient); !read) {
        return read;
    }

    if (auto read = ReadLeveled(source.preAdd, magnitude.preAdd); !read) {
        return read;
    }

    if (auto read = ReadLeveled(source.postAdd, magnitude.postAdd); !read) {
        return read;
    }

    return ReadCurve(source.finalCurve.table.Handle(), source.finalCurve.row, magnitude.finalCurve);
}

Result<void> AbilityEffectReader::ReadCallerMagnitude(const CallerMagnitude& source,
                                                      EffectMagnitudeTemplate& out) noexcept {
    auto& magnitude = out.Emplace<CallerMagnitudeTemplate>();
    magnitude.name = source.name;
    magnitude.optional = source.optional;
    magnitude.fallback = source.fallback;
    if (auto checked = CheckFinite(source.fallback); !checked) {
        return checked;
    }

    if (source.tag == tags::Tag{}) {
        return source.name.IsNone() ? Add(Kind::MissingCallerKey) : Result<void>::Success();
    }

    magnitude.tag = tags::Resolve(dictionary_, source.tag);
    return magnitude.tag.IsValid() ? Result<void>::Success() : Add(Kind::UnknownTag);
}

Result<void> AbilityEffectReader::ReadLeveled(const LeveledValue& source,
                                              LeveledValueTemplate& out) noexcept {
    out.value = source.value;
    if (auto checked = CheckFinite(source.value); !checked) {
        return checked;
    }

    return ReadCurve(source.table.Handle(), source.row, out.curve);
}

Result<void> AbilityEffectReader::ReadCurve(ObjectHandle table, Name row,
                                            SharedPtr<const CurveRowTemplate>& out) noexcept {
    if (table.IsNull()) {
        return row.IsNone() ? Result<void>::Success() : Add(Kind::MissingCurveTable);
    }

    return ReadPart<CurveTableAsset>(table, [&](const CurveTableAsset& source) noexcept {
        auto copied = CurveRowTemplate::Copy(source, row, allocator_);
        if (!copied) {
            return copied.Error() == ErrorCode::NotFound ? Add(Kind::MissingCurveRow)
                                                         : Result<void>::Failure(copied.Error());
        }

        out = Move(copied.Value());
        return Result<void>::Success();
    });
}

Result<void> AbilityEffectReader::ReadAttribute(const AttributeRef& source,
                                                AttributeKey& out) noexcept {
    if (source.IsNull()) {
        return Add(Kind::MissingAttribute);
    }

    // 모르는 묶음, 묶음이 아닌 타입, 모르는 수치를 가른다. 앞과 뒤가 모두 NotFound라 묶음부터
    // 본다.
    if (auto set = source.set.Resolve(assets_.Types()); !set) {
        switch (set.Error()) {
        case ErrorCode::NotFound:
            return Add(Kind::UnknownAttributeSet);
        case ErrorCode::InvalidArgument:
            return Add(Kind::NotAttributeSet);
        default:
            return Result<void>::Failure(set.Error());
        }
    }

    NamePool* const names = assets_.Names();
    if (names == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    auto key = source.Resolve(assets_.Types(), *names);
    if (!key) {
        return key.Error() == ErrorCode::NotFound ? Add(Kind::UnknownAttribute)
                                                  : Result<void>::Failure(key.Error());
    }

    out = key.Value();
    return Result<void>::Success();
}

Result<void> AbilityEffectReader::ReadTags(const tags::TagSet& source,
                                           tags::TagIdSet& out) noexcept {
    auto unknown = tags::TryToTagIdSet(dictionary_, source, out);
    if (!unknown) {
        return Result<void>::Failure(unknown.Error());
    }

    return unknown.Value() == 0 ? Result<void>::Success() : Add(Kind::UnknownTag);
}

Result<void> AbilityEffectReader::ReadRequirements(const tags::TagRequirements& source,
                                                   tags::ResolvedTagRequirements& out) noexcept {
    auto unknown = out.Read(source);
    if (unknown) {
        return unknown.Value() == 0 ? Result<void>::Success() : Add(Kind::UnknownTag);
    }

    if (unknown.Error() != ErrorCode::InvalidArgument) {
        return Result<void>::Failure(unknown.Error());
    }

    if (auto added = Add(Kind::MalformedTagQuery); !added) {
        return added;
    }

    // 질의가 깨졌어도 나머지 태그의 잘못은 알린다.
    tags::TagIdSet read(dictionary_, allocator_);
    if (auto required = ReadTags(source.required, read); !required) {
        return required;
    }

    return ReadTags(source.ignored, read);
}

Result<void> AbilityEffectReader::CheckFinite(float value) noexcept {
    return math::IsFinite(value) ? Result<void>::Success() : Add(Kind::NotFinite);
}

} // namespace rocks
