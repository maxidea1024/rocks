#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Application/Application.h>
#include <UiCore/Styles/ActionButtonStyle.h>
#include <ToolElements/Controls/ActionButton.h>
#include <ToolElements/Controls/NoticeBox.h>
#include <UiCore/StyleRegistry.h>
#include <UiCore/StyleSet.h>
#include <UiFramework/Layout/SizeBox.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiFramework/Text/TextLabel.h>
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
                                        .message = Invariant("Failed"),
                                        .content = content.Value(),
                                        .autoWrap = false,
                                        .fontSize = ToolButtonFontSize}));
    REQUIRE(bench.Make(notice.Value()));
    const Geometry& box = notice.Value()->GetGeometry();
    const Geometry& placed = content.Value()->GetGeometry();
    CHECK(box.size.y >= DefaultNoticeBoxStyle().padding * 2 + icons::Icon24.y);
    CHECK(placed.render.tx - box.render.tx == box.size.x - DefaultNoticeBoxStyle().padding - 30);
    CHECK(notice.Value()->Kind() == NoticeKind::Error && notice.Value()->Message() == "Failed");
    REQUIRE(notice.Value()->SetMessage(Invariant("Saved")));
    CHECK(notice.Value()->Message() == "Saved");
    REQUIRE(notice.Value()->SetMessage(Text()));
    CHECK(notice.Value()->Message().IsEmpty());
    REQUIRE(notice.Value()->SetKind(NoticeKind::Info));
    CHECK(notice.Value()->Kind() == NoticeKind::Info);

    // 명시 스타일(31.10절)의 여백이 배치에 쓰이고, 잘못된 값은 거부한다.
    NoticeBoxStyle wide = DefaultNoticeBoxStyle();
    wide.padding = 24;
    REQUIRE(notice.Value()->SetStyle(wide));
    REQUIRE(bench.Frame());
    const Geometry& wider = notice.Value()->GetGeometry();
    CHECK(content.Value()->GetGeometry().render.tx - wider.render.tx == wider.size.x - 24 - 30);
    CHECK(notice.Value()->GetStyle() == wide);
    wide.outline = -1;
    CHECK(notice.Value()->SetStyle(wide).Error() == ErrorCode::InvalidArgument);

    // 작은 아이콘과 앞 여백(UE 새 프로젝트 창 (8,4,4,4)·아이콘 16)은 상자 높이와 너비를 줄이고
    // 늘린다.
    NoticeBoxStyle compact = DefaultNoticeBoxStyle();
    compact.padding = 4;
    compact.iconSize = 16;
    REQUIRE(notice.Value()->SetStyle(compact));
    REQUIRE(bench.Frame());
    const Vec2 narrow = notice.Value()->ComputeDesiredSize(1.0f);
    CHECK(narrow.y < DefaultNoticeBoxStyle().padding * 2 + icons::Icon24.y);
    compact.leadingInset = 4;
    REQUIRE(notice.Value()->SetStyle(compact));
    REQUIRE(bench.Frame());
    CHECK(notice.Value()->ComputeDesiredSize(1.0f).x == narrow.x + 4);

    // 뒤 여백은 너비를 늘리고 내용을 그만큼 안으로 당긴다.
    compact.trailingInset = 6;
    REQUIRE(notice.Value()->SetStyle(compact));
    REQUIRE(bench.Frame());
    CHECK(notice.Value()->ComputeDesiredSize(1.0f).x == narrow.x + 10);
    const Geometry& tight = notice.Value()->GetGeometry();
    CHECK(content.Value()->GetGeometry().render.tx - tight.render.tx == tight.size.x - 4 - 6 - 30);
    compact.trailingInset = -1;
    CHECK(notice.Value()->SetStyle(compact).Error() == ErrorCode::InvalidArgument);
    compact.trailingInset = 0;
    compact.iconSize = -1;
    CHECK(notice.Value()->SetStyle(compact).Error() == ErrorCode::InvalidArgument);
}

