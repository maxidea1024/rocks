#pragma once

#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Text/String.h>
#include <Localization/Text.h>
#include <UiCore/Element.h>
#include <UiFramework/Controls/SelectionCause.h>

namespace rocks::ui {

class ComboBox;
class TextShaper;

// 문자열 콤보다(Docs/Design/UiToolkit 31.7절 — UE STextComboBox): ComboBox 위에 문자열 선택지를
// 복사해 들고 펼침 목록·머리 글자를 만든다. 표시 문구 콜백을 주면 그 문구(Text — 창의 언어를
// 따른다)로 보이고, 없으면 선택지 값 그대로다(UE OnGetTextLabelForItem). 선택지를 바꾸면 고른
// 글자가 남아 있으면 그 자리로, 없으면 고름이 풀린다.
//
// 사용 예:
//   const StringView options[] = {"Low", "Medium", "High"};
//   auto combo = SharedPtr<TextComboBox>::TryMake(allocator, allocator, shaper);
//   (void)combo.Value()->Initialize({.options = options, .selected = 1});
class ROCKS_UIFRAMEWORK_API TextComboBox final : public Element {
    ROCKS_UI_ELEMENT(TextComboBox, Element)

public:
    using SelectionHandler = Delegate<void(int32, StringView, SelectionCause)>;
    // 선택지 index의 표시 문구다. 무효 Text를 돌려주면 그 칸을 만들지 못한다(InvalidArgument —
    // Warning 로그).
    using LabelFactory = Delegate<Text(usize)>;
    struct Args {
        Span<const StringView> options{};
        int32 selected = -1;
        // 0이면 NormalFontSize다.
        float fontSize = 0;
        SelectionHandler onSelectionChanged{};
        LabelFactory labelFor{};
        // 선택지 index의 툴팁 문구다(31.7절 개정 3 — UE SEnumComboBox 항목 툴팁). 펼침 목록의 그
        // 행에 달고, 고른 선택지의 문구는 머리(안쪽 Combo())에 단다(처음 고름·고름이 바뀔 때·
        // SetOptions마다 다시, 고름이 없으면 뗀다). 빈 Text(Text::IsEmpty — 기본 생성 Text·빈
        // 원문)는 툴팁 없음이다(경고 없음). 비우면 툴팁을 달지 않는다. 행 툴팁 할당 실패는 목록
        // 열기 실패이고, 머리는 Error 로그 뒤 뗀다(호출은 실패하지 않는다). 캡처한 대상은 콤보보다
        // 오래 살아야 한다.
        //
        // 사용 예:
        //   .toolTipFor = TextComboBox::LabelFactory::CreateLambda(
        //       [this](usize index) noexcept { return descriptions_[index].Clone(); })
        LabelFactory toolTipFor{};
        // 고름이 없을 때(-1) 머리에 보일 문구다(예: "Multiple Values"). 빈 Text면 빈칸이다.
        Text emptyText{};
    };

    TextComboBox(Allocator& allocator, SharedPtr<TextShaper> shaper) noexcept;
    ~TextComboBox() noexcept override;

    // 한 번만 부른다(AlreadyExists). 셰이퍼가 없거나, selected가 범위 밖(−1 제외)이거나, 글꼴
    // 크기가 음수·비유한이면 InvalidArgument다.
    Result<void> Initialize(Args&& args) noexcept;
    // 선택지를 바꾼다(복사). 고른 글자가 새 목록에 있으면 그 자리로 옮기고, 없으면 고름을 푼다(해제
    // 사건 (−1, "", Direct)).
    Result<void> SetOptions(Span<const StringView> options) noexcept;
    Result<void> Select(int32 index, SelectionCause cause = SelectionCause::Direct) noexcept;
    // 고름이 없을 때 머리에 보일 문구를 바꾼다(빈 Text면 빈칸, 같은 Text면 아무것도 하지 않는다).
    // 고름·펼친 목록·사건은 그대로다. 오류: Initialize 전 NotReady, 글자 만들기 실패(이전 문구가
    // 남는다).
    //
    // 사용 예:
    //   (void)combo->SetEmptyText(Text(MultipleValuesText));
    //   (void)combo->Select(-1);
    Result<void> SetEmptyText(const Text& text) noexcept;
    int32 SelectedIndex() const noexcept;
    StringView SelectedText() const noexcept;
    usize OptionCount() const noexcept;
    StringView OptionAt(usize index) const noexcept;
    ComboBox* Combo() const noexcept;

    Vec2 ComputeDesiredSize(float) const noexcept override;
    Result<void> Arrange(const Geometry& geometry) noexcept override;

private:
    Result<SharedPtr<Element>> MakeOption(usize index) noexcept;
    // 끝을 줄이는 한 줄 글자다(선택지·머리·고름 없음 문구가 함께 쓴다).
    Result<SharedPtr<Element>> MakeLabel(const Text& text) noexcept;
    // 고름이 없을 때의 머리다(문구가 없으면 빈 참조).
    Result<SharedPtr<Element>> MakeEmpty() noexcept;
    // 선택지 index의 툴팁 문구다(toolTipFor가 없거나 범위 밖이면 빈 Text).
    Text ToolTipFor(usize index) const noexcept;
    // 펼침 목록 행에 그 선택지의 툴팁을 단다.
    Result<void> DecorateRow(usize index, Element& row) noexcept;
    // 머리 툴팁(안쪽 ComboBox)을 지금 고름에 맞춘다(고름이 없으면 뗀다). 실패는 Error 로그 뒤 뗀다.
    void RefreshHeaderToolTip() noexcept;

    Allocator& allocator_;
    SharedPtr<TextShaper> shaper_;
    SharedPtr<ComboBox> combo_;
    Array<String> options_;
    float fontSize_ = 0;
    SelectionHandler onSelectionChanged_;
    LabelFactory labelFor_;
    LabelFactory toolTipFor_;
    Text emptyText_;
    // 머리에 마지막으로 단 툴팁 문구다(같으면 다시 달지 않는다 — 다시 달면 revision이 올라 hover
    // 중인 툴팁이 지연 전에 닫힌다).
    Text headerToolTip_;
};

} // namespace rocks::ui
