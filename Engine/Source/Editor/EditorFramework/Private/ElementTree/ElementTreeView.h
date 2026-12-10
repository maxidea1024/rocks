#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Text/String.h>
#include <Localization/Text.h>
#include <UiCore/Element.h>

namespace rocks::ui {
class Button;
class HeaderRow;
class TextComboBox;
class TextLabel;
class TextShaper;
class TreeView;
class UiWindow;
class UiWindowSet;
class VerticalStack;
} // namespace rocks::ui

namespace rocks::editor {

class ElementTreeSource;

// Element Tree 패널 본체다(Docs/Design/RocksStrata 28장 STD105·28.5절 7 — UE SWidgetReflector의
// Widget Hierarchy 탭). 위 줄(창 콤보·Refresh 단추), 열 머리(Element·Visibility·Desired Size·
// Position·Size), 트리, 아래 세부 글을 세로로 둔다. 트리는 Refresh·창 바꿈 때만 다시 뜬다(실시간이
// 아니다 — 다시 뜨면 펼침·고름이 풀린다). 창 목록은 UiWindowSet::CollectWindows이고, 쥔 창 주소는
// 다시 모은 목록과 비교만 한다(참조하기 전에 늘 다시 모은다).
//
// 수명: windows는 이 본체보다 오래 산다(셸 창 집합 — 패널은 창 안에 있다). UI 스레드에서만 쓴다.
class ElementTreeView final : public ui::Element {
    ROCKS_UI_ELEMENT(ElementTreeView, ui::Element)

public:
    ElementTreeView(Allocator& allocator, ui::UiWindowSet& windows,
                    SharedPtr<ui::TextShaper> shaper) noexcept;
    ~ElementTreeView() noexcept override;

    // 부품을 만들고 주 창 트리를 뜬다. 오류: 할당 실패, 빈 shaper InvalidArgument, 두 번 부르면
    // AlreadyExists(뜨기 실패는 Warning — 빈 트리로 남는다).
    Result<void> Initialize() noexcept;

    // 창 목록을 다시 모으고 고른 창(없어졌으면 주 창)의 트리를 다시 뜬다(Refresh 단추). 실패는
    // Warning이다.
    void Refresh() noexcept;
    // 창 목록 index의 창을 골라 다시 뜬다(콤보). 범위 밖이면 거짓(Warning 없음).
    bool SelectWindow(usize index) noexcept;

    const ElementTreeSource& Source() const noexcept {
        return *source_;
    }

    ui::TreeView* Tree() const noexcept;
    ui::HeaderRow* Header() const noexcept;
    ui::TextComboBox* WindowCombo() const noexcept;
    // 세부 글이다(self-test).
    ui::TextLabel* Details() const noexcept;
    // 지금 세부 글이다(self-test — 고른 행이 없으면 빈 Text).
    const Text& DetailsText() const noexcept {
        return detailsText_;
    }

    // 마지막으로 뜬 창이다(주소 비교만 — 창이 빠졌을 수 있다).
    const ui::UiWindow* CapturedWindow() const noexcept {
        return captured_;
    }

    const SharedPtr<ui::TextShaper>& Shaper() const noexcept {
        return shaper_;
    }

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;

private:
    Result<void> BuildTopBar() noexcept;
    Result<void> BuildHeader() noexcept;
    Result<void> BuildTree() noexcept;
    // 창 목록을 다시 모으고 콤보 글을 맞춘다. 고른 창이 목록에 없으면 주 창(0)으로 간다.
    Result<void> CollectWindows() noexcept;
    // windows_[selected_] 트리를 뜬다(창 목록은 방금 모은 것이어야 한다).
    void CaptureSelected() noexcept;
    void UpdateDetails() noexcept;

    Allocator& allocator_;
    ui::UiWindowSet& windows_;
    SharedPtr<ui::TextShaper> shaper_;
    SharedPtr<ElementTreeSource> source_;
    SharedPtr<ui::VerticalStack> stack_;
    SharedPtr<ui::TextComboBox> combo_;
    SharedPtr<ui::Button> refresh_;
    SharedPtr<ui::HeaderRow> header_;
    SharedPtr<ui::TreeView> tree_;
    SharedPtr<ui::TextLabel> details_;
    // 마지막으로 모은 창 목록과 그 제목(콤보 글 — 창이 빠져도 읽을 수 있게 복사)이다.
    Array<ui::UiWindow*> windowList_;
    Array<Text> windowTitles_;
    // 콤보 선택지(창 번호 글)다.
    Array<String> windowOptions_;
    usize selected_ = 0;
    const ui::UiWindow* captured_ = nullptr;
    Text detailsText_;
    // 콤보를 코드로 맞추는 중이다(선택 콜백을 무시한다).
    bool syncingCombo_ = false;
    bool initialized_ = false;
};

} // namespace rocks::editor
