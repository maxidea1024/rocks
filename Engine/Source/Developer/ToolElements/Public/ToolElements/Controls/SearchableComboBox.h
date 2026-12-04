#pragma once

#include <Core/Containers/Array.h>
#include <Core/Text/String.h>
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
    };

    SearchableComboBox(Allocator& allocator, SharedPtr<TextShaper> shaper,
                       Platform platform) noexcept;

    // 콤보와 항목을 만든다. 한 번만 부른다(AlreadyExists). 글꼴 크기가 음수·비유한이거나 선택이
    // 범위 밖이면 InvalidArgument, shaper가 없으면 NotReady다.
    Result<void> Construct(Args&& args) noexcept;
    ComboBox* Combo() const noexcept;
    // 펼친 동안의 검색 상자다(닫혀 있으면 nullptr — 시험).
    SearchBox* Search() const noexcept;
    StringView FilterText() const noexcept;

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const Geometry& geometry) noexcept override;

private:
    Result<SharedPtr<Element>> MakeOption(usize index) noexcept;
    Result<SharedPtr<Element>> MakeHeader() noexcept;
    void ApplyFilter(StringView text) noexcept;

    Allocator& allocator_;
    SharedPtr<TextShaper> shaper_;
    Platform platform_;
    Array<String> options_;
    String filter_;
    float fontSize_ = 0;
    SharedPtr<ComboBox> combo_;
    WeakPtr<SearchBox> search_;
};

} // namespace rocks::ui
