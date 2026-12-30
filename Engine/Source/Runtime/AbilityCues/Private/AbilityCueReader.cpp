#include "AbilityCueReader.h"

#include <AbilityCues/AbilityCue.generated.h>
#include <AbilityCues/AbilityCue.h>
#include <AbilityCues/AbilityCueActor.generated.h>
#include <AbilityCues/AbilityCueActor.h>
#include <AbilityCues/CueActorSettings.h>
#include <AbilityCues/CueDataReader.h>
#include <AbilityCues/CueElement.generated.h>
#include <AbilityCues/CueElement.h>
#include <Collision/BodyMaterial.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Object/ObjectRegistry.h>
#include <Tags/TagDictionary.h>
#include <Tags/TagIdSet.h>
#include <Tags/TagValues.h>

namespace rocks {

Result<void> AbilityCueReader::Add(Kind kind, const char* problem) noexcept {
    return issues_.TryPushBack(AbilityCueIssue{kind, list_, element_, problem});
}

Result<void> AbilityCueReader::Read(ObjectHandle cue, AbilityCueTemplate& out) noexcept {
    auto borrowed = assets_.Resolve<AbilityCue>(access_, cue);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    auto data = borrowed.Value().Get();
    if (!data) {
        return Result<void>::Failure(data.Error());
    }

    const AbilityCue& source = *data.Value();
    out.asset = source.Id();
    out.callParent = source.callParent;
    out.tag = tags::Resolve(dictionary_, source.tag);
    if (!out.tag.IsValid()) {
        if (auto added = Add(source.tag == tags::Tag{} ? Kind::MissingTag : Kind::UnknownTag);
            !added) {
            return added;
        }
    }

    if (auto read = ReadCondition(source.condition, out.condition); !read) {
        return read;
    }

    if (auto read = ReadPlacement(source.placement, out.placement); !read) {
        return read;
    }

    if (auto read = ReadActor(source.actor, out.actor); !read) {
        return read;
    }

    // AbilityCueList 순서다.
    const ObjectRefArray<CueElement>* lists[AbilityCueListCount] = {
        &source.started, &source.loop, &source.executed, &source.removed};
    for (usize index = 0; index < AbilityCueListCount; ++index) {
        if (auto read =
                ReadList(static_cast<AbilityCueList>(index), *lists[index], out.lists[index]);
            !read) {
            return read;
        }
    }

    return Result<void>::Success();
}

Result<void> AbilityCueReader::ReadActor(const CueActorSettings& source,
                                         CueActorSettings& out) noexcept {
    out = source;
    if (source.type.IsNull()) {
        return Result<void>::Success();
    }

    const auto type =
        assets_.Types().AcquireDerivedClass(source.type.Id(), TypeIdOf<AbilityCueActor>());
    Result<void> read = Result<void>::Success();
    if (!type) {
        switch (type.Error()) {
        case ErrorCode::NotFound:
            read = Add(Kind::UnknownActorClass);
            break;
        case ErrorCode::InvalidArgument:
            read = Add(Kind::NotACueActor);
            break;
        default:
            return Result<void>::Failure(type.Error());
        }
    } else if (HasFlag(type.Value().Schema().flags, TypeFlags::Abstract)) {
        read = Add(Kind::AbstractActorClass);
    }

    // NaN도 거른다.
    const auto isTime = [](float milliseconds) noexcept {
        return milliseconds >= 0.0f && milliseconds <= CueActorSettings::MaxTimeMs;
    };
    if (read && (!isTime(source.finishDelayMs) || !isTime(source.executedLifeMs))) {
        read = Add(Kind::BadActorTime);
    }

    if (read && source.preallocated > CueActorSettings::MaxPreallocated) {
        read = Add(Kind::TooManyPreallocated);
    }

    return read;
}

Result<void> AbilityCueReader::ReadList(AbilityCueList list,
                                        const ObjectRefArray<CueElement>& source,
                                        Array<CueElementTemplate>& out) noexcept {
    list_ = list;
    element_ = 0;
    for (const ObjectHandle element : source.View()) {
        CueElementTemplate read;
        if (auto done = ReadElement(element, read); !done) {
            return done;
        }

        if (auto added = out.TryPushBack(Move(read)); !added) {
            return added;
        }

        ++element_;
    }

    return Result<void>::Success();
}

Result<void> AbilityCueReader::ReadElement(ObjectHandle element, CueElementTemplate& out) noexcept {
    if (element.IsNull()) {
        return Add(Kind::UnreadableElement);
    }

    auto borrowed = assets_.Resolve<CueElement>(access_, element);
    if (!borrowed) {
        const ErrorCode error = borrowed.Error();
        const bool broken = error == ErrorCode::Destroyed || error == ErrorCode::StaleHandle ||
                            error == ErrorCode::TypeMismatch;
        return broken ? Add(Kind::UnreadableElement) : Result<void>::Failure(error);
    }

    auto data = borrowed.Value().Get();
    if (!data) {
        return Result<void>::Failure(data.Error());
    }

    const CueElement& source = *data.Value();
    if (source.overrideCondition) {
        CueConditionTemplate& condition = out.condition.Emplace(dictionary_, allocator_);
        if (auto read = ReadCondition(source.condition, condition); !read) {
            return read;
        }
    }

    if (source.overridePlacement) {
        CuePlacementTemplate& placement = out.placement.Emplace(allocator_);
        if (auto read = ReadPlacement(source.placement, placement); !read) {
            return read;
        }
    }

    const usize before = issues_.Size();
    CueDataReader reader(*this, list_.Value() == AbilityCueList::Loop);
    auto made = source.CreateRuntimeElement(reader);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    out.runtime = Move(made.Value());
    return out.runtime || issues_.Size() != before
               ? Result<void>::Success()
               : Add(Kind::ElementRejected, "the element made nothing to play");
}

Result<void> AbilityCueReader::ReadCondition(const CueCondition& source,
                                             CueConditionTemplate& out) noexcept {
    out.viewer = source.viewer;
    out.viewerSource = source.viewerSource;
    out.chance = source.chance;
    // NaN도 거른다.
    if (!(source.chance >= 0.0f && source.chance <= 1.0f)) {
        if (auto added = Add(Kind::BadChance); !added) {
            return added;
        }
    }

    if (auto read = ReadSurfaces(source.allowedSurfaces, out.allowedSurfaces); !read) {
        return read;
    }

    if (auto read = ReadSurfaces(source.rejectedSurfaces, out.rejectedSurfaces); !read) {
        return read;
    }

    auto unknown = out.targetTags.Read(source.targetTags);
    if (!unknown) {
        return unknown.Error() == ErrorCode::InvalidArgument
                   ? Add(Kind::MalformedTagQuery)
                   : Result<void>::Failure(unknown.Error());
    }

    return unknown.Value() == 0 ? Result<void>::Success() : Add(Kind::UnknownConditionTag);
}

Result<void> AbilityCueReader::ReadSurfaces(const Array<uint8>& source, uint64& out) noexcept {
    for (const uint8 surface : source) {
        if (surface > MaxPhysicalSurface) {
            return Add(Kind::BadSurface);
        }

        out |= uint64{1} << surface;
    }

    return Result<void>::Success();
}

Result<void> AbilityCueReader::ReadPlacement(const CuePlacement& source,
                                             CuePlacementTemplate& out) noexcept {
    out.attach = source.attach;
    if (!source.socket.IsNone()) {
        NamePool* names = assets_.Names();
        if (names == nullptr) {
            return Result<void>::Failure(ErrorCode::Unsupported);
        }

        auto socket = names->Acquire(source.socket);
        if (!socket) {
            return Result<void>::Failure(socket.Error());
        }

        if (auto copied = out.socket.TryAssign(socket.Value().View()); !copied) {
            return copied;
        }
    }

    const bool finite = (!source.overrideRotation || source.rotation.IsFinite()) &&
                        (!source.overrideScale ||
                         (math::IsFinite(source.scale.x) && math::IsFinite(source.scale.y) &&
                          math::IsFinite(source.scale.z)));
    if (!finite) {
        return Add(Kind::BadPlacement);
    }

    if (source.overrideRotation) {
        out.rotation = source.rotation.ToQuaternion();
    }

    if (source.overrideScale) {
        out.scale = source.scale;
    }

    return Result<void>::Success();
}

} // namespace rocks
