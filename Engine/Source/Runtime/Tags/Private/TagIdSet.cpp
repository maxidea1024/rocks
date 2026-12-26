#include <Tags/TagIdSet.h>

#include <Core/Algorithms.h>
#include <Core/Move.h>
#include <Platform/Fatal.h>

namespace rocks::tags {

namespace {

bool ContainsTagIdSorted(Span<const TagId> values, TagId tag) noexcept {
    const usize at = algo::LowerBound(values, tag);
    return at < values.Size() && values[at] == tag;
}

} // namespace

TagIdSet::TagIdSet(const TagDictionary& dictionary, Allocator& allocator) noexcept
    : dictionary_(&dictionary), explicit_(allocator), closure_(allocator) {
}

void TagIdSet::CheckTag(TagId tag) const noexcept {
    if (!dictionary_->Contains(tag)) {
        platform::Fatal("TagIdSet: the tag id is not a tag of the set's dictionary");
    }
}

void TagIdSet::CheckSameDictionary(const TagIdSet& other) const noexcept {
    if (other.dictionary_ != dictionary_) {
        platform::Fatal("TagIdSet: the two sets use different tag dictionaries");
    }
}

Result<bool> TagIdSet::TryAdd(TagId tag) noexcept {
    using Out = Result<bool>;
    CheckTag(tag);
    const usize at = algo::LowerBound(explicit_.View(), tag);
    if (at < explicit_.Size() && explicit_[at] == tag) {
        return Out::Success(false);
    }

    // 닫힘은 부모에 대해 닫혀 있으므로 처음 만나는 들어 있는 조상에서 멈춘다.
    usize missing = 0;
    for (TagId current = tag; current.IsValid(); current = dictionary_->Parent(current)) {
        if (ContainsTagIdSorted(closure_.View(), current)) {
            break;
        }

        ++missing;
    }

    if (auto reserved = explicit_.TryReserve(explicit_.Size() + 1); !reserved) {
        return Out::Failure(reserved.Error());
    }

    if (auto reserved = closure_.TryReserve(closure_.Size() + missing); !reserved) {
        return Out::Failure(reserved.Error());
    }

    if (!explicit_.TryInsert(tag, at)) {
        platform::Fatal("TagIdSet: insert failed after reserve");
    }

    TagId current = tag;
    for (usize index = 0; index < missing; ++index) {
        const usize position = algo::LowerBound(closure_.View(), current);
        if (!closure_.TryInsert(current, position)) {
            platform::Fatal("TagIdSet: insert failed after reserve");
        }

        current = dictionary_->Parent(current);
    }

    return Out::Success(true);
}

Result<void> TagIdSet::TryCopyFrom(const TagIdSet& other) noexcept {
    CheckSameDictionary(other);
    Array<TagId> newExplicit(explicit_.GetAllocator());
    if (auto copied = newExplicit.TryAppend(other.explicit_.View()); !copied) {
        return copied;
    }

    Array<TagId> newClosure(closure_.GetAllocator());
    if (auto copied = newClosure.TryAppend(other.closure_.View()); !copied) {
        return copied;
    }

    explicit_ = Move(newExplicit);
    closure_ = Move(newClosure);
    return Result<void>::Success();
}

bool TagIdSet::Remove(TagId tag) noexcept {
    CheckTag(tag);
    const usize at = algo::LowerBound(explicit_.View(), tag);
    if (at >= explicit_.Size() || !(explicit_[at] == tag)) {
        return false;
    }

    if (!explicit_.TryRemoveAt(at)) {
        platform::Fatal("TagIdSet: removing an existing element failed");
    }

    // 닫힘 원소는 남은 명시 태그 중 하나가 그 원소이거나 하위일 때만 남는다. 하위 태그는 번호가
    // 바로 뒤에 이어지므로 원소 이상의 첫 명시 태그만 보면 된다.
    usize write = 0;
    for (usize read = 0; read < closure_.Size(); ++read) {
        const TagId candidate = closure_[read];
        const usize first = algo::LowerBound(explicit_.View(), candidate);
        if (first < explicit_.Size() && dictionary_->Matches(explicit_[first], candidate)) {
            closure_[write] = candidate;
            ++write;
        }
    }

    if (write < closure_.Size() && !closure_.TryRemoveAt(write, closure_.Size() - write)) {
        platform::Fatal("TagIdSet: shrinking the closure failed");
    }

    return true;
}

void TagIdSet::Clear() noexcept {
    explicit_.Clear();
    closure_.Clear();
}

bool TagIdSet::Has(TagId tag) const noexcept {
    if (!tag.IsValid()) {
        return false;
    }

    CheckTag(tag);
    return ContainsTagIdSorted(closure_.View(), tag);
}

bool TagIdSet::HasExact(TagId tag) const noexcept {
    if (!tag.IsValid()) {
        return false;
    }

    CheckTag(tag);
    return ContainsTagIdSorted(explicit_.View(), tag);
}

bool TagIdSet::HasAny(const TagIdSet& other) const noexcept {
    CheckSameDictionary(other);
    for (const TagId tag : other.explicit_) {
        if (ContainsTagIdSorted(closure_.View(), tag)) {
            return true;
        }
    }

    return false;
}

bool TagIdSet::HasAll(const TagIdSet& other) const noexcept {
    CheckSameDictionary(other);
    for (const TagId tag : other.explicit_) {
        if (!ContainsTagIdSorted(closure_.View(), tag)) {
            return false;
        }
    }

    return true;
}

bool TagIdSet::HasAnyExact(const TagIdSet& other) const noexcept {
    CheckSameDictionary(other);
    for (const TagId tag : other.explicit_) {
        if (ContainsTagIdSorted(explicit_.View(), tag)) {
            return true;
        }
    }

    return false;
}

bool TagIdSet::HasAllExact(const TagIdSet& other) const noexcept {
    CheckSameDictionary(other);
    for (const TagId tag : other.explicit_) {
        if (!ContainsTagIdSorted(explicit_.View(), tag)) {
            return false;
        }
    }

    return true;
}

} // namespace rocks::tags
