#include "AbilityEffectReader.h"

#include <Abilities/EffectDataReader.h>

namespace rocks {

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

Result<void> EffectDataReader::Reject(const char* problem) const noexcept {
    return reader_.AddRejected(problem);
}

} // namespace rocks
