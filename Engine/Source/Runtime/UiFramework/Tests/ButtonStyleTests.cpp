#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <UiFramework/Application/Application.h>
#include <UiCore/StyleRegistry.h>
#include <UiCore/StyleSet.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Controls/Button.h>

// 버튼 스타일 적용 시험이다(Docs/Design/UiToolkit 9.1절 UW3c — UE SButton). 상태별 brush·여백·
// 전경색, 색 곱, 전경색 상속과 캐시 재기록을 단언한다.

namespace rocks::ui {

namespace {

// 그릴 수 없는 대체 스타일이다(왼쪽 여백 음수).
const ButtonStyle& NegativePaddingButtonStyle() noexcept {
    static const ButtonStyle style = []() noexcept {
        ButtonStyle made = SimpleButtonStyle();
        made.normalPadding = {-1, 0, 0, 0};
        return made;
    }();
    return style;
}

// 처음에는 어느 집합에도 없는 테마 이름이다.
constexpr StringView LateButtonStyleName = "Test.LateButton";

// 보통·눌림 여백을 지운 스타일이다(ButtonThemePadding::Zero 기대값).
ButtonStyle WithoutPadding(ButtonStyle style) noexcept {
    style.normalPadding = {};
    style.pressedPadding = {};
    return style;
}

// 물려받은 전경색으로 상자 하나를 그린다(레이블 대역).
class ForegroundProbe final : public Element {
    ROCKS_UI_ELEMENT(ForegroundProbe, Element)

public:
    explicit ForegroundProbe(Allocator& allocator) noexcept : Element(allocator) {
    }

    Result<void> OnPaint(PaintList& list, int32 layer) const noexcept override {
        ++paints;
        return list.TryAddBox({GetGeometry(), list.ForegroundColor(), layer});
    }

