#pragma once

#include "PlantTableColumn.h"
#include "PlantTableKind.h"
#include "PlantTableMark.h"

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/StringBuilder.h>
#include <PlantGraphTools/Graph/PlantValue.h>

namespace rocks::plant {

// 계산한 식물을 숫자의 표로 읽는다(Docs/Design/Foliage 21.8절). 값은 식물과 나눠 쥐고 줄의 차례만
// 지닌다. 화면을 모른다.
//
// 사용 예:
//   PlantTable table(allocator);
//   if (auto shown = table.Show(outcome.value); !shown) { ... }
//   if (auto sorted = table.SetOrder({.column = 4, .isDescending = true}); !sorted) { ... }
//   const uint32 thickest = table.RowAt(0);
//
// 스레드: 한 스레드에서만 쓴다.
class PlantTable {
public:
    struct Order {
        // Columns()의 차례다. 첫 열은 번호다.
        usize column = 0;
        bool isDescending = false;

        bool operator==(const Order& other) const noexcept = default;
    };

    explicit PlantTable(Allocator& allocator) noexcept : order_(allocator) {
    }

    // value의 표로 바꾼다. 종류와 정렬은 그대로이고, 그 종류가 없으면 있는 첫 종류다. 정렬하던 열이
    // 없어졌으면 번호 차례다. 오류: 할당 실패(표는 빈다).
    Result<void> Show(const PlantValue& value) noexcept;

    // 식물을 놓는다.
    void Clear() noexcept;

    bool Has(PlantTableKind kind) const noexcept;

    PlantTableKind Kind() const noexcept {
        return kind_;
    }

    // 번호 차례로 보인다. 없는 종류면 아무 일도 없다. 오류: 할당 실패(표는 빈다).
    Result<void> SetKind(PlantTableKind kind) noexcept;

    Order GetOrder() const noexcept {
        return sort_;
    }

    // 없는 열이면 아무 일도 없다. 오류: 할당 실패(표는 빈다).
    Result<void> SetOrder(Order order) noexcept;

    // 지금 표의 열이다. 비었으면 빈 구간이다.
    Span<const PlantTableColumn> Columns() const noexcept;

    uint32 RowCount() const noexcept {
        return static_cast<uint32>(order_.Size());
    }

    // 위에서 position째에 보이는 줄의 번호다.
    uint32 RowAt(uint32 position) const noexcept {
        return order_[position];
    }

    // 줄의 번호들을 보이는 차례로 늘어놓는다. 겹치지 않아야 한다. 오류: 할당 실패.
    Result<void> SortRows(Span<uint32> rows) const noexcept;

    // 번호가 row인 줄의 값이다. 가리키는 것이 없으면 없다.
    Optional<double> Value(uint32 row, usize column) const noexcept;

    // 화면에 적는 글이다. 값이 없으면 빈 글이다. 오류: 할당 실패.
    Result<void> AppendCell(uint32 row, usize column, StringBuilderBase& out) const noexcept;

    // rows의 머리글과 줄을 탭과 줄바꿈으로 나눠 적는다. 오류: 할당 실패.
    Result<void> AppendRows(Span<const uint32> rows, StringBuilderBase& out) const noexcept;

    // 번호가 row인 줄을 미리보기에서 밝힐 것을 marks에 더한다. 모두 limit개까지다. 오류: 할당 실패.
    Result<void> AppendMarks(uint32 row, usize limit, Array<PlantTableMark>& marks) const noexcept;

private:
    const PlantSkeleton* Skeleton() const noexcept;
    const PlantSkeletonTree* Tree() const noexcept;
    usize CountOf(PlantTableKind kind) const noexcept;
    Optional<double> PointValue(uint32 row, usize column) const noexcept;
    Optional<double> BranchValue(uint32 row, usize column) const noexcept;
    Optional<double> LeafValue(uint32 row, usize column) const noexcept;
    Optional<double> BoneValue(uint32 row, usize column) const noexcept;
    Result<void> Rebuild() noexcept;

    PlantValue value_;
    PlantTableKind kind_ = PlantTableKind::Points;
    Order sort_{};
    // 위에서부터 보이는 줄의 번호다.
    Array<uint32> order_;
};

} // namespace rocks::plant
