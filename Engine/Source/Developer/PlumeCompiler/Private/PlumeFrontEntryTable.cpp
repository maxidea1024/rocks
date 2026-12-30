#include "PlumeFrontEntryTable.h"

namespace rocks::plume_compiler_detail {

FrontEntryTable::FrontEntryTable(Allocator& allocator) noexcept
    : variables_(allocator), ranges_(allocator), paths_(allocator), bytes_(allocator) {
}

bool FrontEntryTable::PathsEqual(Span<const Guid> left, Span<const Guid> right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize index = 0; index < left.Size(); ++index) {
        if (!(left[index] == right[index])) {
            return false;
        }
    }

    return true;
}

int32 FrontEntryTable::Find(Name name) const noexcept {
    for (usize index = 0; index < variables_.Size(); ++index) {
        if (variables_[index].name == name) {
            return static_cast<int32>(index);
        }
    }

    return -1;
}

bool FrontEntryTable::Add(const FrontEntryVariable& variable) noexcept {
    return static_cast<bool>(variables_.TryPushBack(variable));
}

bool FrontEntryTable::AppendPath(Span<const Guid> path, uint32& offset) noexcept {
    if (hasLastPath_ && PathsEqual(Path(lastPathOffset_, lastPathCount_), path)) {
        offset = lastPathOffset_;
        return true;
    }

    offset = static_cast<uint32>(paths_.Size());
    if (!paths_.TryAppend(path)) {
        return false;
    }

    lastPathOffset_ = offset;
    lastPathCount_ = static_cast<uint32>(path.Size());
    hasLastPath_ = true;
    return true;
}

Span<const Guid> FrontEntryTable::Path(uint32 offset, uint32 count) const noexcept {
    return paths_.View().Slice(offset, count);
}

bool FrontEntryTable::AppendStored(Span<const uint8> bytes, uint32& offset) noexcept {
    offset = static_cast<uint32>(bytes_.Size());
    return static_cast<bool>(bytes_.TryAppend(bytes));
}

Span<const uint8> FrontEntryTable::Stored(const FrontEntryVariable& variable) const noexcept {
    if (!variable.hasStored) {
        return Span<const uint8>();
    }

    return bytes_.View().Slice(variable.storedOffset, variable.storedSize);
}

bool FrontEntryTable::AddRange(const FrontEntryRange& range, usize& index) noexcept {
    index = ranges_.Size();
    return static_cast<bool>(ranges_.TryPushBack(range));
}

int32 FrontEntryTable::FindRange(Span<const Guid> path) const noexcept {
    for (usize index = 0; index < ranges_.Size(); ++index) {
        const FrontEntryRange& range = ranges_[index];
        if (PathsEqual(Path(range.pathOffset, range.pathCount), path)) {
            return static_cast<int32>(index);
        }
    }

    return -1;
}

bool FrontEntryTable::CopyFrom(const FrontEntryTable& other) noexcept {
    variables_.Clear();
    ranges_.Clear();
    paths_.Clear();
    bytes_.Clear();
    lastPathOffset_ = other.lastPathOffset_;
    lastPathCount_ = other.lastPathCount_;
    hasLastPath_ = other.hasLastPath_;
    complete_ = other.complete_;
    return variables_.TryAppend(other.variables_.View()) &&
           ranges_.TryAppend(other.ranges_.View()) && paths_.TryAppend(other.paths_.View()) &&
           bytes_.TryAppend(other.bytes_.View());
}

} // namespace rocks::plume_compiler_detail
