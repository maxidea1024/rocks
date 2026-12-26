#include "AbilityEffectReader.h"

#include <Abilities/AttributeRef.h>
#include <Abilities/EffectDataReader.h>

namespace rocks {

EffectDataReader::EffectDataReader(AbilityEffectReader& reader, AbilityEffectTemplate& effect,
                                   Array<uint32>* captured) noexcept
    : reader_(reader), effect_(effect), captured_(captured), instant_(effect.IsInstant()) {
}

Allocator& EffectDataReader::GetAllocator() const noexcept {
    return reader_.allocator_;
}

const tags::TagDictionary& EffectDataReader::Dictionary() const noexcept {
    return reader_.dictionary_;
}

ObjectRegistry& EffectDataReader::Assets() const noexcept {
    return reader_.assets_;
}

const ObjectAccessContext& EffectDataReader::Access() const noexcept {
    return reader_.access_;
}

Result<void> EffectDataReader::ReadTags(const tags::TagSet& source,
                                        tags::TagIdSet& out) const noexcept {
    return reader_.ReadTags(source, out);
}

Result<void> EffectDataReader::ReadRequirements(const tags::TagRequirements& source,
                                                tags::ResolvedTagRequirements& out) const noexcept {
    return reader_.ReadRequirements(source, out);
}

Result<void> EffectDataReader::ReadLeveled(const LeveledValue& source,
                                           LeveledValueTemplate& out) const noexcept {
    return reader_.ReadLeveled(source, out);
}

Result<void> EffectDataReader::ReadAttribute(const AttributeRef& source,
                                             AttributeKey& out) const noexcept {
    return reader_.ReadAttribute(source, out);
}

Result<void> EffectDataReader::ReadQuery(const EffectQuery& source,
                                         AbilityEffectQuery& out) const noexcept {
    return reader_.ReadQuery(source, out);
}

Result<void> EffectDataReader::CheckFinite(float value) const noexcept {
    return reader_.CheckFinite(value);
}

Result<void> EffectDataReader::Capture(const AttributeRef& attribute, AttributeCaptureSide side,
                                       bool snapshot, EffectCaptureIndex& out) const noexcept {
    AttributeKey key{};
    if (auto read = ReadAttribute(attribute, key); !read || !key.IsValid()) {
        return read;
    }

    return Capture(key, side, snapshot, out);
}

Result<void> EffectDataReader::Capture(const AttributeKey& attribute, AttributeCaptureSide side,
                                       bool snapshot, EffectCaptureIndex& out) const noexcept {
    if (captured_ == nullptr) {
        return Reject("only a calculation can capture attributes");
    }

    if (!attribute.IsValid()) {
        return Reject("it captures an attribute that does not exist");
    }

    if (auto added = reader_.AddCapture({attribute, side, snapshot}, effect_, out.value); !added) {
        return added;
    }

    return captured_->Contains(out.value) ? Result<void>::Success()
                                          : captured_->TryPushBack(out.value);
}

Result<void> EffectDataReader::Reject(const char* problem) const noexcept {
    return reader_.AddRejected(problem);
}

} // namespace rocks
