#include <EditorBackend/Transactions/ObjectRemapTable.h>

#include <Core/Algorithms.h>

namespace rocks::editor {

namespace {

bool RemapPairFromLess(const ObjectReplacement& left, const ObjectReplacement& right) noexcept {
    return ObjectHandleLess(left.from, right.from);
}

// pair의 from과 handle을 비교한다(algo::LowerBound 키 비교).
bool RemapPairFromBefore(const ObjectReplacement& pair, const ObjectHandle& handle) noexcept {
    return ObjectHandleLess(pair.from, handle);
}

// from으로 정렬한 pairs에서 handle 자리다(없으면 크기).
usize FindRemapPair(Span<const ObjectReplacement> pairs, ObjectHandle handle) noexcept {
    const usize at = algo::LowerBound(pairs, handle, &RemapPairFromBefore);
    return at < pairs.Size() && pairs[at].from == handle ? at : pairs.Size();
}

// 정렬한 handles에 handle이 있는지다.
bool ContainsSortedHandle(Span<const ObjectHandle> handles, ObjectHandle handle) noexcept {
    return algo::BinarySearch(handles, handle, &ObjectHandleLess) != algo::NotFound;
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

    // ended는 from에도 to에도 없어야 한다(to가 ended면 옛 객체가 끝난 객체로 바뀐다).
    for (const ObjectHandle handle : ended) {
        if (handle.IsNull() || FindRemapPair(pairs.View(), handle) != pairs.Size() ||
            ContainsSortedHandle(tos.View(), handle)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    pairs_ = Move(pairs);
    ended_ = Move(ended);
    revised_ = Move(revised);
    return Result<void>::Success();
}

Result<usize> ObjectRemapTable::AddEnded(Span<const ObjectHandle> handles) noexcept {
    Array<ObjectHandle> added(ended_.GetAllocator());
    if (auto reserved = added.TryReserve(handles.Size()); !reserved) {
        return Result<usize>::Failure(reserved.Error());
    }

    const auto isTarget = [this](ObjectHandle handle) noexcept {
        for (const ObjectReplacement& pair : pairs_) {
            if (pair.to == handle) {
                return true;
            }
        }

        return false;
    };
    for (const ObjectHandle handle : handles) {
        if (!handle.IsNull() && !IsEnded(handle) && Fresh(handle).IsNull() && !isTarget(handle)) {
            (void)added.TryPushBack(handle); // 확보했다
        }
    }

    // 여러 기록이 같은 객체를 쥘 수 있다.
    algo::Sort(added.View(), &ObjectHandleLess);
    usize count = 0;
    for (usize index = 0; index < added.Size(); ++index) {
        if (index == 0 || added[index] != added[count - 1]) {
            added[count++] = added[index];
        }
    }

    if (auto appended = ended_.TryAppend(added.View().Slice(0, count)); !appended) {
        return Result<usize>::Failure(appended.Error());
    }

    algo::Sort(ended_.View(), &ObjectHandleLess);
    return Result<usize>::Success(count);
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
