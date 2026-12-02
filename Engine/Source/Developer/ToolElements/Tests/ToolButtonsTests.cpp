#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiCore/Styles/CoreStyles.h>
#include <ToolElements/Controls/ActionButton.h>
#include <ToolElements/Controls/NoticeBox.h>
#include <UiFramework/Layout/SizeBox.h>
#include <UiFramework/Tests/BasicsBench.h>

// 동작 버튼·알림 상자 시험이다(Docs/Design/UiToolkit 31장 UW4c1·UW4c2 — RocksStrata 5장으로
// EditorBasicsTests에서 옮김).

namespace rocks::ui {

namespace {

constexpr float ToolButtonFontSize = 8;

} // namespace

// 알림 상자: 크기는 여백 16·아이콘 24·간격 16·글자·내용이고, 내용은 오른쪽 끝, 종류는 바꿀 수 있다.
TEST(ToolElements_NoticeBoxLaysOutIconTextAndContent) {
    BasicsBench bench;
    bench.shaper = MakeShaper(bench.allocator);
    auto notice = SharedPtr<NoticeBox>::TryMake(bench.allocator, bench.allocator, bench.shaper);
    auto content = SharedPtr<SizeBox>::TryMake(bench.allocator, bench.allocator);
    REQUIRE(bench.shaper && notice && content);
    REQUIRE(content.Value()->SetWidthOverride(30));
    REQUIRE(content.Value()->SetHeightOverride(20));
    REQUIRE(notice.Value()->Initialize({.kind = NoticeKind::Error,
                                        .message = "Failed",
                                        .content = content.Value(),
                                        .autoWrap = false,
                                        .fontSize = ToolButtonFontSize}));
    REQUIRE(bench.Make(notice.Value()));
    const Geometry& box = notice.Value()->GetGeometry();
    const Geometry& placed = content.Value()->GetGeometry();
    CHECK(box.size.y >= NoticeBoxPadding * 2 + icons::Icon24.y);
    CHECK(placed.render.tx - box.render.tx == box.size.x - NoticeBoxPadding - 30);
    CHECK(notice.Value()->Kind() == NoticeKind::Error && notice.Value()->Message() == "Failed");
    REQUIRE(notice.Value()->SetKind(NoticeKind::Info));
    CHECK(notice.Value()->Kind() == NoticeKind::Info);
}

// 누름 콜백이 있으면 누름 버튼, 없으면 메뉴를 여는 콤보다. 둘 다 없으면 거부한다. 비활성이면 누르지
// 않는다. Simple 아이콘 전용은 SimpleButtonStyle이다.
TEST(ToolElements_ActionButtonClicksOrOpensMenu) {
    BasicsBench bench;
    bench.shaper = MakeShaper(bench.allocator);
    REQUIRE(bench.shaper);
    auto none = SharedPtr<ActionButton>::TryMake(bench.allocator, bench.allocator, bench.shaper);
    REQUIRE(none);
    CHECK(none.Value()->Initialize({.text = "Nothing"}).Error() == ErrorCode::InvalidArgument);

    auto add = SharedPtr<ActionButton>::TryMake(bench.allocator, bench.allocator, bench.shaper);
    auto menu = SharedPtr<SizeBox>::TryMake(bench.allocator, bench.allocator);
    REQUIRE(add && menu && menu.Value()->SetWidthOverride(40) &&
            menu.Value()->SetHeightOverride(20));
    REQUIRE(add.Value()->Initialize(
        {.kind = ActionButtonKind::Positive,
         .text = "Add",
         .makeMenu = MenuAnchor::MenuFactory::CreateLambda([menu = menu.Value()]() noexcept {
             return Result<SharedPtr<Element>>::Success(SharedPtr<Element>(menu));
         }),
         .fontSize = ToolButtonFontSize}));
    CHECK(add.Value()->IsCombo() && add.Value()->Icon() != nullptr);
    CHECK(add.Value()->GetText() == "Add");
    REQUIRE(bench.Make(add.Value()));
    const Vec2 at = BasicsBench::Center(*add.Value());
    REQUIRE(bench.Pointer(PointerEventType::Down, at));
    REQUIRE(bench.Pointer(PointerEventType::Up, at));
    CHECK(add.Value()->IsOpen());
    add.Value()->Close();

    uint32 clicks = 0;
    auto save = SharedPtr<ActionButton>::TryMake(bench.allocator, bench.allocator, bench.shaper);
    REQUIRE(save);
    REQUIRE(save.Value()->Initialize(
        {.kind = ActionButtonKind::Primary,
         .text = "Save",
         .onClicked = Delegate<void()>::CreateLambda([&clicks]() noexcept { ++clicks; }),
         .fontSize = ToolButtonFontSize}));
    CHECK(!save.Value()->IsCombo() && save.Value()->Icon() == nullptr);
    CHECK(save.Value()->GetStyle() == PrimaryButtonStyle());
    REQUIRE(bench.host->TryAddChild(save.Value()));
    REQUIRE(bench.Frame());
    const Vec2 saveAt = BasicsBench::Center(*save.Value());
    REQUIRE(bench.Pointer(PointerEventType::Down, saveAt));
    REQUIRE(bench.Pointer(PointerEventType::Up, saveAt));
    CHECK(clicks == 1 && !save.Value()->IsOpen());
    save.Value()->SetEnabled(false);
    REQUIRE(bench.Frame());
    REQUIRE(bench.Pointer(PointerEventType::Down, saveAt));
    REQUIRE(bench.Pointer(PointerEventType::Up, saveAt));
    CHECK(clicks == 1);

    auto icon = SharedPtr<ActionButton>::TryMake(bench.allocator, bench.allocator, bench.shaper);
    REQUIRE(icon);
    REQUIRE(
        icon.Value()->Initialize({.kind = ActionButtonKind::Simple,
                                  .icon = icons::Search,
                                  .onClicked = Delegate<void()>::CreateLambda([]() noexcept {})}));
    CHECK(icon.Value()->GetStyle() == SimpleButtonStyle());
    CHECK(icon.Value()->Label()->GetVisibility() == Visibility::Collapsed);
}

// 동작 버튼: Simple 아이콘 버튼에 글자를 주면 아이콘·글자 간격과 글자 버튼 여백으로 바뀐다. Simple
// 콤보는 SimpleComboButton 스타일이다.
TEST(ToolElements_ActionButtonReappliesLookOnText) {
    SystemAllocator allocator;
    auto shaper = MakeShaper(allocator);
    auto simple = SharedPtr<ActionButton>::TryMake(allocator, allocator, shaper);
    auto combo = SharedPtr<ActionButton>::TryMake(allocator, allocator, shaper);
    REQUIRE(shaper && simple && combo);
    REQUIRE(simple.Value()->Initialize(
        {.kind = ActionButtonKind::Simple,
         .icon = icons::Search,
         .onClicked = Delegate<void()>::CreateLambda([]() noexcept {})}));
    CHECK(simple.Value()->GetStyle() == SimpleButtonStyle());
    REQUIRE(simple.Value()->SetText("Browse"));
    CHECK(simple.Value()->GetStyle() == SimpleLabelButtonStyle());
    CHECK(simple.Value()->Label()->GetVisibility() != Visibility::Collapsed);
    REQUIRE(combo.Value()->Initialize(
        {.kind = ActionButtonKind::Simple,
         .text = "Options",
         .makeMenu = MenuAnchor::MenuFactory::CreateLambda(
             []() noexcept { return Result<SharedPtr<Element>>::Failure(ErrorCode::NotFound); })}));
    CHECK(combo.Value()->GetStyle() == DefaultSimpleComboButtonStyle().button);
}

} // namespace rocks::ui
