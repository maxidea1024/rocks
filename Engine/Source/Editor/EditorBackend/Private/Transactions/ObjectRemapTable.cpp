#include <EditorBackend/Transactions/ObjectRemapTable.h>

#include <Core/Algorithms.h>

namespace rocks::editor {

namespace {

bool RemapPairFromLess(const ObjectReplacement& left, const ObjectReplacement& right) noexcept {
    return ObjectHandleLess(left.from, right.from);
}

// from으로 정렬한 pairs에서 handle 자리다(없으면 크기).
usize FindRemapPair(Span<const ObjectReplacement> pairs, ObjectHandle handle) noexcept {
    usize low = 0;
    usize high = pairs.Size();
    while (low < high) {
        const usize middle = low + (high - low) / 2;
        if (ObjectHandleLess(pairs[middle].from, handle)) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }

    return low < pairs.Size() && pairs[low].from == handle ? low : pairs.Size();
}

// 정렬한 handles에 handle이 있는지다.
bool ContainsSortedHandle(Span<const ObjectHandle> handles, ObjectHandle handle) noexcept {
    usize low = 0;
    usize high = handles.Size();
    while (low < high) {
        const usize middle = low + (high - low) / 2;
        if (ObjectHandleLess(handles[middle], handle)) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }

    return low < handles.Size() && handles[low] == handle;
}

} // namespace

ObjectRemapTable::ObjectRemapTable(Allocator& allocator) noexcept
    : pairs_(allocator), ended_(allocator), revised_(allocator) {
}

Result<void> ObjectRemapTable::Build(const ObjectRemapInput& input) noexcept {
    // 지역 표로 만들고 검사한 뒤 맞바꾼다(실패하면 앞 표 그대로다).
    Allocator& allocator = pairs_.GetAllocator();
    Array<ObjectReplacement> pairs(allocator);
    Array<ObjectHandle> tos(allocator);
    Array<ObjectHandle> ended(allocator);
    Array<TypeId> revised(allocator);
    if (auto copied = pairs.TryAppend(input.pairs); !copied) {
        return copied;
    }

    if (auto reserved = tos.TryReserve(input.pairs.Size()); !reserved) {
        return reserved;
    }

    if (auto copied = ended.TryAppend(input.ended); !copied) {
        return copied;
    }

    if (auto copied = revised.TryAppend(input.revisedTypes); !copied) {
        return copied;
    }

    algo::Sort(pairs.View(), &RemapPairFromLess);
    algo::Sort(ended.View(), &ObjectHandleLess);
    for (usize index = 0; index < pairs.Size(); ++index) {
        const ObjectReplacement& pair = pairs[index];
        if (pair.from.IsNull() || pair.to.IsNull() ||
            (index > 0 && pairs[index - 1].from == pair.from)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        (void)tos.TryPushBack(pair.to); // 확보했다
    }

    algo::Sort(tos.View(), &ObjectHandleLess);
    for (usize index = 0; index < tos.Size(); ++index) {
        if ((index > 0 && tos[index - 1] == tos[index]) ||
            FindRemapPair(pairs.View(), tos[index]) != pairs.Size()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    for (const ObjectHandle handle : ended) {
        if (handle.IsNull() || FindRemapPair(pairs.View(), handle) != pairs.Size()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    pairs_ = Move(pairs);
    ended_ = Move(ended);
    revised_ = Move(revised);
    return Result<void>::Success();
}

ObjectHandle ObjectRemapTable::Fresh(ObjectHandle old) const noexcept {
    const usize at = FindRemapPair(pairs_.View(), old);
    return at == pairs_.Size() ? ObjectHandle{} : pairs_[at].to;
}

bool ObjectRemapTable::IsEnded(ObjectHandle handle) const noexcept {
    return ContainsSortedHandle(ended_.View(), handle);
}

ObjectHandle ObjectRemapTable::Map(ObjectHandle handle) const noexcept {
    if (handle.IsNull()) {
        return handle;
    }

    const ObjectHandle fresh = Fresh(handle);
    if (!fresh.IsNull()) {
        return fresh;
    }

    return IsEnded(handle) ? ObjectHandle{} : handle;
}

bool ObjectRemapTable::IsRevised(TypeId type) const noexcept {
    for (const TypeId each : revised_) {
        if (each == type) {
            return true;
        }
    }

    return false;
}

} // namespace rocks::editor