    mutable uint32 paints = 0;
};

LinearColor Theme(ThemeSlot slot) noexcept {
    return DefaultThemeColors().Get(slot);
}

} // namespace

TEST(UiFramework_ButtonPaintsStyleStates) {
    SystemAllocator allocator;
    Button button(allocator);
    REQUIRE(button.Arrange(Geometry::Root({80, 24}, {})));
    PaintList list(allocator);
    const auto paint = [&]() noexcept {
        list.Clear();
        return button.OnPaint(list, 0);
    };
    // 보통: RB(Secondary, 4, Input, 1).
    REQUIRE(paint());
    REQUIRE(list.Boxes().Size() == 1);
    CHECK(list.Boxes()[0].roundedBox && list.Boxes()[0].color == Theme(ThemeSlot::Secondary));
    CHECK(list.Boxes()[0].outlineColor == Theme(ThemeSlot::Input));
    CHECK(list.Boxes()[0].outlineWidth == 1.0f);
    CHECK(list.Boxes()[0].cornerRadius == Vec4(4, 4, 4, 4));
    // 눌림: RB(Header) — 키보드로 눌러도 같다.
    REQUIRE(button.SendKey(0, input::InputEvent::KeyDown(input::Key::Enter)).IsHandled());
    REQUIRE(paint());
    CHECK(list.Boxes()[0].color == Theme(ThemeSlot::Header));
    REQUIRE(button.SendKey(0, input::InputEvent::KeyUp(input::Key::Enter)).IsHandled());
    // 비활성: RB(Dropdown, 4, Recessed, 1).
    button.SetEnabled(false);
    REQUIRE(paint());
    CHECK(list.Boxes()[0].color == Theme(ThemeSlot::Dropdown));
    CHECK(list.Boxes()[0].outlineColor == Theme(ThemeSlot::Recessed));
    button.SetEnabled(true);
    // ButtonColorAndOpacity는 brush 색에 곱한다.
    button.SetColor({0.5f, 1, 1, 1});
    REQUIRE(paint());
    CHECK(list.Boxes()[0].color == Theme(ThemeSlot::Secondary) * LinearColor(0.5f, 1, 1, 1));
    // 단순 버튼은 보통 상태를 그리지 않는다.
    REQUIRE(button.SetStyle(SimpleButtonStyle()));
    REQUIRE(paint());
    CHECK(list.Boxes().Size() == 0);
}

TEST(UiFramework_ButtonPaddingFollowsPressedState) {
    SystemAllocator allocator;
    auto button = SharedPtr<Button>::TryMake(allocator, allocator);
    auto content = SharedPtr<ForegroundProbe>::TryMake(allocator, allocator);
    REQUIRE(button && content);
    REQUIRE(button.Value()->TryAddChild(content.Value()));
    REQUIRE(button.Value()->SetContentPadding({1, 1, 1, 1}));
    const Geometry root = Geometry::Root({80, 24}, {});
    REQUIRE(button.Value()->Arrange(root));
    // 보통: ButtonPadding (12, 1.5, 12, 1.5) + 내용 여백 1.
    CHECK(content.Value()->GetGeometry().size == Vec2(80 - 26, 24 - 5));
    CHECK(content.Value()->GetGeometry().WindowBounds().Value().min == Vec2(13, 2.5f));
    // 눌림: PressedButtonPadding (12, 2.5, 12, 0.5) — 내용이 1만큼 내려간다.
    REQUIRE(button.Value()->SendKey(0, input::InputEvent::KeyDown(input::Key::Space)).IsHandled());
    REQUIRE(button.Value()->Arrange(root));
    CHECK(content.Value()->GetGeometry().size == Vec2(80 - 26, 24 - 5));
    CHECK(content.Value()->GetGeometry().WindowBounds().Value().min == Vec2(13, 3.5f));
    // 잘못된 여백·스타일은 거부하고 값을 바꾸지 않는다.
    CHECK(!button.Value()->SetContentPadding({-1, 0, 0, 0}));
    ButtonStyle bad = DefaultButtonStyle();
    bad.pressedPadding = {0, -1, 0, 0};
    CHECK(!button.Value()->SetStyle(bad));
    CHECK(button.Value()->GetStyle() == DefaultButtonStyle());
}

// Construct가 기본 스타일(생성자와 같은 값)을 받아도 스타일 여백을 넣는다. Frame::Construct가
// 여백을 0으로 덮은 뒤 SetStyle이 같은 값이라 건너뛰어, 기본 스타일 버튼이 여백 없이 그려지던
// 회귀다.
TEST(UiFramework_ButtonConstructKeepsDefaultStylePadding) {
    SystemAllocator allocator;
    auto button = SharedPtr<Button>::TryMake(allocator, allocator);
    auto content = SharedPtr<ForegroundProbe>::TryMake(allocator, allocator);
    REQUIRE(button && content);
    REQUIRE(button.Value()->Construct({.content = content.Value(), .style = DefaultButtonStyle()}));
    REQUIRE(button.Value()->Arrange(Geometry::Root({80, 24}, {})));
    CHECK(content.Value()->GetGeometry().WindowBounds().Value().min == Vec2(12, 1.5f));
    CHECK(content.Value()->GetGeometry().size == Vec2(80 - 24, 24 - 3));
}

TEST(UiFramework_ButtonForegroundFollowsStateAndOverride) {
    SystemAllocator allocator;
    Button button(allocator);
    // 보통·올림·눌림은 ForegroundHover, 비활성은 Foreground다(UE "Button").
    CHECK(button.GetForegroundColor() == ColorRef::FromTheme(ThemeSlot::ForegroundHover));
    button.SetEnabled(false);
    CHECK(button.GetForegroundColor() == ColorRef::FromTheme(ThemeSlot::Foreground));
    button.SetEnabled(true);
    // 단순 버튼은 보통 Foreground, 올림 ForegroundHover다.
    REQUIRE(button.SetStyle(SimpleButtonStyle()));
    CHECK(button.GetForegroundColor() == ColorRef::FromTheme(ThemeSlot::Foreground));
    button.OnMouseEnter(0);
    CHECK(button.GetForegroundColor() == ColorRef::FromTheme(ThemeSlot::ForegroundHover));
    // 직접 정한 전경색은 스타일보다 앞선다(UE ForegroundColor가 UseStyle이 아닐 때).
    REQUIRE(button.SetForegroundColor(ColorRef::FromTheme(ThemeSlot::AccentRed)));
    CHECK(button.GetForegroundColor() == ColorRef::FromTheme(ThemeSlot::AccentRed));
    CHECK(!button.SetForegroundColor(ColorRef{static_cast<ColorSource>(99)}));
}

TEST(UiFramework_ButtonContentInheritsForegroundThroughCache) {
    SystemAllocator allocator;
    auto root = SharedPtr<Frame>::TryMake(allocator, allocator);
    auto button = SharedPtr<Button>::TryMake(allocator, allocator);
    auto label = SharedPtr<ForegroundProbe>::TryMake(allocator, allocator);
    REQUIRE(root && button && label);
    REQUIRE(button.Value()->SetStyle(SimpleButtonStyle()));
    REQUIRE(button.Value()->TryAddChild(label.Value()));
    REQUIRE(root.Value()->TryAddChild(button.Value()));
    Application application(allocator);
    application.SetRoot(root.Value());
    const Geometry viewport = Geometry::Root({80, 24}, {});
    auto frame = application.UpdatePaintCache(viewport, 1);
    REQUIRE(frame);
    const CacheRoot& cache = *frame.Value();
    const auto labelColor = [&]() noexcept {
        const Span<const PaintBox> boxes = cache.List().Boxes();
        return boxes[boxes.Size() - 1].color;
    };
    // 단순 버튼 보통 상태: 레이블은 Foreground다.
    CHECK(labelColor() == Theme(ThemeSlot::Foreground));
    const uint32 painted = label.Value()->paints;
    // 올림: 버튼과, 상속 색이 바뀐 레이블만 다시 기록한다.
    button.Value()->OnMouseEnter(0);
    REQUIRE(application.UpdatePaintCache(viewport, 1));
    CHECK(labelColor() == Theme(ThemeSlot::ForegroundHover));
    CHECK(label.Value()->paints == painted + 1);
    // 바뀐 것이 없으면 다시 기록하지 않는다.
    REQUIRE(application.UpdatePaintCache(viewport, 1));
    CHECK(cache.LastUpdate().paintCalls == 0);
    // 테마를 바꾸면 캐시 전체를 새 색으로 다시 만든다.
    ThemeColors theme;
    REQUIRE(theme.Load(allocator, R"({"colors":{"ForegroundHover":"#FF0000"}})"));
    application.SetTheme(theme);
    REQUIRE(application.UpdatePaintCache(viewport, 1));
    CHECK(cache.LastUpdate().rebuilt);
    CHECK(labelColor() == theme.Get(ThemeSlot::ForegroundHover));
    CHECK(labelColor() != Theme(ThemeSlot::ForegroundHover));
}

// SetThemeStyle은 활성 앱 스타일의 이름 항목을 따른다(Docs/Design/UiToolkit 42.7절 UWS3c1): 붙기
// 전에는 대체 스타일, 붙은 뒤 테마가 바뀌면 다시 찾고, SetStyle을 부르면 이름을 지운다.
TEST(UiFramework_ButtonThemeStyleFollowsNamedStyle) {
    SystemAllocator allocator;
    auto made = SharedPtr<Button>::TryMake(allocator, allocator);
    auto registry = CreateStandardStyleRegistry(allocator);
    REQUIRE(made && registry);
    Button& button = *made.Value();
    StyleSet* core = registry.Value()->FindSet(CoreStyleName).Get();
    REQUIRE(core);
    CHECK(button.SetThemeStyle({}, SimpleButtonStyle).Error() == ErrorCode::InvalidArgument);
    REQUIRE(button.SetThemeStyle(SimpleButtonStyleName, SimpleButtonStyle));
    CHECK(button.GetStyle() == SimpleButtonStyle());

    Application application(allocator);
    application.SetStyleRegistry(registry.Value());
    REQUIRE(application.SetAppStyle(CoreStyleName));
    application.SetRoot(made.Value());
    const Geometry viewport = Geometry::Root({100, 40}, {});
    application.BeginFrame();
    REQUIRE(application.UpdatePaintCache(viewport, 1));
    CHECK(button.GetStyle() == *core->Find<ButtonStyle>(SimpleButtonStyleName));

    // 테마 항목이 바뀌면 다음 프레임에 따른다.
    ButtonStyle wide = *core->Find<ButtonStyle>(SimpleButtonStyleName);
    wide.normalPadding = {9, 2, 9, 2};
    REQUIRE(core->Set<ButtonStyle>(SimpleButtonStyleName, wide));
    application.BeginFrame();
    REQUIRE(application.UpdatePaintCache(viewport, 1));
    CHECK(button.GetStyle() == wide);

    // 명시 스타일은 이름을 지운다(테마가 다시 바뀌어도 그대로).
    REQUIRE(button.SetStyle(PrimaryButtonStyle()));
    wide.normalPadding = {11, 2, 11, 2};
    REQUIRE(core->Set<ButtonStyle>(SimpleButtonStyleName, wide));
    application.BeginFrame();
    REQUIRE(application.UpdatePaintCache(viewport, 1));
    CHECK(button.GetStyle() == PrimaryButtonStyle());
    application.Shutdown();
}

// SetThemeStyle의 대체·여백 규칙과 실패 규칙이다(Docs/Design/UiToolkit 42.7절 UWS3c2): null·그릴 수
// 없는 대체는 InvalidArgument이고 아무것도 바꾸지 않는다. 활성 집합에 없으면 대체, 나중에 등록되면
// 따른다. Zero는 여백을 지운다. 붙은 뒤 테마 항목이 그릴 수 없게 되면 옛 스타일을 지킨다.
TEST(UiFramework_ButtonThemeStyleFallbackPaddingAndFailures) {
    SystemAllocator allocator;
    auto made = SharedPtr<Button>::TryMake(allocator, allocator);
    auto registry = CreateStandardStyleRegistry(allocator);
    REQUIRE(made && registry);
    Button& button = *made.Value();
    StyleSet* core = registry.Value()->FindSet(CoreStyleName).Get();
    REQUIRE(core);
    const ButtonStyle before = button.GetStyle();
    CHECK(button.SetThemeStyle(SimpleButtonStyleName, nullptr).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(button.SetThemeStyle(SimpleButtonStyleName, NegativePaddingButtonStyle).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(button.GetStyle() == before);

    REQUIRE(button.SetThemeStyle(LateButtonStyleName, SimpleButtonStyle, ButtonThemePadding::Zero));
    CHECK(button.GetStyle() == WithoutPadding(SimpleButtonStyle()));
    Application application(allocator);
    application.SetStyleRegistry(registry.Value());
    REQUIRE(application.SetAppStyle(CoreStyleName));
    application.SetRoot(made.Value());
    const Geometry viewport = Geometry::Root({100, 40}, {});
    application.BeginFrame();
    REQUIRE(application.UpdatePaintCache(viewport, 1));
    // 활성 집합에 없으면 대체 스타일이다(여백은 지운다).
    CHECK(button.GetStyle() == WithoutPadding(SimpleButtonStyle()));

    // 나중에 등록된 항목을 따른다(여백은 지운다).
    ButtonStyle themed = PrimaryButtonStyle();
    themed.normalPadding = {9, 2, 9, 2};
    REQUIRE(core->Set<ButtonStyle>(LateButtonStyleName, themed));
    application.BeginFrame();
    REQUIRE(application.UpdatePaintCache(viewport, 1));
    CHECK(button.GetStyle() == WithoutPadding(themed));

    // Keep으로 다시 붙이면 여백도 따른다.
    REQUIRE(button.SetThemeStyle(LateButtonStyleName, SimpleButtonStyle));
    CHECK(button.GetStyle() == themed);

    // 테마 항목이 그릴 수 없게 되면 옛 스타일을 지킨다(Warning).
    ButtonStyle broken = themed;
    broken.normalPadding = {-1, 2, 9, 2};
    REQUIRE(core->Set<ButtonStyle>(LateButtonStyleName, broken));
    application.BeginFrame();
    REQUIRE(application.UpdatePaintCache(viewport, 1));
    CHECK(button.GetStyle() == themed);
    CHECK(button.SetThemeStyle(LateButtonStyleName, SimpleButtonStyle).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(button.GetStyle() == themed);

    // 고쳐지면 다시 따른다(이름은 실패한 호출에도 그대로다).
    themed.normalPadding = {5, 2, 5, 2};
    REQUIRE(core->Set<ButtonStyle>(LateButtonStyleName, themed));
    application.BeginFrame();
    REQUIRE(application.UpdatePaintCache(viewport, 1));
    CHECK(button.GetStyle() == themed);
    application.Shutdown();
}

} // namespace rocks::ui
