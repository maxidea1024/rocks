#pragma once

#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Tags/TagDictionary.h>
#include <Tags/TagId.h>

namespace rocks::detail {

// 입력 태그마다 누르거나 막은 수다(Docs/Design/Abilities 6.7절). 함께 있는 태그가 몇 개뿐이라
// 차례로 찾는다.
class InputTagCounts {
public:
    explicit InputTagCounts(Allocator& allocator) noexcept : items_(allocator) {
    }

    bool IsEmpty() const noexcept {
        return items_.IsEmpty();
    }

    // 반환: 더한 뒤의 수다. 오류(그대로): Overflow, 할당 실패.
    Result<uint32> Add(tags::TagId tag) noexcept {
        for (Item& item : items_) {
            if (item.tag == tag) {
                return item.count == NumericLimits<uint32>::Max()
                           ? Result<uint32>::Failure(ErrorCode::Overflow)
                           : Result<uint32>::Success(++item.count);
            }
        }

        if (auto added = items_.TryPushBack(Item{tag, 1}); !added) {
            return Result<uint32>::Failure(added.Error());
        }

        return Result<uint32>::Success(1);
    }

    // 하나를 뺀다. 반환: 빼기 전의 수다. 0이면 없던 것이라 아무 일도 하지 않았다.
    uint32 Remove(tags::TagId tag) noexcept {
        for (usize index = 0; index < items_.Size(); ++index) {
            if (items_[index].tag == tag) {
                const uint32 before = items_[index].count--;
                if (before == 1) {
                    (void)items_.TryRemoveAt(index);
                }

                return before;
            }
        }

        return 0;
    }

    // tag나 그 상위 태그가 있는지다.
    bool Covers(const tags::TagDictionary& dictionary, tags::TagId tag) const noexcept {
        for (const Item& item : items_) {
            if (dictionary.Matches(tag, item.tag)) {
                return true;
            }
        }

        return false;
    }

    // 태그마다 처음 더한 순서로 visit(tag, count)를 부른다.
    template <class Visit>
    void ForEach(const Visit& visit) const noexcept {
        for (const Item& item : items_) {
            visit(item.tag, item.count);
        }
    }

    void Clear() noexcept {
        items_.Clear();
    }

private:
    struct Item {
        tags::TagId tag{};
        uint32 count = 0;
    };

    Array<Item> items_;
};

} // namespace rocks::detail
