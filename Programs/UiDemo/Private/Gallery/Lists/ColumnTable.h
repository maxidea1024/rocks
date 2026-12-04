#pragma once

#include <Core/Containers/Array.h>
#include <UiFramework/Lists/ColumnSortMode.h>

namespace rocks::ui::gallery {

// Lists 탭 열 머리 목록의 열이다(39.2절).
enum class ColumnTableColumn : uint8 {
    Name,
    Value,
    Kind
};

inline constexpr usize ColumnTableColumnCount = 3;
// 견본 행 수다(창보다 길어 막대가 보이게).
inline constexpr uint32 ColumnTableRowCount = 40;

// 열 머리 목록의 견본 표다. 행 i는 이름 "Item i", 값 (i × 37) mod 100, 종류 Even·Odd(값 기준)다.
// 정렬은 보이는 순서만 바꾼다(키 = 행 번호 + 1).
class ColumnTable {
public:
    explicit ColumnTable(Allocator& allocator) noexcept;

    Result<void> Initialize() noexcept;
    // 보이는 순서를 column·mode로 다시 정한다(None이면 행 번호 순 — 같은 값은 행 번호 순).
    void Sort(ColumnTableColumn column, ColumnSortMode mode) noexcept;

    uint32 Count() const noexcept;
    // 보이는 자리 index의 행 번호다.
    uint32 RowAt(uint32 index) const noexcept;
    static uint64 KeyOf(uint32 row) noexcept;
    static uint32 RowOf(uint64 key) noexcept;
    static int32 ValueOf(uint32 row) noexcept;
    static bool IsEven(uint32 row) noexcept;

private:
    Array<uint32> order_;
};

} // namespace rocks::ui::gallery
