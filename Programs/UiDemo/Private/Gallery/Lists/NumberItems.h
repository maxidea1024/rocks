#pragma once

#include "NumberItem.h"

#include <Core/Containers/Array.h>
#include <Core/Optional.h>

namespace rocks::ui::gallery {

// UE 갤러리처럼 처음 15개(0–14)다.
inline constexpr int32 NumberItemInitialCount = 15;
// 트리 항목마다 붙는 자식 값이다(UE OnGetChildren — 99 하나).
inline constexpr int32 NumberItemChildValue = 99;
// 트리 자식 키 표지 bit다(부모 키에 더한다 — 루트 키는 이 bit보다 작다).
inline constexpr uint64 NumberChildKeyBit = uint64{1} << 62;

// 세 보기(목록·타일·트리)가 함께 쓰는 항목 배열이다.
class NumberItems {
public:
    explicit NumberItems(Allocator& allocator) noexcept : items_(allocator) {
    }

    // UE Add — 지금 개수를 값으로 끝에 더한다.
    Result<void> Add() noexcept {
        return items_.TryPushBack({++nextKey_, static_cast<int32>(items_.Size())});
    }

    // UE Remove는 난수 자리다 — 갤러리는 self-test가 재현하도록 가운데 자리를 뺀다(39.2절).
    // 비었으면 NotFound다.
    Result<void> RemoveMiddle() noexcept {
        if (items_.IsEmpty()) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        return items_.TryRemoveAt(items_.Size() / 2);
    }

    usize Size() const noexcept {
        return items_.Size();
    }

    const NumberItem& At(usize index) const noexcept {
        return items_[index];
    }

    // key의 값이다(자식 키면 NumberItemChildValue, 없으면 빈 값).
    Optional<int32> ValueOf(uint64 key) const noexcept {
        if ((key & NumberChildKeyBit) != 0) {
            return NumberItemChildValue;
        }

        for (const NumberItem& item : items_) {
            if (item.key == key) {
                return item.value;
            }
        }

        return {};
    }

private:
    Array<NumberItem> items_;
    uint64 nextKey_ = 0;
};

} // namespace rocks::ui::gallery
