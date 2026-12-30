#include "PlumeFrontGatheredTable.h"

namespace rocks::plume_compiler_detail {

FrontGatheredTable::FrontGatheredTable(Allocator& allocator) noexcept
    : reads_(allocator), bytes_(allocator) {
}

const FrontGatheredRead* FrontGatheredTable::Find(Name name) const noexcept {
    for (const FrontGatheredRead& read : reads_) {
        if (read.name == name) {
            return &read;
        }
    }

    return nullptr;
}

Span<const uint8> FrontGatheredTable::DefaultBytes(const FrontGatheredRead& read) const noexcept {
    if (!read.hasDefault) {
        return Span<const uint8>();
    }

    return Span<const uint8>(bytes_.Data() + read.defaultOffset, read.defaultSize);
}

bool FrontGatheredTable::Note(FrontGatheredRead read, Span<const uint8> defaultBytes) noexcept {
    if (Find(read.name) != nullptr) {
        return true;
    }

    read.hasDefault = !defaultBytes.IsEmpty();
    read.defaultOffset = static_cast<uint32>(bytes_.Size());
    read.defaultSize = static_cast<uint32>(defaultBytes.Size());
    if (read.hasDefault && !bytes_.TryAppend(defaultBytes)) {
        return false;
    }

    return static_cast<bool>(reads_.TryPushBack(read));
}

bool FrontGatheredTable::CopyFrom(const FrontGatheredTable& other) noexcept {
    reads_.Clear();
    bytes_.Clear();
    return reads_.TryAppend(other.reads_.View()) && bytes_.TryAppend(other.bytes_.View());
}

} // namespace rocks::plume_compiler_detail
