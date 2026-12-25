#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <NodeGraphTools/GraphActions.h>
#include <UiCore/Element.h>

namespace rocks::ui {

class StackPanel;
class TextComboBox;
class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

class GraphPalette;

// Palette의 분류 콤보다(차례는 콤보의 차례 — UE SMaterialPalette CategoryNames).
enum class MaterialPaletteCategory : uint8 {
    All,
    Expressions,
    Functions
};

// Palette 탭의 내용이다(Docs/Design/MaterialEditor 9.2절 MEN1–MEN3 — UE SMaterialPalette). 위에
// "Category:" 콤보, 아래에 노드 팔레트(GraphPalette)다. 고른 분류는 창을 닫으면 잊는다.
//
// 사용 예:
//   auto palette = SharedPtr<MaterialPalette>::TryMake(allocator, allocator, shaper);
//   if (!palette || !palette.Value()->Initialize()) { ... }
//   (void)palette.Value()->SetExpressions(expressions.View());
//   (void)palette.Value()->SetFunctions(functions.View());
//
// 수명: 항목의 글은 빌린다. 그 묶음을 다시 정할 때까지 살아 있어야 한다. UI 스레드 전용이다.
class MaterialPalette final : public ui::Element {
    ROCKS_UI_ELEMENT(MaterialPalette, Element)

public:
    MaterialPalette(Allocator& allocator, SharedPtr<ui::TextShaper> shaper) noexcept;
    ~MaterialPalette() noexcept override;

    MaterialPalette(const MaterialPalette&) = delete;
    MaterialPalette& operator=(const MaterialPalette&) = delete;

    // 부품을 만든다. 다른 함수보다 먼저 부른다. 오류: 두 번 부르면 AlreadyExists, 빈 shaper
    // InvalidArgument, 할당 실패.
    Result<void> Initialize() noexcept;

    // 노드와 함수의 항목을 바꾼다. 검색어와 접은 분류, 고른 항목은 그대로 둔다. 오류: Initialize 전
    // NotReady, 할당 실패(목록이 빈다).
    Result<void> SetExpressions(Span<const nodegraph::GraphActionEntry> entries) noexcept;
    Result<void> SetFunctions(Span<const nodegraph::GraphActionEntry> entries) noexcept;

    // 보일 묶음을 고른다(콤보에서 고른 것과 같다). 오류는 SetExpressions와 같다.
    Result<void> SetCategory(MaterialPaletteCategory category) noexcept;

    MaterialPaletteCategory Category() const noexcept {
        return category_;
    }

    // 부품이다(Initialize 전이면 null).
    GraphPalette* Actions() const noexcept {
        return palette_.Get();
    }

    ui::TextComboBox* CategoryCombo() const noexcept {
        return combo_.Get();
    }

    SharedPtr<ui::Element> FocusDelegate() const noexcept override;
    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;

private:
    Result<void> BuildCategoryRow(ui::StackPanel& row) noexcept;
    // 지금 분류의 항목을 팔레트에 준다.
    Result<void> Show() noexcept;

    Allocator& allocator_;
    SharedPtr<ui::TextShaper> shaper_;
    Array<nodegraph::GraphActionEntry> expressions_;
    Array<nodegraph::GraphActionEntry> functions_;
    SharedPtr<ui::StackPanel> column_;
    SharedPtr<ui::TextComboBox> combo_;
    SharedPtr<GraphPalette> palette_;
    MaterialPaletteCategory category_ = MaterialPaletteCategory::All;
};

} // namespace rocks::editor