// 명시하지 않은 알림 상자는 활성 앱 스타일 "NoticeBox"를 받고(값이 바뀌면 다시), 명시 SetStyle은
// 그대로다(31.10절).
TEST(ToolElements_NoticeBoxUsesAppStyle) {
    BasicsBench bench;
    bench.shaper = MakeShaper(bench.allocator);
    auto registry = SharedPtr<StyleRegistry>::TryMake(bench.allocator, bench.allocator);
    auto core = SharedPtr<StyleSet>::TryMake(bench.allocator, bench.allocator);
    auto editor = SharedPtr<StyleSet>::TryMake(bench.allocator, bench.allocator);
    auto root = SharedPtr<VerticalStack>::TryMake(bench.allocator, bench.allocator);
    auto loose = SharedPtr<NoticeBox>::TryMake(bench.allocator, bench.allocator, bench.shaper);
    auto pinned = SharedPtr<NoticeBox>::TryMake(bench.allocator, bench.allocator, bench.shaper);
    REQUIRE(bench.shaper && registry && core && editor && root && loose && pinned);
    REQUIRE(AddCoreStyles(*core.Value()));
    REQUIRE(editor.Value()->SetParentName(CoreStyleName));
    REQUIRE(registry.Value()->Register(CoreStyleName, core.Value()));
    REQUIRE(registry.Value()->Register(EditorStyleName, editor.Value()));
    bench.app.SetStyleRegistry(registry.Value());
    REQUIRE(bench.app.SetAppStyle(EditorStyleName));
    REQUIRE(
        loose.Value()->Initialize({.message = Invariant("Free"), .fontSize = ToolButtonFontSize}));
    REQUIRE(pinned.Value()->Initialize(
        {.message = Invariant("Pinned"), .fontSize = ToolButtonFontSize}));
    NoticeBoxStyle own = DefaultNoticeBoxStyle();
    own.iconGap = 4;
    REQUIRE(pinned.Value()->SetStyle(own));
    REQUIRE(root.Value()->TryAddSlot(loose.Value(), {}));
    REQUIRE(root.Value()->TryAddSlot(pinned.Value(), {}));
    REQUIRE(bench.Make(root.Value()));
    CHECK(loose.Value()->GetStyle() == DefaultNoticeBoxStyle());
    NoticeBoxStyle app = DefaultNoticeBoxStyle();
    app.padding = 8;
    app.cornerRadius = 2;
    REQUIRE(editor.Value()->Set<NoticeBoxStyle>("NoticeBox", app));
    REQUIRE(bench.Frame());
    CHECK(loose.Value()->GetStyle() == app);
    CHECK(pinned.Value()->GetStyle() == own);
}

// 누름 콜백이 있으면 누름 버튼, 없으면 메뉴를 여는 콤보다. 둘 다 없으면 거부한다. 비활성이면 누르지
// 않는다. Simple 아이콘 전용은 SimpleButtonStyle이다.
TEST(ToolElements_ActionButtonClicksOrOpensMenu) {
    BasicsBench bench;
    bench.shaper = MakeShaper(bench.allocator);
    REQUIRE(bench.shaper);
    auto none = SharedPtr<ActionButton>::TryMake(bench.allocator, bench.allocator, bench.shaper);
    REQUIRE(none);
    CHECK(none.Value()->Initialize({.text = Text::FromValue("Nothing")}).Error() ==
          ErrorCode::InvalidArgument);

    auto add = SharedPtr<ActionButton>::TryMake(bench.allocator, bench.allocator, bench.shaper);
    auto menu = SharedPtr<SizeBox>::TryMake(bench.allocator, bench.allocator);
    REQUIRE(add && menu && menu.Value()->SetWidthOverride(40) &&
            menu.Value()->SetHeightOverride(20));
    REQUIRE(add.Value()->Initialize(
        {.kind = ActionButtonKind::Positive,
         .text = Text::FromValue("Add"),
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
         .text = Text::FromValue("Save"),
         .onClicked = Delegate<void()>::CreateLambda([&clicks]() noexcept { ++clicks; }),
         .fontSize = ToolButtonFontSize}));
    CHECK(!save.Value()->IsCombo() && save.Value()->Icon() == nullptr);
    CHECK(save.Value()->GetStyle() == PrimaryIconButtonStyle());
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

    // 아이콘만 바뀐다. 아이콘 없이 만든 버튼과 만들기 전에는 바꿀 것이 없다.
    REQUIRE(icon.Value()->Icon() != nullptr && icon.Value()->Icon()->GetStyleBrush());
    const StyleBrush before = *icon.Value()->Icon()->GetStyleBrush();
    REQUIRE(icon.Value()->SetIcon(icons::Lock));
    REQUIRE(icon.Value()->Icon()->GetStyleBrush());
    CHECK(!(*icon.Value()->Icon()->GetStyleBrush() == before));
    REQUIRE(icon.Value()->SetIcon(icons::Search));
    REQUIRE(icon.Value()->Icon()->GetStyleBrush());
    CHECK(*icon.Value()->Icon()->GetStyleBrush() == before);
    CHECK(save.Value()->SetIcon(icons::Lock).Error() == ErrorCode::InvalidArgument);
    CHECK(none.Value()->SetIcon(icons::Lock).Error() == ErrorCode::NotReady);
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
    REQUIRE(simple.Value()->SetText(Text::FromValue("Browse")));
    CHECK(simple.Value()->GetStyle() == SimpleLabelButtonStyle());
    CHECK(simple.Value()->Label()->GetVisibility() != Visibility::Collapsed);
    REQUIRE(combo.Value()->Initialize(
        {.kind = ActionButtonKind::Simple,
         .text = Text::FromValue("Options"),
         .makeMenu = MenuAnchor::MenuFactory::CreateLambda(
             []() noexcept { return Result<SharedPtr<Element>>::Failure(ErrorCode::NotFound); })}));
    CHECK(combo.Value()->GetStyle() == DefaultSimpleComboButtonStyle().button);
}

