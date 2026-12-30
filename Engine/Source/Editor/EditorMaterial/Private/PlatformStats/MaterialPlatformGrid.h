#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>

namespace rocks::ui {

class Element;
class HorizontalStack;
class ScrollView;
class TextLabel;
class TextShaper;
class VerticalStack;

} // namespace rocks::ui

namespace rocks::editor {

class MaterialPlatformScrollArea;
struct MaterialPlatformCell;
struct MaterialPlatformTable;

// Platform Stats의 표를 보인다(Docs/Design/MaterialEditor 14.6절 MED93). 머리는 세로로 넘겨도
// 남고 세로 막대는 표를 가로로 넘겨도 오른쪽에 보인다. 긴 글은 열의 폭에서 줄을 바꾼다.
//
// 사용 예:
//   (void)grid.Initialize(shaper);
//   (void)content->TryAddSlot(grid.Content(), ui::Fill(1));
//   (void)grid.Show(table);       // 바뀔 때마다. 넘겨 둔 자리는 남는다
//
// UI 스레드 전용이다.
class MaterialPlatformGrid final {
public:
    explicit MaterialPlatformGrid(Allocator& allocator) noexcept;
    ~MaterialPlatformGrid() noexcept;

    MaterialPlatformGrid(const MaterialPlatformGrid&) = delete;
    MaterialPlatformGrid& operator=(const MaterialPlatformGrid&) = delete;

    // 한 번만 부른다. 오류: 빈 셰이퍼나 두 번째 부름 InvalidArgument, 할당 실패.
    Result<void> Initialize(const SharedPtr<ui::TextShaper>& shaper) noexcept;

    // table을 그린다. 실패하면 앞 내용이 남는다. 오류: Initialize 전 NotReady, 할당 실패.
    Result<void> Show(const MaterialPlatformTable& table) noexcept;

    SharedPtr<ui::Element> Content() const noexcept;

    // 열 폭이다(시험).
    Span<const float> ColumnWidths() const noexcept {
        return widths_.View();
    }

    // 행의 레이블이다. 빈칸이거나 없는 자리면 null이다. 머리는 HeaderLabel이다(시험).
    ui::TextLabel* Label(usize row, usize column) const noexcept;
    ui::TextLabel* HeaderLabel(usize column) const noexcept;
    ui::ScrollView* Rows() const noexcept {
        return rowScroll_.Get();
    }

    const MaterialPlatformScrollArea& Area() const noexcept {
        return *area_;
    }

private:
    using Labels = Array<SharedPtr<ui::TextLabel>>;

    // 셀의 글을 만든다. 빈칸이면 null이다.
    Result<SharedPtr<ui::TextLabel>> MakeLabel(const MaterialPlatformCell& cell) const noexcept;
    // cells마다 레이블 하나를 out에 더하고 값 열의 폭을 넓힌다.
    Result<void> MakeLabels(Span<const MaterialPlatformCell> cells, usize columns, Labels& out,
                            Array<float>& widths) const noexcept;
    // 레이블로 행 하나를 짓는다.
    Result<SharedPtr<ui::HorizontalStack>> MakeRow(Span<const MaterialPlatformCell> cells,
                                                   Span<const SharedPtr<ui::TextLabel>> labels,
                                                   Span<const float> widths,
                                                   bool isHeader) const noexcept;

    Allocator& allocator_;
    SharedPtr<ui::TextShaper> shaper_;
    // 표의 틀이다. 다시 채울 때는 header_와 rows_만 바꾸어, 넘긴 자리와 끄는 중인 막대가 남는다.
    SharedPtr<MaterialPlatformScrollArea> area_;
    SharedPtr<ui::VerticalStack> headerPlace_;
    SharedPtr<ui::ScrollView> rowScroll_;
    SharedPtr<ui::VerticalStack> rowPlace_;
    SharedPtr<ui::Element> header_;
    SharedPtr<ui::Element> rows_;
    Array<float> widths_;
    // 열의 수만큼 머리가 먼저이고 그 뒤에 행이 이어진다.
    Labels labels_;
};

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
