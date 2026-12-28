#include "ToolElementsTestShaper.h"

#include <Core/Memory/SystemAllocator.h>
#include <Localization/Loc.h>
#include <TestSupport/Test.h>
#include <ToolElements/Controls/SearchableComboBox.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Controls/ComboBox.h>
#include <UiFramework/Controls/EditableText.h>
#include <UiFramework/Controls/EditableTextBox.h>
#include <UiFramework/Controls/SearchBox.h>
#include <UiFramework/Layout/Overlay.h>
#include <UiFramework/Text/TextLabel.h>

// 검색 콤보 시험이다(Docs/Design/UiToolkit 41.1절 — UE SSearchableComboBox): 펼치면 검색 상자에
// 초점, 친 글자로 거르기(대소문자 무시), 거른 첫 항목 강조, ↓·Enter로 원본 번호 고름, 다시 펼치면
// 거르기 비움.
namespace rocks::ui {

namespace {

// 글자를 한 자씩 친다(편집기 입력 — 바뀜 알림이 간다).
bool TypeComboSearch(Application& app, StringView text) noexcept {
    for (const char c : text) {
        if (!app.RouteKey(0, input::InputEvent::Text(static_cast<uint32>(c)))) {
            return false;
        }
    }

    return true;
}

} // namespace

TEST(ToolElements_SearchableComboBoxTypingFiltersAndKeysChoose) {
    SystemAllocator allocator;
    auto shaper = SharedPtr<test::ToolElementsTestShaper>::TryMake(allocator, allocator);
    auto root = SharedPtr<Overlay>::TryMake(allocator, allocator);
    REQUIRE(shaper && root);
    auto made =
        SharedPtr<SearchableComboBox>::TryMake(allocator, allocator, shaper.Value(), Platform{});
    REQUIRE(made);
    SearchableComboBox& combo = *made.Value();
    const StringView names[] = {"Box", "Capsule", "Sphere", "Cylinder", "Cone"};
    int32 chosen = -1;
    REQUIRE(combo.Construct(
        {.options = names,
         .selected = 0,
         .onSelectionChanged = Delegate<void(int32, SelectionCause)>::CreateLambda(
             [&chosen](int32 index, SelectionCause) noexcept { chosen = index; })}));
    REQUIRE(root.Value()->TryAddChild(made.Value()));
    Application app(allocator);
    app.SetRoot(root.Value());
    const auto area = Geometry::Root({300, 300}, {});
    REQUIRE(app.UpdatePaintCache(area, 1));
    ComboBox& list = *combo.Combo();
    REQUIRE(list.OpenFocused(0));
    REQUIRE(app.UpdatePaintCache(area, 1));
    SearchBox* search = combo.Search();
    REQUIRE(search);
    // 펼치면 검색 상자에 초점이 간다.
    CHECK(app.GetFocus(0) && app.GetFocus(0)->IsWithin(*search));
    // 대문자로 쳐도 거른다(ASCII 대소문자 무시).
    REQUIRE(TypeComboSearch(app, "CY"));
    REQUIRE(app.UpdatePaintCache(area, 1));
    CHECK(combo.FilterText() == "CY");
    CHECK(list.IsOptionVisible(3) && !list.IsOptionVisible(1) && list.HighlightedIndex() == 3);
    // 지우고 "c"면 Capsule·Cylinder·Cone — ↓ 두 번은 Cone(원본 번호 4)이고 Enter가 고른다.
    search->Clear(0);
    REQUIRE(TypeComboSearch(app, "c"));
    REQUIRE(app.UpdatePaintCache(area, 1));
    REQUIRE(app.RouteKey(0, input::InputEvent::KeyDown(input::Key::Down)));
    REQUIRE(app.RouteKey(0, input::InputEvent::KeyDown(input::Key::Down)));
    CHECK(list.HighlightedIndex() == 4);
    REQUIRE(app.RouteKey(0, input::InputEvent::KeyDown(input::Key::Enter)));
    CHECK(chosen == 4 && list.SelectedIndex() == 4 && !list.IsOpen());
    // 다시 펼치면 거르기가 비어 모든 항목이 보인다.
    REQUIRE(list.OpenFocused(0));
    REQUIRE(app.UpdatePaintCache(area, 1));
    CHECK(combo.FilterText().IsEmpty() && list.IsOptionVisible(0) && list.IsOptionVisible(2));
    app.SetRoot({});
}

// 고름이 없으면 머리에 emptyText를 보이고, 고르면 항목 글자로 바뀐다(TextComboBox와 같다).
TEST(ToolElements_SearchableComboBoxShowsEmptyTextWithoutASelection) {
    SystemAllocator allocator;
    auto shaper = SharedPtr<test::ToolElementsTestShaper>::TryMake(allocator, allocator);
    REQUIRE(shaper);
    auto made =
        SharedPtr<SearchableComboBox>::TryMake(allocator, allocator, shaper.Value(), Platform{});
    REQUIRE(made);
    SearchableComboBox& combo = *made.Value();
    CHECK(combo.SetEmptyText(Invariant("Early")).Error() == ErrorCode::NotReady);
    const StringView names[] = {"Box", "Capsule"};
    REQUIRE(combo.Construct({.options = names, .emptyText = Invariant("Multiple Values")}));
    const auto header = [&combo]() noexcept {
        const auto* label = combo.Combo()->ChildCount() > 0
                                ? ElementCast<TextLabel>(combo.Combo()->ChildAt(0))
                                : nullptr;
        return label != nullptr ? label->GetText() : StringView{};
    };
    CHECK(header() == "Multiple Values");
    REQUIRE(combo.SetEmptyText(Invariant("English")));
    CHECK(header() == "English");
    REQUIRE(combo.SetOptions(names, 1));
    CHECK(header() == "Capsule");
    REQUIRE(combo.SetOptions(names, -1));
    CHECK(header() == "English");
}

// 머리 글자와 고정 항목(Localization 8.4절 LZ19b — UE SCulturePickerCombo): 목록은 이름, 머리는
// headers(빈 글자면 이름)다. 고정 항목은 검색해도 보이지만 강조는 이름이 맞는 항목이고, 맞는 것이
// 없으면 Enter가 아무것도 고르지 않는다.
TEST(ToolElements_SearchableComboBoxHeadersAndPinnedOptions) {
    SystemAllocator allocator;
    auto shaper = SharedPtr<test::ToolElementsTestShaper>::TryMake(allocator, allocator);
    auto root = SharedPtr<Overlay>::TryMake(allocator, allocator);
    REQUIRE(shaper && root);
    auto made =
        SharedPtr<SearchableComboBox>::TryMake(allocator, allocator, shaper.Value(), Platform{});
    REQUIRE(made);
    SearchableComboBox& combo = *made.Value();
    const StringView names[] = {"None", "Korean [\uD55C\uAD6D\uC5B4]", "English"};
    const StringView headers[] = {"None", "Korean", ""};
    const StringView shortHeaders[] = {"None", "Korean"};
    CHECK(combo.SetOptions({.names = names}).Error() == ErrorCode::NotReady);
    CHECK(combo.Construct({.options = names, .headers = shortHeaders}).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(combo.Construct({.options = names, .pinned = 4}).Error() == ErrorCode::InvalidArgument);
    int32 changes = 0;
    REQUIRE(
        combo.Construct({.options = names,
                         .selected = 1,
                         .headers = headers,
                         .pinned = 1,
                         .onSelectionChanged = Delegate<void(int32, SelectionCause)>::CreateLambda(
                             [&changes](int32, SelectionCause) noexcept { ++changes; })}));
    REQUIRE(root.Value()->TryAddChild(made.Value()));
    Application app(allocator);
    app.SetRoot(root.Value());
    const auto area = Geometry::Root({300, 300}, {});
    REQUIRE(app.UpdatePaintCache(area, 1));
    ComboBox& list = *combo.Combo();
    const auto header = [&list]() noexcept {
        const auto* label =
            list.ChildCount() > 0 ? ElementCast<TextLabel>(list.ChildAt(0)) : nullptr;
        return label != nullptr ? label->GetText() : StringView{};
    };
    CHECK(header() == "Korean" && combo.PinnedCount() == 1u);
    CHECK(combo.OptionAt(1) == names[1] && combo.HeaderAt(1) == "Korean");
    CHECK(combo.HeaderAt(2) == "English" && combo.HeaderAt(3).IsEmpty());

    REQUIRE(list.OpenFocused(0));
    REQUIRE(app.UpdatePaintCache(area, 1));
    // 공백뿐인 검색은 빈 검색이다(선택 강조 그대로 — 고정 항목으로 옮기지 않는다).
    REQUIRE(TypeComboSearch(app, " "));
    REQUIRE(app.UpdatePaintCache(area, 1));
    CHECK(list.IsOptionVisible(2) && list.HighlightedIndex() == 1);
    REQUIRE(TypeComboSearch(app, "eng"));
    REQUIRE(app.UpdatePaintCache(area, 1));
    CHECK(list.IsOptionVisible(0) && !list.IsOptionVisible(1) && list.IsOptionVisible(2));
    CHECK(list.HighlightedIndex() == 2);
    // 맞는 이름이 없으면 고정 항목만 보이고 강조가 없다.
    REQUIRE(TypeComboSearch(app, "zzz"));
    REQUIRE(app.UpdatePaintCache(area, 1));
    CHECK(list.IsOptionVisible(0) && !list.IsOptionVisible(2) && list.HighlightedIndex() == -1);
    REQUIRE(app.RouteKey(0, input::InputEvent::KeyDown(input::Key::Enter)));
    CHECK(changes == 0 && list.SelectedIndex() == 1 && list.IsOpen());
    // 아래 키로 고정 항목에 갈 수 있고, 이름이 맞으면 고정 항목도 강조한다.
    REQUIRE(app.RouteKey(0, input::InputEvent::KeyDown(input::Key::Down)));
    CHECK(list.HighlightedIndex() == 0);
    REQUIRE(combo.Search());
    combo.Search()->Clear(0);
    REQUIRE(TypeComboSearch(app, "none"));
    REQUIRE(app.UpdatePaintCache(area, 1));
    CHECK(list.HighlightedIndex() == 0);
    REQUIRE(app.RouteKey(0, input::InputEvent::KeyDown(input::Key::Enter)));
    CHECK(changes == 1 && list.SelectedIndex() == 0 && header() == "None");

    // 빈 머리 글자는 이름이고, 잘못된 항목은 아무것도 바꾸지 않는다.
    REQUIRE(combo.SetOptions({.names = names, .headers = headers, .pinned = 1, .selected = 2}));
    CHECK(header() == "English");
    CHECK(combo.SetOptions({.names = names, .headers = shortHeaders}).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(combo.SetOptions({.names = names, .pinned = 4}).Error() == ErrorCode::InvalidArgument);
    CHECK(combo.PinnedCount() == 1u && combo.HeaderAt(1) == "Korean" && header() == "English");
    // 머리 글자·고정 항목이 없는 꼴은 둘을 비운다.
    REQUIRE(combo.SetOptions(names, 1));
    CHECK(combo.PinnedCount() == 0u && header() == names[1]);
    app.SetRoot({});
}

TEST(ToolElements_SearchableComboBoxMouseOpenFocusesSearchAndMatchesWords) {
    SystemAllocator allocator;
    auto shaper = SharedPtr<test::ToolElementsTestShaper>::TryMake(allocator, allocator);
    auto root = SharedPtr<Overlay>::TryMake(allocator, allocator);
    REQUIRE(shaper && root);
    auto made =
        SharedPtr<SearchableComboBox>::TryMake(allocator, allocator, shaper.Value(), Platform{});
    REQUIRE(made);
    SearchableComboBox& combo = *made.Value();
    const StringView names[] = {"T_Rock_Albedo", "T_Rock_Normal", "T_Grass_Albedo", "T_Sand_Mask",
                                "T_Snow_Normal"};
    int32 chosen = -1;
    int32 changes = 0;
    REQUIRE(
        combo.Construct({.options = names,
                         .selected = 4,
                         .onSelectionChanged = Delegate<void(int32, SelectionCause)>::CreateLambda(
                             [&](int32 index, SelectionCause) noexcept {
                                 chosen = index;
                                 ++changes;
                             })}));
    REQUIRE(root.Value()->TryAddChild(made.Value()));
    Application app(allocator);
    app.SetRoot(root.Value());
    const auto area = Geometry::Root({300, 300}, {});
    REQUIRE(app.UpdatePaintCache(area, 1));
    ComboBox& list = *combo.Combo();
    // 마우스로 펼쳐도 검색 상자에 초점이 간다(UE SetMenuContentWidgetToFocus).
    const auto bounds = list.GetGeometry().WindowBounds();
    REQUIRE(bounds);
    const Vec2 center = (bounds.Value().min + bounds.Value().max) * 0.5f;
    REQUIRE(app.RoutePointer({PointerEventType::Down, center}));
    REQUIRE(app.RoutePointer({PointerEventType::Up, center}));
    REQUIRE(list.IsOpen());
    REQUIRE(app.UpdatePaintCache(area, 1));
    REQUIRE(combo.Search());
    CHECK(app.GetFocus(0) && app.GetFocus(0)->IsWithin(*combo.Search()));
    // 눌러서 연 초점은 Pointer다(외곽선 없음).
    CHECK(app.GetFocusCause(0) == FocusCause::Pointer);
    // 선택(4)이 보이는 채로 거르면 강조는 거른 첫 항목이다: "normal" → 1·4 중 1.
    REQUIRE(TypeComboSearch(app, "normal"));
    REQUIRE(app.UpdatePaintCache(area, 1));
    CHECK(list.HighlightedIndex() == 1 && list.IsOptionVisible(4));
    // 공백으로 나눈 낱말은 모두 들어 있어야 한다: "rock alb" → 0만.
    combo.Search()->Clear(0);
    REQUIRE(TypeComboSearch(app, "rock alb"));
    REQUIRE(app.UpdatePaintCache(area, 1));
    CHECK(list.IsOptionVisible(0) && !list.IsOptionVisible(1) && !list.IsOptionVisible(2) &&
          list.HighlightedIndex() == 0);
    // 전각 공백(U+3000)도 낱말을 나눈다.
    combo.Search()->Clear(0);
    REQUIRE(TypeComboSearch(app, "rock"));
    REQUIRE(app.RouteKey(0, input::InputEvent::Text(0x3000)));
    REQUIRE(TypeComboSearch(app, "alb"));
    REQUIRE(app.UpdatePaintCache(area, 1));
    CHECK(list.IsOptionVisible(0) && !list.IsOptionVisible(1));
    // ↑는 맨 위에서 멈춘다. 지우고 "albedo" → 0·2, ↓·↑로 오간다.
    combo.Search()->Clear(0);
    REQUIRE(TypeComboSearch(app, "albedo"));
    REQUIRE(app.UpdatePaintCache(area, 1));
    REQUIRE(app.RouteKey(0, input::InputEvent::KeyDown(input::Key::Up)));
    CHECK(list.HighlightedIndex() == 0);
    REQUIRE(app.RouteKey(0, input::InputEvent::KeyDown(input::Key::Down)));
    CHECK(list.HighlightedIndex() == 2);
    REQUIRE(app.RouteKey(0, input::InputEvent::KeyDown(input::Key::Up)));
    CHECK(list.HighlightedIndex() == 0);
    // 맞는 항목이 없으면 강조가 없고 Enter는 아무것도 고르지 않는다(목록은 열린 채).
    REQUIRE(TypeComboSearch(app, "zzz"));
    REQUIRE(app.UpdatePaintCache(area, 1));
    CHECK(list.HighlightedIndex() == -1);
    REQUIRE(app.RouteKey(0, input::InputEvent::KeyDown(input::Key::Enter)));
    CHECK(changes == 0 && list.SelectedIndex() == 4 && list.IsOpen());
    // Escape는 닫고 선택은 그대로다.
    REQUIRE(app.RouteKey(0, input::InputEvent::KeyDown(input::Key::Escape)));
    CHECK(!list.IsOpen() && chosen == -1 && list.SelectedIndex() == 4);
    app.SetRoot({});
}

// 펼치기 직전 onOpening에서 SetOptions로 항목을 바꾸면 이번 목록이 새 항목이다(사건 없음). 범위 밖
// 고름은 InvalidArgument이고 항목은 그대로다.
TEST(ToolElements_SearchableComboBoxOpeningRefreshesOptions) {
    SystemAllocator allocator;
    auto shaper = SharedPtr<test::ToolElementsTestShaper>::TryMake(allocator, allocator);
    auto root = SharedPtr<Overlay>::TryMake(allocator, allocator);
    REQUIRE(shaper && root);
    auto made =
        SharedPtr<SearchableComboBox>::TryMake(allocator, allocator, shaper.Value(), Platform{});
    REQUIRE(made);
    SearchableComboBox& combo = *made.Value();
    const StringView first[] = {"None", "Door"};
    const StringView second[] = {"None", "Door", "Lamp"};
    int32 openings = 0;
    int32 changes = 0;
    REQUIRE(
        combo.Construct({.options = first,
                         .selected = 1,
                         .onSelectionChanged = Delegate<void(int32, SelectionCause)>::CreateLambda(
                             [&changes](int32, SelectionCause) noexcept { ++changes; }),
                         .onOpening = Delegate<void()>::CreateLambda([&]() noexcept {
                             ++openings;
                             CHECK(combo.SetOptions(second, 1).IsOk());
                         })}));
    REQUIRE(root.Value()->TryAddChild(made.Value()));
    Application app(allocator);
    app.SetRoot(root.Value());
    const auto area = Geometry::Root({300, 300}, {});
    REQUIRE(app.UpdatePaintCache(area, 1));
    CHECK(combo.OptionCount() == 2u);
    ComboBox& list = *combo.Combo();
    REQUIRE(list.OpenFocused(0));
    REQUIRE(app.UpdatePaintCache(area, 1));
    CHECK(openings == 1 && combo.OptionCount() == 3u && combo.OptionAt(2) == "Lamp");
    CHECK(list.IsOptionVisible(2) && list.SelectedIndex() == 1 && changes == 0);
    // "lamp"로 걸러 Enter면 새 항목(2)을 고른다.
    REQUIRE(TypeComboSearch(app, "lamp"));
    REQUIRE(app.UpdatePaintCache(area, 1));
    REQUIRE(app.RouteKey(0, input::InputEvent::KeyDown(input::Key::Enter)));
    CHECK(changes == 1 && list.SelectedIndex() == 2);
    CHECK(combo.SetOptions(first, 2).Error() == ErrorCode::InvalidArgument);
    CHECK(combo.OptionCount() == 3u);
    app.SetRoot({});
}

} // namespace rocks::ui