// 동작 버튼은 활성 종류 항목(EditorStyle)을 따른다(Docs/Design/UiToolkit 42.7절 UWS3c3a): 항목을
// 바꾸면 단추·내용 여백·맞춤이 다음 프레임에 바뀐다.
TEST(ToolElements_ActionButtonFollowsRegisteredKindStyle) {
    SystemAllocator allocator;
    auto shaper = MakeShaper(allocator);
    auto registry = CreateStandardStyleRegistry(allocator);
    auto positive = SharedPtr<ActionButton>::TryMake(allocator, allocator, shaper);
    REQUIRE(shaper && registry && positive);
    StyleSet* editor = registry.Value()->FindSet(EditorStyleName).Get();
    REQUIRE(editor && editor->Find<ActionButtonStyle>(PositiveActionButtonStyleName));
    REQUIRE(positive.Value()->Initialize(
        {.kind = ActionButtonKind::Positive,
         .text = Text::FromValue("Add"),
         .onClicked = Delegate<void()>::CreateLambda([]() noexcept {})}));
    Application app(allocator);
    app.SetStyleRegistry(registry.Value());
    REQUIRE(app.SetAppStyle(EditorStyleName));
    app.SetRoot(positive.Value());
    const Geometry viewport = Geometry::Root({200, 40}, {});
    app.BeginFrame();
    REQUIRE(app.UpdatePaintCache(viewport, 1));
    const ActionButtonStyle& registered =
        *editor->Find<ActionButtonStyle>(PositiveActionButtonStyleName);
    CHECK(positive.Value()->GetStyle() == registered.iconButton);
    CHECK(positive.Value()->ContentPadding() == registered.contentPadding);

    ActionButtonStyle changed = registered;
    changed.iconButton = PrimaryButtonStyle();
    changed.contentPadding = {7, 2, 7, 2};
    REQUIRE(editor->Set<ActionButtonStyle>(PositiveActionButtonStyleName, changed));
    app.BeginFrame();
    REQUIRE(app.UpdatePaintCache(viewport, 1));
    CHECK(positive.Value()->GetStyle() == PrimaryButtonStyle());
    CHECK(positive.Value()->ContentPadding() == Vec4(7, 2, 7, 2));
    app.SetRoot({});
}

