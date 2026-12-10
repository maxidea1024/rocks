#pragma once

#include "ElementTreePicker.h"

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
// 고르기(Pick 단추 — 28.5절 8)는 ElementTreePicker가 셸 창 입력을 미리 보고, 본체가 강조
// (Application::SetDebugHighlight)를 쥔다: 고르기 중에는 포인터 아래 요소, 그 밖에는 고른 행
// 요소다.
//
// 수명: windows는 이 본체보다 오래 산다(셸 창 집합 — 패널은 창 안에 있다). 소멸 때 고르기를 멈추고
// 강조를 지운다(소멸 중인 창은 창 목록에 없어 건드리지 않는다 — UiToolkit 33.18절 3). UI
// 스레드에서만 쓴다.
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

    // 고르기를 시작·멈춘다(Pick 단추와 같다 — self-test). 시작 실패는 Warning이다.
    void StartPicking() noexcept;
    void StopPicking() noexcept;

    bool IsPicking() const noexcept {
        return picker_.IsPicking();
    }

    // 전처리기를 단 창 수다(self-test — 고름 뒤 놓음을 받으면 0).
    usize PickerHookCount() const noexcept {
        return picker_.HookCount();
    }

    // 지금 Pick 단추 글이다(self-test).
    const Text& PickLabelText() const noexcept {
        return pickLabelText_;
    }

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
    // 고르기 콜백이다(전처리기 안 — 라우팅 중).
    void OnPickHover(ui::UiWindow& window, ui::Element* element) noexcept;
    void OnPicked(ui::UiWindow& window, ui::Element* element) noexcept;
    // 고른 행 요소를 뜬 창에 강조한다(고른 행이 없거나 요소가 사라졌으면 지운다).
    void HighlightSelected() noexcept;
    // window의 target을 강조한다(window가 nullptr이면 지우기만). 앞에 강조한 창이 다르면 그 창(아직
    // 있으면)의 강조를 지운다. 실패는 Warning이다.
    void Highlight(ui::UiWindow* window, const WeakPtr<ui::Element>& target) noexcept;
    // 다시 모은 창 목록에서 window와 주소가 같은 창이다(없으면 nullptr).
    ui::UiWindow* FindLiveWindow(const ui::UiWindow* window) noexcept;
    void SyncPickLabel() noexcept;

    Allocator& allocator_;
    ui::UiWindowSet& windows_;
    SharedPtr<ui::TextShaper> shaper_;
    SharedPtr<ElementTreeSource> source_;
    SharedPtr<ui::VerticalStack> stack_;
    SharedPtr<ui::TextComboBox> combo_;
    SharedPtr<ui::Button> refresh_;
    SharedPtr<ui::Button> pick_;
    SharedPtr<ui::TextLabel> pickLabel_;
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
    Text pickLabelText_;
    ElementTreePicker picker_;
    // 강조를 건 창이다(주소 비교만 — 지우기 전에 다시 모은 목록에서 찾는다).
    const ui::UiWindow* highlighted_ = nullptr;
    // 창 찾기 자리다(windowList_와 따로 — 콤보 목록을 흔들지 않는다).
    Array<ui::UiWindow*> live_;
    // 콤보를 코드로 맞추는 중이다(선택 콜백을 무시한다).
    bool syncingCombo_ = false;
    bool initialized_ = false;
};

} // namespace rocks::editor
