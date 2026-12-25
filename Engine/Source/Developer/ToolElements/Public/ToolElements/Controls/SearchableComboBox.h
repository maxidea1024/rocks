#pragma once

#include <Core/Containers/Array.h>
#include <Core/Text/String.h>
#include <Localization/Text.h>
#include <UiCore/Element.h>
#include <UiFramework/Application/Platform.h>
#include <UiFramework/Controls/SelectionCause.h>

namespace rocks::ui {

class ComboBox;
class SearchBox;
class TextShaper;

// 검색 칸이 있는 콤보다(Docs/Design/UiToolkit 41.1절 — UE SSearchableComboBox). 펼치면(누름·키
// 모두) 목록 위 검색 상자에 초점이 가고, 글자가 바뀌면 공백으로 나눈 낱말이 모두 이름에 든
// 항목(ASCII 대소문자 무시)만 남기고 그 첫 항목을 강조한다. ↑↓는 거른 항목 사이를 오가고 Enter는
// 강조 항목을 고르며(남은 항목이 없으면 아무것도 고르지 않는다) Escape는 닫는다. 펼칠 때 검색
// 글자를 비운다.
// 고른 번호는 원본 번호다(거르기와 무관).
//
// 사용 예:
//   auto combo = SharedPtr<SearchableComboBox>::TryMake(allocator, allocator, shaper, platform);
//   const StringView names[] = {"Box", "Capsule", "Sphere"};
//   auto built = combo.Value()->Construct({.options = names, .selected = 0,
//       .onSelectionChanged = Delegate<void(int32, SelectionCause)>::CreateLambda(...)});
class ROCKS_TOOLELEMENTS_API SearchableComboBox final : public Element {
    ROCKS_UI_ELEMENT(SearchableComboBox, Element)

public:
    struct Args {
        // 항목 이름이다(복사한다).
        Span<const StringView> options{};
        int32 selected = -1;
        // 0이면 NormalFontSize다.
        float fontSize = 0;
        Delegate<void(int32, SelectionCause)> onSelectionChanged{};
        // 펼치기 직전에 부른다(목록을 짓기 전 — 여기서 SetOptions로 항목을 다시 둘 수 있다, UE
        // 메뉴가 펼칠 때 목록을 짓는 것과 같다). 캡처한 대상은 콤보보다 오래 산다.
        Delegate<void()> onOpening{};
        // 고름이 없을 때(-1) 머리에 보일 문구다(예: "Multiple Values"). 빈 Text면 빈칸이다.
        Text emptyText{};
    };

    SearchableComboBox(Allocator& allocator, SharedPtr<TextShaper> shaper,
                       Platform platform) noexcept;

    // 콤보와 항목을 만든다. 한 번만 부른다(AlreadyExists). 글꼴 크기가 음수·비유한이거나 선택이
    // 범위 밖이면 InvalidArgument, shaper가 없으면 NotReady다.
    Result<void> Construct(Args&& args) noexcept;
    // 항목을 options(복사)로 바꾸고 selected를 고름으로 둔다(사건 없음 — ComboBox::Refresh, 열린
    // 목록은 닫는다). onOpening 안에서 부르면 이번에 펼칠 목록이 새 항목이다. 오류: Construct 전
    // NotReady, selected가 범위 밖 InvalidArgument, 복사 실패 그 오류 — 실패하면 항목이 바뀌지
    // 않는다.
    //
    // 사용 예:
    //   const StringView names[] = {"None", "Door", "Lamp"};
    //   auto set = combo->SetOptions(names, 1);
    Result<void> SetOptions(Span<const StringView> options, int32 selected) noexcept;
    // 고름이 없을 때 머리에 보일 문구를 바꾼다(빈 Text면 빈칸, 같은 Text면 아무것도 하지 않는다 —
    // TextComboBox::SetEmptyText와 같다). 오류: Construct 전 NotReady, 글자 만들기 실패(이전
    // 문구가 남는다).
    //
    // 사용 예:
    //   (void)combo->SetEmptyText(Text(MultipleValuesText));
    Result<void> SetEmptyText(const Text& text) noexcept;
    ComboBox* Combo() const noexcept;
    usize OptionCount() const noexcept;
    StringView OptionAt(usize index) const noexcept;
    // 펼친 동안의 검색 상자다(닫혀 있으면 nullptr — 시험).
    SearchBox* Search() const noexcept;
    StringView FilterText() const noexcept;

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const Geometry& geometry) noexcept override;

private:
    Result<SharedPtr<Element>> MakeOption(usize index) noexcept;
    // 끝을 줄이는 한 줄 글자다(항목·머리·고름 없음 문구가 함께 쓴다).
    Result<SharedPtr<Element>> MakeLabel(const Text& text) noexcept;
    // 고름이 없을 때의 머리다(문구가 없으면 빈 참조).
    Result<SharedPtr<Element>> MakeEmpty() noexcept;
    Result<SharedPtr<Element>> MakeHeader() noexcept;
    void ApplyFilter(StringView text) noexcept;
    // options를 복사한 새 목록이다.
    Result<Array<String>> CopyOptions(Span<const StringView> options) noexcept;

    Allocator& allocator_;
    SharedPtr<TextShaper> shaper_;
    Platform platform_;
    Array<String> options_;
    String filter_;
    Text emptyText_;
    float fontSize_ = 0;
    Delegate<void()> opening_;
    SharedPtr<ComboBox> combo_;
    WeakPtr<SearchBox> search_;
};

} // namespace rocks::ui