// Simple 종류와 글자 크기도 활성 종류 항목을 따른다(42.7절 UWS3c3a 리뷰 반영): 글자 없는 Simple은
// textlessButton과 그 세로 여백, Simple 콤보는 comboContentPadding과 내림 화살표, 글자 크기를
// 인자로 주지 않은 단추는 항목 글자 크기로 다시 묶인다(원본 묶음 유지).
TEST(ToolElements_ActionButtonSimpleKindsAndTextSizeFollowTheme) {
    SystemAllocator allocator;
    auto shaper = MakeShaper(allocator);
    auto registry = CreateStandardStyleRegistry(allocator);
    auto root = SharedPtr<VerticalStack>::TryMake(allocator, allocator);
    auto icon = SharedPtr<ActionButton>::TryMake(allocator, allocator, shaper);
    auto combo = SharedPtr<ActionButton>::TryMake(allocator, allocator, shaper);
    auto plain = SharedPtr<ActionButton>::TryMake(allocator, allocator, shaper);
    REQUIRE(shaper && registry && root && icon && combo && plain);
    StyleSet* editor = registry.Value()->FindSet(EditorStyleName).Get();
    REQUIRE(editor);
    REQUIRE(
        icon.Value()->Initialize({.kind = ActionButtonKind::Simple,
                                  .icon = icons::Search,
                                  .onClicked = Delegate<void()>::CreateLambda([]() noexcept {})}));
    REQUIRE(combo.Value()->Initialize(
        {.kind = ActionButtonKind::Simple,
         .text = Text::FromValue("Options"),
         .makeMenu = MenuAnchor::MenuFactory::CreateLambda(
             []() noexcept { return Result<SharedPtr<Element>>::Failure(ErrorCode::NotFound); }),
         .hasDownArrow = true}));
    REQUIRE(
        plain.Value()->Initialize({.text = Text::FromValue("Go"),
                                   .onClicked = Delegate<void()>::CreateLambda([]() noexcept {})}));
    REQUIRE(combo.Value()->DownArrow());
    REQUIRE(root.Value()->TryAddChild(icon.Value()));
    REQUIRE(root.Value()->TryAddChild(combo.Value()));
    REQUIRE(root.Value()->TryAddChild(plain.Value()));
    Application app(allocator);
    app.SetStyleRegistry(registry.Value());
    REQUIRE(app.SetAppStyle(EditorStyleName));
    app.SetRoot(root.Value());
    const Geometry viewport = Geometry::Root({300, 200}, {});
    app.BeginFrame();
    REQUIRE(app.UpdatePaintCache(viewport, 1));
    const float plainHeight = plain.Value()->Label()->GetDesiredSize().y;

    ActionButtonStyle simple = *editor->Find<ActionButtonStyle>(SimpleButtonStyleName);
    ButtonStyle textless = PrimaryButtonStyle();
    textless.normalPadding = {9, 6, 9, 6};
    simple.textlessButton = textless;
    simple.contentPadding = {4, 1, 4, 1};
    REQUIRE(editor->Set<ActionButtonStyle>(SimpleButtonStyleName, simple));
    ActionButtonStyle simpleCombo = *editor->Find<ActionButtonStyle>(SimpleComboButtonStyleName);
    simpleCombo.comboContentPadding = {5, 2, 5, 2};
    simpleCombo.comboButton.downArrow = StyleBrush::Color(ThemeSlot::Error);
    REQUIRE(editor->Set<ActionButtonStyle>(SimpleComboButtonStyleName, simpleCombo));
    ActionButtonStyle bigger = *editor->Find<ActionButtonStyle>(ActionButtonStyleName);
    bigger.text.font.size += 6;
    REQUIRE(editor->Set<ActionButtonStyle>(ActionButtonStyleName, bigger));
    app.BeginFrame();
    REQUIRE(app.UpdatePaintCache(viewport, 1));

    CHECK(icon.Value()->GetStyle() == textless);
    CHECK(icon.Value()->ContentPadding() == Vec4(4, 6, 4, 6));
    CHECK(combo.Value()->ContentPadding() == Vec4(5, 2, 5, 2));
    REQUIRE(combo.Value()->DownArrow()->GetStyleBrush());
    CHECK(*combo.Value()->DownArrow()->GetStyleBrush() == StyleBrush::Color(ThemeSlot::Error));
    CHECK(plain.Value()->Label()->GetDesiredSize().y > plainHeight);
    CHECK(plain.Value()->Label()->IsTextBound());
    CHECK(plain.Value()->GetText() == "Go");
    app.SetRoot({});
}

} // namespace rocks::ui
