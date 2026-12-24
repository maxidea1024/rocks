#include "AbilityEffectReader.h"

#include "AttributeAggregate.h"

#include <Abilities/AbilityEffect.generated.h>
#include <Abilities/AbilityEffect.h>
#include <Abilities/AttributeMagnitude.generated.h>
#include <Abilities/AttributeMagnitude.h>
#include <Abilities/AttributeSet.generated.h>
#include <Abilities/CallerMagnitude.generated.h>
#include <Abilities/CallerMagnitude.h>
#include <Abilities/EffectCue.generated.h>
#include <Abilities/EffectMagnitude.generated.h>
#include <Abilities/EffectModifier.generated.h>
#include <Abilities/LeveledMagnitude.generated.h>
#include <Abilities/LeveledMagnitude.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <CurveAssets/CurveTableAsset.generated.h>
#include <Object/NativeClass.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeRegistry.h>
#include <Tags/TagRequirements.h>
#include <Tags/TagValues.h>

namespace rocks {

Result<void> AbilityEffectReader::Add(Kind kind) noexcept {
    const AbilityEffectIssue issue{kind, part_, item_};
    return issues_.Contains(issue) ? Result<void>::Success() : issues_.TryPushBack(issue);
}

template <class T, class Fn>
Result<void> AbilityEffectReader::ReadPart(ObjectHandle handle, Fn&& fn) noexcept {
    if (handle.IsNull()) {
        return Add(Kind::Unreadable);
    }

    auto borrowed = assets_.Resolve<T>(access_, handle);
    if (!borrowed) {
        const ErrorCode code = borrowed.Error();
        const bool broken = code == ErrorCode::Destroyed || code == ErrorCode::StaleHandle ||
                            code == ErrorCode::TypeMismatch;
        return broken ? Add(Kind::Unreadable) : Result<void>::Failure(code);
    }

    auto data = borrowed.Value().Get();
    if (!data) {
        return Result<void>::Failure(data.Error());
    }

    const T& value = *data.Value();
    return fn(value);
}

Result<void> AbilityEffectReader::Read(ObjectHandle effect, AbilityEffectTemplate& out,
                                       Array<ObjectHandle>& overflow) noexcept {
    auto borrowed = assets_.Resolve<AbilityEffect>(access_, effect);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    auto data = borrowed.Value().Get();
    return data ? ReadValues(*data.Value(), effect, out, overflow)
                : Result<void>::Failure(data.Error());
}

Result<void> AbilityEffectReader::ReadValues(const AbilityEffect& effect, ObjectHandle self,
                                             AbilityEffectTemplate& out,
                                             Array<ObjectHandle>& overflow) noexcept {
    out.asset = effect.Id();
    if (auto read = ReadDuration(effect, out); !read) {
        return read;
    }

    if (auto read = ReadPeriod(effect, out); !read) {
        return read;
    }

    if (auto read = ReadStacking(effect, self, out, overflow); !read) {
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
    } else {
        EffectMagnitudeTemplate& duration = out.duration.Emplace();
        if (auto read = ReadMagnitude(effect.duration.Handle(), out.captures, duration); !read) {
            return read;
        }

        if (auto checked = CheckConstantDuration(duration); !checked) {
            return checked;
        }
    }

    if (effect.maxDuration.Handle().IsNull()) {
        return Result<void>::Success();
    }

    MoveTo(Part::MaxDuration);
    EffectMagnitudeTemplate& limit = out.maxDuration.Emplace();
    if (auto read = ReadMagnitude(effect.maxDuration.Handle(), out.captures, limit); !read) {
        return read;
    }

    return CheckConstantDuration(limit);
}

Result<void>
AbilityEffectReader::CheckConstantDuration(const EffectMagnitudeTemplate& duration) noexcept {
    const auto* const leveled = duration.TryGet<LeveledMagnitudeTemplate>();
    const bool tooShort = leveled != nullptr && leveled->magnitude.IsConstant() &&
                          leveled->magnitude.value < AbilityMinimumSeconds;
    return tooShort ? Add(Kind::TooShort) : Result<void>::Success();
}

Result<void> AbilityEffectReader::ReadPeriod(const AbilityEffect& effect,
                                             AbilityEffectTemplate& out) noexcept {
    MoveTo(Part::Period);
    if (auto read = ReadLeveled(effect.period, out.period); !read) {
        return read;
    }

    out.executeOnApply = effect.executeOnApply;
    out.periodInhibition = effect.periodInhibition;
    if (!out.HasPeriod()) {
        return Result<void>::Success();
    }

    if (out.IsInstant()) {
        return Add(Kind::InstantPeriod);
    }

    const bool tooShort = out.period.IsConstant() && out.period.value < AbilityMinimumSeconds;
    return tooShort ? Add(Kind::TooShort) : Result<void>::Success();
}

Result<void> AbilityEffectReader::ReadStacking(const AbilityEffect& effect, ObjectHandle self,
                                               AbilityEffectTemplate& out,
                                               Array<ObjectHandle>& overflow) noexcept {
    out.stacking = effect.stacking;
    out.stackLimit = effect.stackLimit;
    out.stackDuration = effect.stackDuration;
    out.stackPeriod = effect.stackPeriod;
    out.stackExpiration = effect.stackExpiration;
    out.scaleByStacks = effect.scaleByStacks;
    out.denyOverflow = effect.denyOverflow;
    out.clearOnOverflow = effect.clearOnOverflow;

    MoveTo(Part::Effect);
    if (effect.stacking != EffectStacking::None && out.IsInstant()) {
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
    const bool limited = effect.stacking != EffectStacking::None && effect.stackLimit != 0;
    if (!effects.IsEmpty() && !limited) {
        if (auto added = Add(Kind::OverflowWithoutLimit); !added) {
            return added;
        }
    }

    for (usize item = 0; item < effects.Size(); ++item) {
        MoveTo(Part::OverflowEffect, item);
        const ObjectHandle next = effects[item];
        if (next == self) {
            if (auto added = Add(Kind::OverflowIntoItself); !added) {
                return added;
            }

            continue;
        }

        if (auto read = ReadPart<AbilityEffect>(
                next, [&](const AbilityEffect&) noexcept { return overflow.TryPushBack(next); });
            !read) {
            return read;
        }
    }

    return Result<void>::Success();
}

Result<void> AbilityEffectReader::ReadModifier(ObjectHandle handle,
                                               AbilityEffectTemplate& out) noexcept {
    return ReadPart<EffectModifier>(handle, [&](const EffectModifier& source) noexcept {
        EffectModifierTemplate modifier(dictionary_, allocator_);
        modifier.op = source.op;
        modifier.channel = source.channel;
        if (source.channel >= detail::AttributeAggregate::ChannelCount) {
            if (auto added = Add(Kind::InvalidChannel); !added) {
                return added;
            }
        }

        if (auto read = ReadAttribute(source.attribute, modifier.attribute); !read) {
            return read;
        }

        const ObjectHandle magnitude = source.magnitude.Handle();
        if (auto read = magnitude.IsNull()
                            ? Add(Kind::MissingMagnitude)
                            : ReadMagnitude(magnitude, out.captures, modifier.magnitude);
            !read) {
            return read;
        }

        if (auto read = ReadRequirements(source.sourceTags, modifier.sourceTags); !read) {
            return read;
        }

        if (auto read = ReadRequirements(source.targetTags, modifier.targetTags); !read) {
            return read;
        }

        return out.modifiers.TryPushBack(Move(modifier));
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

        if (!source.magnitude.IsNull()) {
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

Result<void> AbilityEffectReader::ReadMagnitude(ObjectHandle handle,
                                                Array<AttributeCapture>& captures,
                                                EffectMagnitudeTemplate& out) noexcept {
    // 종류를 먼저 본다. 틀린 형식으로 빌리는 것과 읽을 수 없는 것을 가르지 않아도 된다.
    TypeId type{};
    if (auto read = ReadPart<EffectMagnitude>(handle,
                                              [&](const EffectMagnitude&) noexcept {
                                                  auto lease = assets_.AcquireType(access_, handle);
                                                  if (!lease) {
                                                      return Result<void>::Failure(lease.Error());
                                                  }

                                                  type = lease.Value().Id();
                                                  return Result<void>::Success();
                                              });
        !read || type == TypeId{}) {
        return read;
    }

    if (type == ObjectTypeIdOf<LeveledMagnitude>()) {
        return ReadPart<LeveledMagnitude>(handle, [&](const LeveledMagnitude& source) noexcept {
            return ReadLeveled(source.magnitude, out.Emplace<LeveledMagnitudeTemplate>().magnitude);
        });
    }

    if (type == ObjectTypeIdOf<AttributeMagnitude>()) {
        return ReadPart<AttributeMagnitude>(handle, [&](const AttributeMagnitude& source) noexcept {
            return ReadAttributeMagnitude(source, captures, out);
        });
    }

    if (type == ObjectTypeIdOf<CallerMagnitude>()) {
        return ReadPart<CallerMagnitude>(handle, [&](const CallerMagnitude& source) noexcept {
            return ReadCallerMagnitude(source, out);
        });
    }

    // 이 모듈이 모르는 종류다.
    return Add(Kind::Unreadable);
}

Result<void> AbilityEffectReader::ReadAttributeMagnitude(const AttributeMagnitude& source,
                                                         Array<AttributeCapture>& captures,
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

    usize index = 0;
    while (index < captures.Size() && !(captures[index] == capture)) {
        ++index;
    }

    if (index == captures.Size()) {
        if (auto added = captures.TryPushBack(capture); !added) {
            return added;
        }
    }

    magnitude.capture = static_cast<uint32>(index);
    if (const ObjectHandle table = source.curve.table.Handle(); !table.IsNull()) {
        if (auto read = ReadCurve(table, source.curve.row, magnitude.curve); !read) {
            return read;
        }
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

    const ObjectHandle table = source.table.Handle();
    return table.IsNull() ? Result<void>::Success() : ReadCurve(table, source.row, out.curve);
}

Result<void> AbilityEffectReader::ReadCurve(ObjectHandle table, Name row,
                                            SharedPtr<const CurveRowTemplate>& out) noexcept {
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

    // 모르는 묶음과 모르는 수치를 가른다. 둘 다 NotFound라 묶음부터 본다.
    if (auto set = source.set.Resolve(assets_.Types()); !set) {
        const ErrorCode code = set.Error();
        const bool unknown = code == ErrorCode::NotFound || code == ErrorCode::InvalidArgument;
        return unknown ? Add(Kind::UnknownAttributeSet) : Result<void>::Failure(code);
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
    if (!unknown) {
        return unknown.Error() == ErrorCode::InvalidArgument
                   ? Add(Kind::MalformedTagQuery)
                   : Result<void>::Failure(unknown.Error());
    }

    return unknown.Value() == 0 ? Result<void>::Success() : Add(Kind::UnknownTag);
}

Result<void> AbilityEffectReader::CheckFinite(float value) noexcept {
    return math::IsFinite(value) ? Result<void>::Success() : Add(Kind::NotFinite);
}

} // namespace rocks
