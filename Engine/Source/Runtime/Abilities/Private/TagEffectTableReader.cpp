#include "TagEffectTableReader.h"

#include "AbilityEffectReader.h"

#include <Abilities/AbilityEffect.generated.h>
#include <Abilities/AbilityEffect.h>
#include <Abilities/TagEffectEntry.generated.h>
#include <Abilities/TagEffectEntry.h>
#include <Abilities/TagEffectTable.generated.h>
#include <Abilities/TagEffectTable.h>
#include <Core/Move.h>
#include <Object/ObjectRegistry.h>
#include <Tags/TagDictionary.h>
#include <Tags/TagValues.h>

namespace rocks {

namespace {

// 가리키는 객체가 없거나 다른 타입이라 데이터의 잘못으로 볼 오류인지다. 나머지는 읽기 자체의
// 실패다.
bool IsBrokenReference(ErrorCode error) noexcept {
    return error == ErrorCode::Destroyed || error == ErrorCode::StaleHandle ||
           error == ErrorCode::TypeMismatch;
}

} // namespace

Result<void> TagEffectTableReader::Add(Kind kind) noexcept {
    const TagEffectIssue issue{kind, entry_};
    for (usize index = firstIssue_; index < issues_.Size(); ++index) {
        if (issues_[index] == issue) {
            return Result<void>::Success();
        }
    }

    return issues_.TryPushBack(issue);
}

Result<void> TagEffectTableReader::Read(ObjectHandle table,
                                        Array<TagEffectTemplate>& out) noexcept {
    auto borrowed = assets_.Resolve<TagEffectTable>(access_, table);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    auto data = borrowed.Value().Get();
    if (!data) {
        return Result<void>::Failure(data.Error());
    }

    asset_ = data.Value()->Id();
    const Span<const ObjectHandle> entries = data.Value()->entries.View();
    for (usize index = 0; index < entries.Size(); ++index) {
        entry_ = static_cast<uint32>(index);
        firstIssue_ = issues_.Size();
        if (entries[index].IsNull()) {
            if (auto added = Add(Kind::UnreadableEntry); !added) {
                return added;
            }

            continue;
        }

        auto entry = assets_.Resolve<TagEffectEntry>(access_, entries[index]);
        if (!entry) {
            if (!IsBrokenReference(entry.Error())) {
                return Result<void>::Failure(entry.Error());
            }

            if (auto added = Add(Kind::UnreadableEntry); !added) {
                return added;
            }

            continue;
        }

        auto source = entry.Value().Get();
        if (!source) {
            return Result<void>::Failure(source.Error());
        }

        TagEffectTemplate read(allocator_);
        if (auto done = ReadEntry(*source.Value(), read); !done) {
            return done;
        }

        if (auto added = out.TryPushBack(Move(read)); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> TagEffectTableReader::ReadEntry(const TagEffectEntry& source,
                                             TagEffectTemplate& out) noexcept {
    if (source.tag == tags::Tag{} && source.opposingTag == tags::Tag{}) {
        if (auto added = Add(Kind::MissingTag); !added) {
            return added;
        }
    } else if (source.effects.View().IsEmpty() && source.opposingEffects.View().IsEmpty()) {
        if (auto added = Add(Kind::MissingEffect); !added) {
            return added;
        }
    }

    if (auto read = ReadSide(source.tag, source.countLimit, source.effects, out.positive); !read) {
        return read;
    }

    if (auto read = ReadSide(source.opposingTag, source.opposingCountLimit, source.opposingEffects,
                             out.opposing);
        !read) {
        return read;
    }

    const tags::TagId tag = out.positive.tag;
    const tags::TagId opposing = out.opposing.tag;
    if (dictionary_.Matches(tag, opposing) || dictionary_.Matches(opposing, tag)) {
        if (auto added = Add(Kind::RelatedTags); !added) {
            return added;
        }
    }

    if (auto read = ReadEffects(source.effects, out, out.positive); !read) {
        return read;
    }

    return ReadEffects(source.opposingEffects, out, out.opposing);
}

Result<void> TagEffectTableReader::ReadSide(const tags::Tag& tag, uint32 countLimit,
                                            const ObjectRefArray<AbilityEffect>& effects,
                                            TagEffectTemplate::Side& out) noexcept {
    out.countLimit = countLimit == 0 ? TagEffectTemplate::Side::NoLimit : countLimit;
    if (tag == tags::Tag{}) {
        return effects.View().IsEmpty() ? Result<void>::Success() : Add(Kind::EffectWithoutTag);
    }

    out.tag = tags::Resolve(dictionary_, tag);
    return out.tag.IsValid() ? Result<void>::Success() : Add(Kind::UnknownTag);
}

Result<void> TagEffectTableReader::ReadEffects(const ObjectRefArray<AbilityEffect>& effects,
                                               const TagEffectTemplate& entry,
                                               TagEffectTemplate::Side& out) noexcept {
    for (const ObjectHandle effect : effects.View()) {
        if (auto read = ReadEffect(effect, entry, out); !read) {
            return read;
        }
    }

    return Result<void>::Success();
}

Result<void> TagEffectTableReader::ReadEffect(ObjectHandle effect, const TagEffectTemplate& entry,
                                              TagEffectTemplate::Side& out) noexcept {
    if (effect.IsNull()) {
        return Add(Kind::UnreadableEffect);
    }

    // 효과 자신의 잘못은 그 효과를 읽을 때 알린다. 여기서는 기간과 주는 태그만 본다.
    AbilityEffectTemplate data(dictionary_, allocator_);
    Array<AbilityEffectIssue> discarded(allocator_);
    AbilityEffectReader reader(assets_, access_, dictionary_, allocator_, discarded);
    if (auto read = reader.Read(effect, data); !read) {
        return IsBrokenReference(read.Error()) ? Add(Kind::UnreadableEffect)
                                               : Result<void>::Failure(read.Error());
    }

    if (data.asset == AssetId{}) {
        if (auto added = Add(Kind::NotMainAsset); !added) {
            return added;
        }
    }

    if (data.IsInstant()) {
        if (auto added = Add(Kind::InstantEffect); !added) {
            return added;
        }
    }

    const auto countsItself = [&](const tags::TagIdSet& granted) noexcept {
        for (const tags::TagId tag : granted.Tags()) {
            if (dictionary_.Matches(tag, entry.positive.tag) ||
                dictionary_.Matches(tag, entry.opposing.tag)) {
                return true;
            }
        }

        return false;
    };
    bool grants = countsItself(data.grantedTags);
    // 붙어 있는 동안의 연출 신호도 대상이 그 태그를 갖게 한다.
    for (const EffectCueTemplate& cue : data.cues) {
        grants = grants || countsItself(cue.tags);
    }

    if (grants) {
        if (auto added = Add(Kind::EffectGrantsItsTag); !added) {
            return added;
        }
    }

    const uint32 place = static_cast<uint32>(linked_.Size());
    if (auto added = linked_.TryPushBack(effect); !added) {
        return added;
    }

    return out.effects.TryPushBack(place);
}

} // namespace rocks
