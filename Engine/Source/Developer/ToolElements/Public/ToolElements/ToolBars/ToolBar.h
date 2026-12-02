#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/SharedPtr.h>
#include <ToolElements/ToolBars/ToolBarBlock.h>
#include <ToolElements/ToolBars/ToolBarComboButton.h>
#include <ToolElements/ToolBars/ToolBarKind.h>
#include <UiCore/Styles/ToolBarStyle.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Layout/ClippingRow.h>

namespace rocks::ui {

class TextShaper;

// 툴바다(Docs/Design/UiToolkit 32.4절 — UE SMultiBoxWidget 툴바 형식). ToolBarBuilder가 만든다.
// 바탕 (스타일 background, 여백 backgroundPadding) 안에 블록을 넘침 줄(ClippingRow)로 늘어놓고,
// 들어가지 않는 블록은 잘라 넘침 버튼(펼침 아이콘, "More")의 메뉴로 보낸다 — 명령·버튼 → 항목, 토글
// → 체크 항목, 콤보 → 하위 메뉴, 구분선 → 구분선, 위젯 → 위젯 항목(factory의 메뉴용 인스턴스). 블록
// 칸 여백: 버튼·토글은 buttonPadding 좌우, 콤보는 comboButtonPadding 네 변, 위젯은
// blockPadding(들여 쓰면 indentedBlockPadding). 키보드: ←·→는 일반 방향 이동, ↑·↓는 이전·다음
// 블록(UE OnKeyDown — 잘린·숨은·비활성 블록은 건너뛴다). 초점이 버튼·콤보 블록 자신에 있을 때만
// 받고(위젯 칸 안 입력은 위젯이 받는다), 끝 블록에서는 받지 않아 일반 방향 이동으로 툴바 밖으로
// 나간다 (UE ToNextFocusedPath). 접근성 역할은 Toolbar다.
class ROCKS_TOOLELEMENTS_API ToolBar final : public Element {
    ROCKS_UI_ELEMENT(ToolBar, Element)

public:
    struct InitArgs {
        ToolBarKind kind = ToolBarKind::Normal;
        ToolBarStyle style{};
        // 글자 보이기 덮어쓰기다(비우면 스타일 showLabels).
        Optional<bool> labelVisibility{};
        SharedPtr<const CommandList> commands{};
        Array<SharedPtr<ToolBarBlock>>* blocks = nullptr;
        // Widget 블록 번호별 들여쓰기 없음 표지다(blocks와 같은 길이이거나 비어 있다).
        Array<bool>* noIndent = nullptr;
    };

    ToolBar(Allocator& allocator, SharedPtr<TextShaper> shaper) noexcept;

    // 블록 요소와 넘침 버튼을 만든다. 한 번만 부른다(두 번째는 AlreadyExists). blocks가 없으면
    // InvalidArgument다. blocks의 내용은 툴바로 옮겨진다.
    Result<void> Initialize(InitArgs&& args) noexcept;

    ToolBarKind Kind() const noexcept;
    const ToolBarStyle& Style() const noexcept;
    usize BlockCount() const noexcept;
    const ToolBarBlock* BlockAt(usize index) const noexcept;
    Element* BlockElement(usize index) const noexcept;
    // index 블록이 넘쳐 잘렸는지다.
    bool IsBlockClipped(usize index) const noexcept;
    bool IsOverflowing() const noexcept;
    ToolBarComboButton* OverflowButton() const noexcept;
    // 넘침 메뉴를 채운다(잘린 블록마다 — 32.4절 규칙).
    Result<void> FillOverflowMenu(MenuBuilder& menu) const noexcept;

    AccessibleRole GetAccessibleRole() const noexcept override;
    // ↑·↓를 미리보기에서 받는다(버튼의 기본 처리가 방향키를 방향 이동으로 바꾸기 전에).
    bool OnPreviewKeyChord(uint32 user, const input::InputEvent& event,
                           KeyChord chord) noexcept override;
    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const Geometry& geometry) noexcept override;
    Result<void> OnPaint(PaintList& list, int32 layer) const noexcept override;

private:
    Result<SharedPtr<Element>> MakeBlockElement(const SharedPtr<ToolBarBlock>& block,
                                                bool noIndent) noexcept;
    Result<void> MakeOverflowButton() noexcept;
    // ClippingRow 정리 콜백이다(다음 프레임): 잘린 콤보 블록의 열린 메뉴와, 사라진 넘침 버튼
    // (IndexNone)의 열린 넘침 메뉴를 닫는다(32.3절 — 메뉴 막대와 같은 규칙).
    void CloseClipped(usize index) noexcept;
    // from 블록에서 step 방향으로 초점을 받을 수 있는 다음 블록이다(없으면 IndexNone).
    usize NextFocusableBlock(usize from, int32 step) const noexcept;

    Allocator& allocator_;
    SharedPtr<TextShaper> shaper_;
    ToolBarKind kind_ = ToolBarKind::Normal;
    ToolBarStyle style_{};
    Optional<bool> labelVisibility_{};
    SharedPtr<const CommandList> commands_;
    Array<SharedPtr<ToolBarBlock>> blocks_;
    SharedPtr<ClippingRow> row_;
    SharedPtr<ToolBarComboButton> overflow_;
    // 넘침 칸(구분선 + 넘침 버튼 — wrapButton.includeSeparator면 묶음, 아니면 버튼 자체)이다.
    SharedPtr<Element> overflowSlot_;
};

} // namespace rocks::ui
