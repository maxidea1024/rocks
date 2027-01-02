#pragma once

#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Text/String.h>
#include <Localization/TextContext.h>
#include <ToolElements/Filtering/FilterBarCategory.h>
#include <ToolElements/Filtering/FilterBarItem.h>
#include <ToolElements/Filtering/FilterBarMenuLayout.h>
#include <UiCore/Element.h>

namespace rocks::ui {

class Button;
class FilterChip;
class MenuAnchor;
class MenuBuilder;
struct MenuAction;
class TextShaper;
class WrapStack;

// 켤 수 있는 필터 칩 줄이다(Docs/Design/UiToolkit 41.1절 — UE SBasicFilterBar·SFilter).
// - 앞의 깔때기 아이콘 단추(툴팁 "Open the Add Filter Menu to add or manage filters.")는 필터
//   목록 메뉴를 연다: 맨 위 "Reset Filters"(칩을 모두 지움 — 칩이 없으면 쓸 수 없음), 그 아래 범주
//   묶음마다 체크 항목(고르면 칩을 더하고 켜며, 체크된 것을 고르면 칩을 지운다). 범주가 많으면
//   Args::menuLayout으로 하위 메뉴에 나눈다.
// - 칩은 색 띠 + 이름이다. 누르면 켬·끔(꺼진 칩은 흐리다), Ctrl+누름은 모두 켬, Alt+누름은 모두 끔,
//   두 번 누름은 이것만 켬, 가운데 단추는 지움이다.
// - 칩 문맥 메뉴(오른쪽 단추·Shift+F10): "Filter Options"(Remove: 이름, Enable Only This: 이름),
//   "Bulk Filter Options"(Enable All Filters, Disable All Filters, Remove All Filters, Remove All
//   But This: 이름).
// - 칩은 더한 순서로 받은 폭에서 줄바꿈해 놓인다. 칩 집합이나 켬이 바뀌면 onChanged다(같은 범주는
//   OR, 다른 범주는 AND — 판정은 앱 몫, UE FFilterCategory).
//
// 사용 예:
//   constexpr TextLiteral typeCategory = Loc("Assets.Filter.Type", "Type");
//   const FilterBarItem items[] = {
//       {Loc("Assets.Filter.Mesh", "Mesh"), typeCategory, ThemeSlot::AccentBlue}, ...};
//   auto bar = SharedPtr<FilterBar>::TryMake(allocator, allocator, shaper);
//   auto built = bar.Value()->Construct({.filters = items, .onChanged = ...});
//   if (bar.Value()->IsEnabled(0)) { ... }
//
// 수명: allocator·shaper는 막대보다 오래 산다. 메뉴·칩 delegate는 막대를 가리키며 막대와 함께
// 사라진다.
class ROCKS_TOOLELEMENTS_API FilterBar final : public Element {
    ROCKS_UI_ELEMENT(FilterBar, Element)

public:
    struct Args {
        // 필터 목록이다(이름·범주는 복제해 쥔다 — 빈 이름은 InvalidArgument).
        Span<const FilterBarItem> filters{};
        // 0이면 NormalFontSize다.
        float fontSize = 0;
        // 참이면 추가 단추를 칩 줄에 넣지 않는다. 호출자가 DetachedAddButton을 다른 자리(보통 검색
        // 상자 왼쪽)에 놓는다. 칩이 하나도 없으면 막대의 높이는 0이다.
        bool detachAddButton = false;
        // 추가 메뉴에서 범주를 놓는 모양이다.
        FilterBarMenuLayout menuLayout = FilterBarMenuLayout::Sections;
        // 범주의 설명과 아이콘이다(복제해 쥔다).
        Span<const FilterBarCategory> categories{};
        // SubMenus에서 하위 메뉴 대신 맨 위에 펼칠 타입 범주다(UE CategoryToExpand). 그 범주에 타입
        // 필터가 없으면 펼치지 않는다.
        Text expandedCategory{};
        // 칩 집합·켬이 바뀐 직후 동기로 부른다. 콜백 안에서 막대를 바꿔도 된다(다시 알린다).
        Delegate<void()> onChanged{};
    };

    FilterBar(Allocator& allocator, SharedPtr<TextShaper> shaper) noexcept;
    // 줄 밖에 놓인 추가 단추의 메뉴를 닫고 막대와 끊는다.
    ~FilterBar() noexcept override;

