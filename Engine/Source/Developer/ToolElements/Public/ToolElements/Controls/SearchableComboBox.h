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

// SearchableComboBox의 항목이다(모두 복사한다).
struct SearchableComboItems {
    // 항목 이름이다. 목록에 보이고 검색이 본다.
    Span<const StringView> names{};
    // 고른 항목이 머리에 보일 글자다. names와 수가 같거나 비어 있다. 빈 글자인 항목은 이름을
    // 보인다.
    Span<const StringView> headers{};
    // 맨 앞의 고정 항목 수다. 고정 항목은 검색 글자와 무관하게 늘 보인다(UE SCulturePicker의
    // None).
    usize pinned = 0;
    // 고른 번호다(-1은 고름 없음).
    int32 selected = -1;
};

// 검색 칸이 있는 콤보다(Docs/Design/UiToolkit 41.1절 — UE SSearchableComboBox). 펼치면(누름·키
// 모두) 목록 위 검색 상자에 초점이 가고, 글자가 바뀌면 공백으로 나눈 낱말이 모두 이름에 든
// 항목(ASCII 대소문자 무시)과 고정 항목만 남기고 이름이 맞는 첫 항목을 강조한다. ↑↓는 보이는 항목
// 사이를 오가고 Enter는 강조 항목을 고르며(이름이 맞는 항목이 없으면 강조가 없어 아무것도 고르지
// 않는다) Escape는 닫는다. 펼칠 때 검색 글자를 비운다. 고른 번호는 원본 번호다(거르기와 무관).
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
        // SearchableComboItems의 headers·pinned와 같다.
        Span<const StringView> headers{};
        usize pinned = 0;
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

    // 콤보와 항목을 만든다. 한 번만 부른다(AlreadyExists). 글꼴 크기가 음수·비유한이거나 항목이
    // 잘못됐으면(SetOptions와 같다) InvalidArgument, shaper가 없으면 NotReady다.
    Result<void> Construct(Args&& args) noexcept;
    // 항목을 options(복사)로 바꾸고 selected를 고름으로 둔다(사건 없음 — ComboBox::Refresh, 열린
    // 목록은 닫는다). onOpening 안에서 부르면 이번에 펼칠 목록이 새 항목이다. 오류: Construct 전
    // NotReady, selected가 범위 밖·headers 수가 다름·pinned가 항목보다 많음 InvalidArgument, 복사
    // 실패 그 오류 — 실패하면 항목이 바뀌지 않는다. 두 번째 꼴은 머리 글자·고정 항목이 없는
    // 항목이다.
    //
    // 사용 예:
    //   const StringView names[] = {"None", "Korean [한국어]"};
    //   const StringView headers[] = {"None", "Korean"};
    //   auto set = combo->SetOptions(
    //       {.names = names, .headers = headers, .pinned = 1, .selected = 1});
    Result<void> SetOptions(const SearchableComboItems& items) noexcept;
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
    // index 항목을 고르면 머리에 보일 글자다(범위 밖이면 빈 뷰).
    StringView HeaderAt(usize index) const noexcept;
    usize PinnedCount() const noexcept;
    // 펼친 동안의 검색 상자다(닫혀 있으면 nullptr — 시험).
    SearchBox* Search() const noexcept;
    StringView FilterText() const noexcept;

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const Geometry& geometry) noexcept override;

private:
    // 가진 항목이다(headers는 비거나 names와 수가 같다).
    struct Items {
        Array<String> names;
        Array<String> headers;
        usize pinned = 0;
    };

    // 항목 글자다(header면 머리에 보일 것).
    Result<SharedPtr<Element>> MakeOption(usize index, bool header) noexcept;
    // 끝을 줄이는 한 줄 글자다(항목·머리·고름 없음 문구가 함께 쓴다).
    Result<SharedPtr<Element>> MakeLabel(const Text& text) noexcept;
    // 고름이 없을 때의 머리다(문구가 없으면 빈 참조).
    Result<SharedPtr<Element>> MakeEmpty() noexcept;
    Result<SharedPtr<Element>> MakeHeader() noexcept;
    void ApplyFilter(StringView text) noexcept;
    // 항목을 검사하고 복사한다.
    Result<Items> CopyItems(const SearchableComboItems& items) noexcept;
    Result<Array<String>> CopyTexts(Span<const StringView> texts) noexcept;

    Allocator& allocator_;
    SharedPtr<TextShaper> shaper_;
    Platform platform_;
    Items items_;
    String filter_;
    Text emptyText_;
    float fontSize_ = 0;
    Delegate<void()> opening_;
    SharedPtr<ComboBox> combo_;
    WeakPtr<SearchBox> search_;
};

} // namespace rocks::ui
