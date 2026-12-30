#include "PolyteBoneSet.h"

namespace rocks::polyte_build {

void BoneSet::Add(uint16 bone) noexcept {
    uint32 at = 0;
    while (at < count_ && bones_[at] < bone) {
        ++at;
    }

    if (overflow_ || (at < count_ && bones_[at] == bone)) {
        return;
    }

    if (count_ == PolyteBoneSetSize) {
        overflow_ = true;
        return;
    }

    for (uint32 index = count_; index > at; --index) {
        bones_[index] = bones_[index - 1];
    }

    bones_[at] = bone;
    ++count_;
}

void BoneSet::Merge(const BoneSet& other) noexcept {
    overflow_ = overflow_ || other.overflow_;
    for (uint32 index = 0; index < other.count_; ++index) {
        Add(other.bones_[index]);
    }
}

} // namespace rocks::polyte_build
