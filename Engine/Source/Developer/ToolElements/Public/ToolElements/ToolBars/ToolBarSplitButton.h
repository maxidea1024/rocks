#pragma once

#include <Core/Memory/SharedPtr.h>
#include <ToolElements/ToolBars/ToolBarBlock.h>
#include <ToolElements/ToolBars/ToolBarKind.h>
#include <UiCore/Element.h>
#include <UiCore/Styles/ToolBarStyle.h>

namespace rocks::ui {

class CommandList;
class TextShaper;
class ToolBarButton;
class ToolBarComboButton;

// 툴바 분할 콤보 블록이다(Docs/Design/RocksStrata 44.4.7절 4 — UE SToolBarComboButtonBlock의 split
// button). 왼쪽은 블록의 동작을 부르는 단추, 오른쪽은 블록의 메뉴를 여는 콤보이고 틈 없이
// 맞닿는다. 어느 쪽이든 올리면 둘 뒤에 스타일 blockHovered 바탕을 깐다.
// 보이기는 블록의 isVisible이다. ToolBarBuilder::AddSplitComboButton이 만든다.
class ROCKS_TOOLELEMENTS_API ToolBarSplitButton final : public Element {
    ROCKS_UI_ELEMENT(ToolBarSplitButton, Element)

public:
    struct InitArgs {
        SharedPtr<ToolBarBlock> block{};
        ToolBarKind kind = ToolBarKind::Slim;
        const ToolBarStyle* style = nullptr;
        bool showLabel = true;
        // 왼쪽 단추 툴팁의 단축키를 찾는다(없으면 단축키 없이).
        SharedPtr<const CommandList> commands{};
    };

    ToolBarSplitButton(Allocator& allocator, SharedPtr<TextShaper> shaper) noexcept;

    // 한 번만 부른다(두 번째는 AlreadyExists). 블록이 없거나 분할 콤보가 아니거나 스타일이 없으면
    // InvalidArgument다.
    Result<void> Initialize(InitArgs&& args) noexcept;

    ToolBarButton* Action() const noexcept;
    ToolBarComboButton* Combo() const noexcept;

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const Geometry& geometry) noexcept override;
    Result<void> OnPaint(PaintList& list, int32 layer) const noexcept override;
    void OnChildHoverChanged(Element& child) noexcept override;

private:
    Allocator& allocator_;
    SharedPtr<TextShaper> shaper_;
    StyleBrush hovered_{};
    SharedPtr<ToolBarButton> action_;
    SharedPtr<ToolBarComboButton> combo_;
};

} // namespace rocks::ui