    // 단추·메뉴 자리를 만든다. 한 번만 부른다(AlreadyExists). 글꼴 크기가 음수·비유한이면
    // InvalidArgument, shaper가 없으면 NotReady다.
    Result<void> Construct(Args&& args) noexcept;
    usize FilterCount() const noexcept;
    // 칩을 더한다(이미 있으면 켬만 바꾼다). 범위 밖은 InvalidArgument다.
    Result<void> AddFilter(usize index, bool enabled = true) noexcept;
    // 칩을 지운다(없으면 NotFound — 줄에서 떼지 못하면 Error 로그와 NotFound, 상태는 그대로).
    Result<void> RemoveFilter(usize index) noexcept;
    // 칩 켬·끔이다(칩이 없으면 NotFound).
    Result<void> SetFilterEnabled(usize index, bool enabled) noexcept;
    // 이 칩만 켜고 나머지는 끈다(UE EnableOnly — 칩이 없으면 NotFound).
    Result<void> EnableOnly(usize index) noexcept;
    void EnableAll() noexcept;
    void DisableAll() noexcept;
    // 칩을 모두 지운다(UE RemoveAllFilters·Reset Filters). 떼지 못한 칩은 Error 로그와 함께 남는다.
    void RemoveAll() noexcept;
    // 이 칩만 남긴다(UE RemoveAllButThis — 칩이 없으면 NotFound).
    Result<void> RemoveAllBut(usize index) noexcept;
    bool HasAnyFilters() const noexcept;
    bool IsAdded(usize index) const noexcept;
    bool IsEnabled(usize index) const noexcept;
    // detachAddButton으로 만든 막대의 추가 단추다(UE MakeAddFilterButton). 줄에 넣은 막대와
    // Construct 전에는 null이다. 막대가 먼저 사라지면 단추는 눌러도 메뉴를 열지 않는다.
    //
    // 사용 예(검색 줄 맨 앞에 단추, 그 아래 줄에 칩):
    //   (void)bar->Construct({.filters = items, .detachAddButton = true});
    //   (void)searchRow->TryAddSlot(bar->DetachedAddButton(), {});
    //   (void)searchRow->TryAddSlot(searchBox, {.before = 2});
    //   (void)column->TryAddSlot(searchRow, {});
    //   (void)column->TryAddSlot(bar, {});
    SharedPtr<MenuAnchor> DetachedAddButton() const noexcept;
    // 시험·자동화: 추가 단추, 칩(없으면 nullptr), 칩 문맥 메뉴 자리.
    MenuAnchor* AddButton() const noexcept;
    Button* Chip(usize index) const noexcept;
    MenuAnchor* ChipMenu() const noexcept;

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const Geometry& geometry) noexcept override;

protected:
    // 칩·줄 사이, 띠·글자 사이, 칩 안 여백을 테마 키로 다시 넣는다(Docs/Design/UiToolkit 42.7절
    // UWS3b1 — 있는 칩마다, 다 넣었을 때만 기억한다).
    void ApplyStyles(const UiHostServices& host) noexcept override;

private:
    struct Entry {
        Text name;
        Text category;
        Text toolTip;
        VectorImageKey icon{};
        ThemeSlot color = ThemeSlot::Primary;
        SharedPtr<FilterChip> chip;
        // 칩 안 이름 글자다(띠와의 간격을 다시 넣는다 — 부모는 칩 안 가로 줄).
        SharedPtr<Element> label;
        bool enabled = false;
    };

    // 추가 메뉴의 범주 하나다. 같은 이름이라도 타입 필터와 나머지는 따로다.
    struct Category {
        explicit Category(Allocator& allocator) noexcept : items(allocator) {
        }

        Text name;
        Text toolTip;
        VectorImageKey icon{};
        bool isType = false;
        // 필터 번호다(더한 순서).
        Array<usize> items;
    };

    // item을 name 범주에 넣는다. 범주가 없으면 만든다.
    Result<void> AddToCategory(const Text& name, bool isType, usize item,
                               Span<const FilterBarCategory> details) noexcept;
    // 이 창의 문구 문맥이다(이름순 정렬). 트리 밖이면 원문이다.
    TextContextSnapshot MenuTextContext() const noexcept;
    void AddFilterRow(MenuBuilder& menu, usize index) noexcept;
    // 범주 전체를 켜고 끄는 항목의 동작이다. 일부만 더해졌으면 미정으로 보인다.
    MenuAction MakeCategoryAction(usize category) noexcept;
    void AddCategorySubMenu(MenuBuilder& menu, usize category) noexcept;
    Result<void> AddSubMenuSections(MenuBuilder& menu) noexcept;
    usize AddedCount(const Category& category) const noexcept;
    // 범주의 필터를 모두 더하거나 지우고 한 번 알린다(UE FilterByTypeCategory).
    Result<void> ToggleCategory(usize category) noexcept;
    Result<void> AttachChip(usize index, bool enabled) noexcept;
    Result<SharedPtr<FilterChip>> MakeChip(usize index) noexcept;
    Result<SharedPtr<Element>> MakeAddMenu() noexcept;
    Result<SharedPtr<Element>> MakeChipMenu() noexcept;
    void OpenChipMenu(usize index, Vec2 chipLocal, uint32 user, FocusCause cause) noexcept;
    // 칩을 줄에서 뗀다(떼지 못하면 Error 로그와 거짓).
    bool DetachChip(Entry& entry) noexcept;
    // 모든 칩의 켬을 enabled로 맞춘다(바뀐 것이 있으면 참).
    bool SetAllEnabled(bool enabled) noexcept;
    void ApplyChipLook(Entry& entry) noexcept;
    void Changed() noexcept;

    Allocator& allocator_;
    SharedPtr<TextShaper> shaper_;
    Array<Entry> entries_;
    Array<Category> categories_;
    FilterBarMenuLayout menuLayout_ = FilterBarMenuLayout::Sections;
    Text expandedCategory_;
    float fontSize_ = 0;
    // 테마 키에서 푼 여백이다(만들 때 기본 단계 값 — Construct·ApplyStyles가 읽는다).
    float spacing_;
    float chipLabelGap_;
    Vec4 chipPadding_;
    Delegate<void()> changed_;
    SharedPtr<WrapStack> row_;
    SharedPtr<MenuAnchor> addButton_;
    bool isAddButtonDetached_ = false;
    SharedPtr<MenuAnchor> chipMenu_;
    // 문맥 메뉴가 가리키는 칩 번호다.
    usize menuChip_ = 0;
};

} // namespace rocks::ui
