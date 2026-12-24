#pragma once

#include "AbilityWatchFlag.h"

#include <Abilities/AbilityWatchHandle.h>
#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Function.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>

namespace rocks::detail {

// 바뀜을 알릴 함수의 목록이다. 부르는 동안 함수가 새로 더하거나, 자기나 남의 등록을 풀어도 된다.
// 부르는 동안 더한 함수는 이번 알림을 받지 않는다.
//
// 사용 예:
//   list.Notify([&](const AttributeKey& key) noexcept { return key == change.attribute; }, change);
template <class Key, class Event>
class AbilityWatchList {
public:
    using Callback = Function<void(const Event&)>;

    // Notify가 모든 등록을 부르는 한계다.
    static constexpr uint64 Everyone = NumericLimits<uint64>::Max();

    explicit AbilityWatchList(Allocator& allocator) noexcept
        : allocator_(&allocator), records_(allocator) {
    }

    // 등록 순서대로 부른다. 오류: 빈 함수면 InvalidArgument, 할당 실패(등록하지 않는다).
    Result<AbilityWatchHandle> Add(const Key& key, Callback&& callback) noexcept {
        using Added = Result<AbilityWatchHandle>;
        if (!callback) {
            return Added::Failure(ErrorCode::InvalidArgument);
        }

        DropReleased();
        auto flag = SharedPtr<AbilityWatchFlag>::TryMake(*allocator_);
        if (!flag) {
            return Added::Failure(flag.Error());
        }

        if (auto reserved = records_.TryReserve(records_.Size() + 1); !reserved) {
            return Added::Failure(reserved.Error());
        }

        auto record =
            SharedPtr<Record>::TryMake(*allocator_, key, flag.Value(), nextOrder_, Move(callback));
        if (!record) {
            return Added::Failure(record.Error());
        }

        if (auto pushed = records_.TryPushBack(Move(record.Value())); !pushed) {
            return Added::Failure(pushed.Error());
        }

        ++nextOrder_;
        AbilityWatchHandle handle;
        handle.flag_ = flag.Value();
        return Added::Success(Move(handle));
    }

    // 지금까지의 등록만 부르게 하는 한계다. 뒤에 Notify에 넘긴다.
    uint64 Mark() const noexcept {
        return nextOrder_;
    }

    // 반환: 부른 수다.
    template <class Matches>
    uint32 Notify(Matches&& matches, const Event& event, uint64 limit = Everyone) noexcept {
        ++notifying_;
        uint32 called = 0;
        const usize count = records_.Size();
        // 함수가 컴포넌트를 World에서 빼면 목록이 빈다.
        for (usize index = 0; index < count && index < records_.Size(); ++index) {
            // 목록이 늘며 옮겨져도 부르는 함수는 살아 있어야 한다.
            const SharedPtr<Record> record = records_[index];
            if (record->order < limit && record->flag->active && matches(record->key)) {
                ++called;
                record->callback(event);
            }
        }

        --notifying_;
        DropReleased();
        return called;
    }

    // matches(key)가 참인 등록을 푼다. handle은 무효가 된다. 부르는 가운데여도 된다.
    template <class Matches>
    void Release(const Matches& matches) noexcept {
        for (const SharedPtr<Record>& record : records_) {
            if (matches(record->key)) {
                record->flag->active = false;
            }
        }

        DropReleased();
    }

    // 모든 등록을 푼다. handle은 무효가 된다.
    void Clear() noexcept {
        for (const SharedPtr<Record>& record : records_) {
            record->flag->active = false;
        }

        records_.Clear();
    }

private:
    struct Record {
        Record(const Key& watched, const SharedPtr<AbilityWatchFlag>& watch, uint64 added,
               Callback&& function) noexcept
            : key(watched), flag(watch), order(added), callback(Move(function)) {
        }

        Key key;
        SharedPtr<AbilityWatchFlag> flag;
        uint64 order;
        Callback callback;
    };

    void DropReleased() noexcept {
        if (notifying_ != 0) {
            return;
        }

        usize kept = 0;
        for (usize index = 0; index < records_.Size(); ++index) {
            if (records_[index]->flag->active) {
                if (kept != index) {
                    records_[kept] = Move(records_[index]);
                }

                ++kept;
            }
        }

        while (records_.Size() > kept) {
            (void)records_.TryPopBack();
        }
    }

    Allocator* allocator_;
    Array<SharedPtr<Record>> records_;
    uint64 nextOrder_ = 0;
    uint32 notifying_ = 0;
};

} // namespace rocks::detail
