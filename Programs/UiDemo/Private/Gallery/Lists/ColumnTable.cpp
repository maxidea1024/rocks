#include "ColumnTable.h"

#include <Core/Algorithms.h>

namespace rocks::ui::gallery {

namespace {

// 값 = (행 × ColumnValueStride) mod ColumnValueModulo다(정렬하면 순서가 섞이게).
constexpr uint32 ColumnValueStride = 37;
constexpr uint32 ColumnValueModulo = 100;
constexpr uint32 ColumnEvenDivisor = 2;

} // namespace

ColumnTable::ColumnTable(Allocator& allocator) noexcept : order_(allocator) {
}

Result<void> ColumnTable::Initialize() noexcept {
    for (uint32 row = 0; row < ColumnTableRowCount; ++row) {
        if (auto added = order_.TryPushBack(row); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

void ColumnTable::Sort(ColumnTableColumn column, ColumnSortMode mode) noexcept {
    const auto compare = [column, mode](uint32 a, uint32 b) noexcept {
        if (mode == ColumnSortMode::None) {
            return a < b;
        }

        int32 left = 0;
        int32 right = 0;
        switch (column) {
        case ColumnTableColumn::Name:
            left = static_cast<int32>(a);
            right = static_cast<int32>(b);
            break;
        case ColumnTableColumn::Value:
            left = ValueOf(a);
            right = ValueOf(b);
            break;
        case ColumnTableColumn::Kind:
            left = IsEven(a) ? 0 : 1;
            right = IsEven(b) ? 0 : 1;
            break;
        }

        if (left == right) {
            return a < b;
        }

        return mode == ColumnSortMode::Ascending ? left < right : left > right;
    };
    algo::Sort(Span<uint32>(order_.Data(), order_.Size()), compare);
}

uint32 ColumnTable::Count() const noexcept {
    return static_cast<uint32>(order_.Size());
}

uint32 ColumnTable::RowAt(uint32 index) const noexcept {
    return order_[index];
}

uint64 ColumnTable::KeyOf(uint32 row) noexcept {
    return uint64{row} + 1;
}

uint32 ColumnTable::RowOf(uint64 key) noexcept {
    return static_cast<uint32>(key - 1);
}

int32 ColumnTable::ValueOf(uint32 row) noexcept {
    return static_cast<int32>((row * ColumnValueStride) % ColumnValueModulo);
}

bool ColumnTable::IsEven(uint32 row) noexcept {
    return ValueOf(row) % ColumnEvenDivisor == 0;
}

} // namespace rocks::ui::gallery
