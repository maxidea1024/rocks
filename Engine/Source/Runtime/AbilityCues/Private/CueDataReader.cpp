#include "AbilityCueReader.h"

#include <AbilityCues/CueDataReader.h>

namespace rocks {

Allocator& CueDataReader::GetAllocator() const noexcept {
    return reader_.allocator_;
}

const tags::TagDictionary& CueDataReader::Dictionary() const noexcept {
    return reader_.dictionary_;
}

ObjectRegistry& CueDataReader::Assets() const noexcept {
    return reader_.assets_;
}

const ObjectAccessContext& CueDataReader::Access() const noexcept {
    return reader_.access_;
}

Result<void> CueDataReader::Reject(const char* problem) const noexcept {
    return reader_.Add(AbilityCueIssue::Kind::ElementRejected, problem);
}

} // namespace rocks
