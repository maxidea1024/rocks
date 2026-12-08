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
    int32 SelectedIndex() const noexcept;
    StringView SelectedText() const noexcept;
    usize OptionCount() const noexcept;
    StringView OptionAt(usize index) const noexcept;
    ComboBox* Combo() const noexcept;

    Vec2 ComputeDesiredSize(float) const noexcept override;
    Result<void> Arrange(const Geometry& geometry) noexcept override;

private:
    Result<SharedPtr<Element>> MakeOption(usize index) noexcept;

    Allocator& allocator_;
    SharedPtr<TextShaper> shaper_;
    SharedPtr<ComboBox> combo_;
    Array<String> options_;
    float fontSize_ = 0;
    SelectionHandler onSelectionChanged_;
    LabelFactory labelFor_;
};

} // namespace rocks::ui
