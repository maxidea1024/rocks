#include <Base/InitializerList.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <UiCore/LinkService.h>
#include <UiCore/ManualClock.h>
#include <UiCore/Styles/ActionButtonStyle.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiCore/Styles/SegmentedControlStyle.h>
#include <UiCore/KeyEvent.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Controls/CheckBox.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Controls/ComboBox.h>
#include <UiFramework/Controls/EditableComboBox.h>
#include <UiFramework/Controls/EditableText.h>
#include <UiFramework/Controls/EditableTextBox.h>
#include <UiFramework/Controls/ErrorHint.h>
#include <UiFramework/Controls/Hyperlink.h>
#include <UiFramework/Controls/InlineErrorText.h>
#include <UiFramework/Controls/SegmentedControl.h>
#include <UiFramework/Controls/SuggestionTextBox.h>
#include <UiFramework/Controls/TextComboBox.h>
#include <UiFramework/Layout/AnchorCanvas.h>
#include <UiFramework/Layout/ExpandableArea.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Layout/Overlay.h>
#include <UiFramework/Layout/RolloutBox.h>
#include <UiFramework/Layout/SectionHeader.h>
#include <UiFramework/Layout/Separator.h>
#include <UiFramework/Layout/SizeBox.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiFramework/Lists/ExpanderArrow.h>
#include <UiFramework/Lists/TreeView.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Scrolling/ScrollView.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

#include "BasicsBench.h"
#include "RichTextTestSupport.h"

// 에디터 기본 부품 시험이다(Docs/Design/UiToolkit 31장 UW4c). c0 기반: RolloutBox 배율 애니메이션
// (주입 시계·루트 끝값·비유한 무시), 접근성 상태(체크·펼침), 버튼 글자·단순 글자 버튼 스타일 값.
// c1 표시 부품: 구분선 크기·두께 검사, 머리글 선 배치(정렬 셋), 링크(누름 콜백·LinkService·밑줄
// 상태·Hand 커서·역할), 오류 글자(접힘·펼침 애니메이션·EditableTextBox 주입), 오류 아이콘(Hidden
// 자리 유지·툴팁), 알림 상자(크기·종류·오른쪽 내용). c2 동작 버튼: 종류별 스타일
// 값(ModifyContentPadding· 아이콘·색), 누름 버튼과 콤보(메뉴 열림), 둘 다 없음 거부, Simple 아이콘
// 전용 스타일, 비활성. c3 세그먼트: 하나 고름(누름·다시 누름 유지·←→·알림), 여럿 고름(Shift
// 더하기·그냥 누름 하나·정확한 알림·마지막 거부·allowEmpty), 검사, 역할. c4 트리 항목 정보(자식·
// 펼침·마지막·선 bit), 펼침 화살표(누름 토글·Shift 재귀·들여쓰기 칸 밖 무시), 펼침 영역(누름·통지·
// 애니메이션·notify 끔·최대 높이·검사).

namespace rocks::ui {

namespace {

constexpr float RolloutBodyHeight = 40;
constexpr double RolloutSeconds = 0.1;
constexpr double RolloutHalfStep = 0.05;
// CubicOut 절반 = 1 − 0.5³이다.
constexpr float CubicOutHalf = 0.875f;
constexpr float HeaderWidth = 200;
constexpr float TestFontSize = 8;

// 연 URL을 기록하는 가짜 링크 서비스다.
class EditorBasicsLinks final : public LinkService {
public:
    explicit EditorBasicsLinks(Allocator& allocator) noexcept : last(allocator) {
    }

    Result<void> OpenLink(StringView url) noexcept override {
        ++calls;
        return last.TryAssign(url);
    }

    String last;
    uint32 calls = 0;
};

} // namespace

// 배율 애니메이션은 Application 프레임 타이머·주입 시계로 진행하고 끝나면 타이머를 놓는다. 트리
// 밖이면 끝값으로 바로 간다.
TEST(UiFramework_RolloutBoxAnimatesWithInjectedClock) {
    SystemAllocator allocator;
    ManualClock clock;
    Application app(allocator);
    app.SetClock(clock.Function());
    auto host = SharedPtr<Overlay>::TryMake(allocator, allocator);
    auto rollout = SharedPtr<RolloutBox>::TryMake(allocator, allocator);
    auto body = SharedPtr<SizeBox>::TryMake(allocator, allocator);
    REQUIRE(host && rollout && body);
    REQUIRE(body.Value()->SetHeightOverride(RolloutBodyHeight));
    REQUIRE(body.Value()->SetWidthOverride(RolloutBodyHeight));
    REQUIRE(rollout.Value()->TryAddChild(body.Value()));
    CHECK(rollout.Value()->TryAddChild(body.Value()).Error() == ErrorCode::AlreadyExists);
    REQUIRE(host.Value()->TryAddChild(rollout.Value()));
    app.SetRoot(host.Value());
    const Geometry viewport = Geometry::Root(EditorBasicsViewport, {});
    rollout.Value()->SetScale(0);
    REQUIRE(app.UpdatePaintCache(viewport, 1));
    CHECK(rollout.Value()->ComputeDesiredSize(1).y == 0);
    rollout.Value()->AnimateTo(1, RolloutSeconds, RolloutEasing::CubicOut);
    REQUIRE(rollout.Value()->IsAnimating());
    // 타이머는 배치(PrepareLayout)에서 프레임마다 한 번 진행한다.
    const auto frame = [&]() noexcept {
        app.BeginFrame();
        return static_cast<bool>(app.UpdatePaintCache(viewport, 1));
    };
    REQUIRE(frame());
    clock.Advance(RolloutHalfStep);
    REQUIRE(frame());
    CHECK(math::Abs(rollout.Value()->Scale() - CubicOutHalf) < 1e-4f);
    clock.Advance(RolloutHalfStep);
    REQUIRE(frame());
    CHECK(rollout.Value()->Scale() == 1 && !rollout.Value()->IsAnimating());
    REQUIRE(frame());
    CHECK(rollout.Value()->ComputeDesiredSize(1).y == RolloutBodyHeight);

    auto lone = SharedPtr<RolloutBox>::TryMake(allocator, allocator);
    REQUIRE(lone);
    lone.Value()->SetScale(0);
    lone.Value()->AnimateTo(1, RolloutSeconds, RolloutEasing::CubicIn);
    CHECK(lone.Value()->Scale() == 1 && !lone.Value()->IsAnimating());
    lone.Value()->SetScale(platform::PlatformMath::QuietNaN<float>());
    CHECK(lone.Value()->Scale() == 1);
    lone.Value()->SetScale(2);
    CHECK(lone.Value()->Scale() == 1);
}

// 접근성 상태: 체크 상자는 체크 상태, 콤보는 펼침 상태와 ComboBox 역할이다.
TEST(UiFramework_AccessibleStateReportsCheckAndExpansion) {
    SystemAllocator allocator;
    auto check = SharedPtr<CheckBox>::TryMake(allocator, allocator);
    auto combo = SharedPtr<ComboBox>::TryMake(allocator, allocator);
    REQUIRE(check && combo);
    REQUIRE(check.Value()->SetState(CheckState::Checked));
    CHECK(*check.Value()->GetAccessibleState().checked == AccessibleCheck::Checked);
    REQUIRE(check.Value()->SetState(CheckState::Indeterminate));
    CHECK(*check.Value()->GetAccessibleState().checked == AccessibleCheck::Mixed);
    CHECK(!check.Value()->GetAccessibleState().expanded.HasValue());
    CHECK(combo.Value()->GetAccessibleRole() == AccessibleRole::ComboBox);
    REQUIRE(combo.Value()->GetAccessibleState().expanded.HasValue());
    CHECK(!*combo.Value()->GetAccessibleState().expanded);
}

// 버튼 스타일 값(UE StarshipCoreStyle.cpp 1489–1491·1511행, 아이콘 버튼은 UiToolkit 42.8절).
TEST(UiFramework_ActionButtonBaseStyles) {
    CHECK(SimpleLabelButtonStyle().normalPadding == Vec4(8, 1, 8, 1));
    CHECK(SimpleLabelButtonStyle().pressedPadding == Vec4(8, 2, 8, 0));
    CHECK(SimpleLabelButtonStyle().hovered == SimpleButtonStyle().hovered);
    CHECK(PrimaryIconButtonStyle().normalPadding == Vec4(12, 4, 12, 4));
    CHECK(PrimaryIconButtonStyle().normal == PrimaryButtonStyle().normal);
    CHECK(PrimaryButtonTextStyle().font.typeface == Typeface::Bold);
    CHECK(ButtonTextStyle() == NormalTextStyle());
}

// 구분선: 원하는 크기는 (16, 두께)/(두께, 16)이고 음수·비유한 두께는 거부한다.
TEST(UiFramework_SeparatorSizesAndValidates) {
    SystemAllocator allocator;
    auto line = SharedPtr<Separator>::TryMake(allocator, allocator);
    auto column = SharedPtr<Separator>::TryMake(allocator, allocator, Orientation::Vertical);
    REQUIRE(line && column);
    CHECK(line.Value()->ComputeDesiredSize(1) == Vec2(SeparatorDefaultLength, 3));
    CHECK(column.Value()->ComputeDesiredSize(1) == Vec2(3, SeparatorDefaultLength));
    CHECK(line.Value()->SetThickness(-1).Error() == ErrorCode::InvalidArgument);
    CHECK(line.Value()->SetThickness(platform::PlatformMath::QuietNaN<float>()).Error() ==
          ErrorCode::InvalidArgument);
    REQUIRE(line.Value()->SetThickness(1));
    CHECK(line.Value()->ComputeDesiredSize(1).y == 1);
    CHECK(line.Value()->GetVisibility() == Visibility::HitTestInvisible);
}

// 머리글: Left는 왼쪽 선 0·오른쪽 선이 남은 폭, Right는 반대, Center는 반씩이다(내용 좌우 여백 5).
TEST(UiFramework_SectionHeaderPlacesLines) {
    SystemAllocator allocator;
    auto shaper = MakeShaper(allocator);
    REQUIRE(shaper);
    auto header = SharedPtr<SectionHeader>::TryMake(allocator, allocator);
    auto label = SharedPtr<TextLabel>::TryMake(allocator, allocator);
    REQUIRE(header && label);
    Text text = Text::FromValue("Title");
    REQUIRE(text.IsValid() && shaper->Shape(*label.Value(), text, TestFontSize));
    CHECK(header.Value()->Initialize({}).Error() == ErrorCode::InvalidArgument);
    REQUIRE(header.Value()->Initialize(label.Value()));
    CHECK(header.Value()->Initialize(label.Value()).Error() == ErrorCode::AlreadyExists);
    const Vec2 size = header.Value()->ComputeDesiredSize(1);
    const float content = label.Value()->SlotDesiredSize().x;
    CHECK(size.x == content + SectionHeaderContentPadding * 2);
    const auto arrange = [&](SectionHeaderAlignment alignment) noexcept {
        header.Value()->SetAlignment(alignment);
        return static_cast<bool>(
            header.Value()->Arrange(Geometry::Root({HeaderWidth, size.y}, {})));
    };
    const float free = HeaderWidth - content - SectionHeaderContentPadding * 2;
    REQUIRE(arrange(SectionHeaderAlignment::Left));
    CHECK(header.Value()->LeadingLine()->GetGeometry().size.x == 0);
    CHECK(header.Value()->TrailingLine()->GetGeometry().size.x == free);
    REQUIRE(arrange(SectionHeaderAlignment::Right));
    CHECK(header.Value()->LeadingLine()->GetGeometry().size.x == free);
    CHECK(header.Value()->TrailingLine()->GetGeometry().size.x == 0);
    REQUIRE(arrange(SectionHeaderAlignment::Center));
    CHECK(header.Value()->LeadingLine()->GetGeometry().size.x == free * 0.5f);
    CHECK(header.Value()->LeadingLine()->Color().Resolve(DefaultThemeColors(), {}).a ==
          SectionHeaderLineAlpha);
}

// 링크: 누르면 OnNavigate, 콜백이 없으면 LinkService로 url을 연다. 밑줄은 평소 점선·올림 실선·눌림
// 없음이고 커서는 Hand, 역할은 Link다.
TEST(UiFramework_HyperlinkNavigatesAndUnderlines) {
    BasicsBench bench;
    bench.shaper = MakeShaper(bench.allocator);
    REQUIRE(bench.shaper);
    auto link = SharedPtr<Hyperlink>::TryMake(bench.allocator, bench.allocator, bench.shaper);
    REQUIRE(link);
    uint32 navigated = 0;
    REQUIRE(link.Value()->Initialize(
        {.text = Text::FromValue("Docs"),
         .fontSize = TestFontSize,
         .onNavigate = Delegate<void()>::CreateLambda([&navigated]() noexcept { ++navigated; })}));
    REQUIRE(bench.Make(link.Value()));
    const Vec2 at = BasicsBench::Center(*link.Value());
    CHECK(link.Value()->CurrentUnderline() == LabelUnderline::Dotted);
    REQUIRE(bench.Pointer(PointerEventType::Move, at));
    CHECK(link.Value()->CurrentUnderline() == LabelUnderline::Solid);
    CHECK(bench.app.QueryMouseCursor(at) == input::MouseCursor::Hand);
    REQUIRE(bench.Pointer(PointerEventType::Down, at));
    CHECK(link.Value()->CurrentUnderline() == LabelUnderline::None);
    REQUIRE(bench.Pointer(PointerEventType::Up, at));
    CHECK(navigated == 1);
    CHECK(link.Value()->GetAccessibleRole() == AccessibleRole::Link);
    CHECK(link.Value()->DefaultAccessibleText().SourcePattern() == "Docs");
    // 만든 뒤 명시 스타일의 버튼 몫(여백)도 바로 버튼에 적용된다(31.10절).
    HyperlinkStyle padded = DefaultHyperlinkStyle();
    padded.button.normalPadding = {3, 1, 3, 1};
    padded.normal = LabelUnderline::Solid;
    REQUIRE(link.Value()->SetHyperlinkStyle(padded));
    CHECK(link.Value()->GetStyle().normalPadding == padded.button.normalPadding);
    CHECK(link.Value()->GetHyperlinkStyle() == padded);
    REQUIRE(bench.Pointer(PointerEventType::Move, {-10, -10}));
    CHECK(link.Value()->CurrentUnderline() == LabelUnderline::Solid);

    auto links = SharedPtr<EditorBasicsLinks>::TryMake(bench.allocator, bench.allocator);
    REQUIRE(links && bench.app.SetLinkService(links.Value()));
    link.Value()->SetOnNavigate({});
    REQUIRE(link.Value()->SetUrl("https://example.com/docs"));
    REQUIRE(bench.Pointer(PointerEventType::Down, at));
    REQUIRE(bench.Pointer(PointerEventType::Up, at));
    CHECK(links.Value()->calls == 1 && links.Value()->last.View() == "https://example.com/docs");
}

// 링크 밑줄은 어느 배율에서나 화면 픽셀의 정수 두께이고 1보다 얇아지지 않는다.
TEST(UiFramework_HyperlinkUnderlineIsWholePixels) {
    BasicsBench bench;
    bench.shaper = MakeShaper(bench.allocator);
    REQUIRE(bench.shaper);
    auto link = SharedPtr<Hyperlink>::TryMake(bench.allocator, bench.allocator, bench.shaper);
    REQUIRE(link);
    REQUIRE(link.Value()->Initialize({.text = Text::FromValue("Docs"), .fontSize = TestFontSize}));
    REQUIRE(bench.Make(link.Value()));
    const auto pixels = [&](float thickness, float scale) noexcept {
        HyperlinkStyle style = DefaultHyperlinkStyle();
        style.normal = LabelUnderline::Solid;
        style.underlineThickness = thickness;
        CHECK(link.Value()->SetHyperlinkStyle(style));
        CHECK(link.Value()->Prepass(scale));
        CHECK(link.Value()->Arrange(Geometry::Root({100, 40}, {scale, 0, 0, scale, 0, 0})));
        PaintList paint(bench.allocator);
        CHECK(link.Value()->OnPaint(paint, 0));
        // 밑줄은 마지막에 그린다.
        return paint.Boxes().IsEmpty()
                   ? 0.0f
                   : paint.Boxes()[paint.Boxes().Size() - 1].geometry.size.y * scale;
    };
    CHECK(math::Abs(pixels(1, 1) - 1) < 1e-4f && math::Abs(pixels(1, 1.25f) - 1) < 1e-4f);
    CHECK(math::Abs(pixels(1, 1.5f) - 2) < 1e-4f && math::Abs(pixels(0.4f, 1) - 1) < 1e-4f);
}

// 오류 글자: 처음엔 접힘, 오류가 생기면 보이고 0.15초 펼친다(주입 시계), 지우면 접힌다.
// EditableTextBox에 주입하면 상자 오류가 이것으로 온다.
TEST(UiFramework_InlineErrorTextCollapsesAndRollsOut) {
    BasicsBench bench;
    bench.shaper = MakeShaper(bench.allocator);
    REQUIRE(bench.shaper);
    auto error =
        SharedPtr<InlineErrorText>::TryMake(bench.allocator, bench.allocator, bench.shaper);
    REQUIRE(error);
    CHECK(error.Value()->SetError(Text::FromValue("x")).Error() == ErrorCode::NotReady);
    REQUIRE(error.Value()->Initialize(TestFontSize));
    REQUIRE(bench.Make(error.Value()));
    CHECK(error.Value()->GetVisibility() == Visibility::Collapsed && !error.Value()->HasError());
    REQUIRE(error.Value()->SetError(Text::FromValue("Name is required")));
    CHECK(error.Value()->GetVisibility() == Visibility::Visible);
    REQUIRE(error.Value()->Rollout()->IsAnimating());
    CHECK(error.Value()->Rollout()->Scale() == 0);
    REQUIRE(bench.Frame());
    REQUIRE(bench.Frame(ErrorRolloutSeconds * 0.5));
    CHECK(math::Abs(error.Value()->Rollout()->Scale() - 0.5f) < 1e-4f);
    REQUIRE(bench.Frame(ErrorRolloutSeconds * 0.5));
    CHECK(error.Value()->Rollout()->Scale() == 1);
    // 글자만 바뀌면 다시 펼치지 않는다.
    REQUIRE(error.Value()->SetError(Text::FromValue("Still required")));
    CHECK(!error.Value()->Rollout()->IsAnimating() &&
          error.Value()->Error().SourcePattern() == "Still required");
    REQUIRE(error.Value()->SetError({}));
    CHECK(error.Value()->GetVisibility() == Visibility::Collapsed);

    auto box = SharedPtr<EditableTextBox>::TryMake(bench.allocator, bench.allocator, bench.shaper,
                                                   Platform{}, false);
    REQUIRE(box && box.Value()->Initialize("", TestFontSize));
    REQUIRE(box.Value()->SetErrorReporter(error.Value()));
    Text message = Text::FromValue("Too long");
    REQUIRE(message.IsValid() && box.Value()->SetError(message));
    CHECK(error.Value()->Error().SourcePattern() == "Too long" &&
          box.Value()->ErrorMarker() == nullptr);
}

// 오류 아이콘: 빈 오류면 Hidden(자리 유지), 오류가 있으면 보이고 툴팁이 오류 글자다.
TEST(UiFramework_ErrorHintKeepsSpaceAndShowsToolTip) {
    BasicsBench bench;
    bench.shaper = MakeShaper(bench.allocator);
    REQUIRE(bench.shaper);
    auto hint = SharedPtr<ErrorHint>::TryMake(bench.allocator, bench.allocator, bench.shaper);
    REQUIRE(hint && hint.Value()->Initialize());
    REQUIRE(bench.Make(hint.Value()));
    CHECK(hint.Value()->GetVisibility() == Visibility::Hidden);
    const Vec2 empty = hint.Value()->ComputeDesiredSize(1);
    CHECK(empty.x == icons::Icon16.x + DefaultMetricValue(ErrorTextPaddingMetric).x +
                         DefaultMetricValue(ErrorTextPaddingMetric).z);
    CHECK(!hint.Value()->MakeToolTip());
    REQUIRE(hint.Value()->SetError(Text::FromValue("Invalid")));
    CHECK(hint.Value()->GetVisibility() == Visibility::Visible && hint.Value()->HasError());
    CHECK(static_cast<bool>(hint.Value()->MakeToolTip()));
    REQUIRE(hint.Value()->SetError(Text()));
    CHECK(hint.Value()->GetVisibility() == Visibility::Hidden);
}

// 종류별 기본 스타일(UE ToolWidgetsStyle.cpp 45–147행): Simple 밖의 종류는 아이콘 높이에 단추
// 여백을 더하면 기본 버튼과 높이가 같고(UiToolkit 42.8절) 내용 여백이 없다. Positive는
// Plus·AccentGreen, Negative는 Warning·Error 색, Simple은 왼쪽 정렬이다.
TEST(UiFramework_ActionButtonStylesShareTheBasicButtonShape) {
    const ActionButtonStyle& normal = DefaultActionButtonStyle(ActionButtonKind::Default);
    CHECK(normal.contentPadding == Vec4{} && normal.comboContentPadding == Vec4{});
    CHECK(normal.button.normalPadding == IconButtonPadding);
    CHECK(normal.button.pressedPadding == PressedIconButtonPadding);
    CHECK(normal.button.normal == DefaultButtonStyle().normal);
    CHECK(ActionButtonIconHeight + IconButtonPadding.y + IconButtonPadding.w == 24.0f);
    CHECK(!normal.icon.HasValue() && normal.horizontalAlignment == StackAlignment::Center);
    const ActionButtonStyle& positive = DefaultActionButtonStyle(ActionButtonKind::Positive);
    REQUIRE(positive.icon.HasValue() && positive.iconTint.HasValue());
    CHECK(*positive.icon == icons::Plus && *positive.iconTint == ThemeSlot::AccentGreen);
    CHECK(*DefaultActionButtonStyle(ActionButtonKind::NegativeError).iconTint == ThemeSlot::Error);
    CHECK(*DefaultActionButtonStyle(ActionButtonKind::NegativeWarning).icon == icons::Warning);
    const ActionButtonStyle& simple = DefaultActionButtonStyle(ActionButtonKind::Simple);
    CHECK(simple.horizontalAlignment == StackAlignment::Start && !simple.iconTint.HasValue());
    CHECK(simple.contentPadding == Vec4(2, 1, 2, 1));
    const ActionButtonStyle& primary = DefaultActionButtonStyle(ActionButtonKind::Primary);
    CHECK(primary.iconButton == PrimaryIconButtonStyle() && primary.button == primary.iconButton);
    CHECK(primary.text == PrimaryButtonTextStyle());
}

namespace {

constexpr uint64 SegmentA = 10;
constexpr uint64 SegmentB = 20;
constexpr uint64 SegmentC = 30;

// 세그먼트 알림을 기록한다(값 바뀜·집합 바뀜 수·체크 알림 목록).
struct SegmentLog {
    explicit SegmentLog(Allocator& allocator) noexcept : checks(allocator) {
    }

    Optional<uint64> changed{};
    uint32 sets = 0;
    Array<Vec2> checks;
};

void Watch(SegmentedControl& control, SegmentLog& log) noexcept {
    control.SetOnValueChanged(SegmentedControl::ValueHandler::CreateLambda(
        [&log](uint64 value) noexcept { log.changed = value; }));
    control.SetOnValuesChanged(SegmentedControl::ValuesHandler::CreateLambda(
        [&log](Span<const uint64>) noexcept { ++log.sets; }));
    control.SetOnValueChecked(SegmentedControl::CheckedHandler::CreateLambda(
        [&log](uint64 value, CheckState state) noexcept {
            (void)log.checks.TryPushBack(
                {static_cast<float>(value), state == CheckState::Checked ? 1.0f : 0.0f});
        }));
}

bool ClickSegment(BasicsBench& bench, SegmentedControl& control, usize index) noexcept {
    const Vec2 at = BasicsBench::Center(*control.Segment(index));
    return bench.Pointer(PointerEventType::Down, at) && bench.Pointer(PointerEventType::Up, at);
}

} // namespace

// 하나 고름: 처음은 첫 칸, 누르면 그 칸 하나(빠진 값 Unchecked·들어온 값 Checked·값 바뀜), 고른
// 칸을 다시 눌러도 그대로(알림 없음), ←·→는 고름을 옮긴다. 역할은 RadioGroup·RadioButton이다.
TEST(UiFramework_SegmentedControlSingleSelection) {
    BasicsBench bench;
    bench.shaper = MakeShaper(bench.allocator);
    auto control =
        SharedPtr<SegmentedControl>::TryMake(bench.allocator, bench.allocator, bench.shaper);
    REQUIRE(bench.shaper && control);
    const SegmentOption options[] = {
        {.value = SegmentA, .text = Text::FromValue("A")},
        {.value = SegmentB, .text = Text::FromValue("B"), .toolTip = Text::FromValue("Bee")},
        {.value = SegmentC, .text = Text::FromValue("C")}};
    REQUIRE(control.Value()->Initialize({.options = options, .fontSize = TestFontSize}));
    CHECK(*control.Value()->Value() == SegmentA);
    CHECK(control.Value()->GetAccessibleRole() == AccessibleRole::RadioGroup);
    CHECK(control.Value()->Segment(0)->GetAccessibleRole() == AccessibleRole::RadioButton);
    CHECK(control.Value()->Segment(1)->HasToolTip() && !control.Value()->Segment(0)->HasToolTip());
    SegmentLog log(bench.allocator);
    Watch(*control.Value(), log);
    REQUIRE(bench.Make(control.Value()));
    REQUIRE(ClickSegment(bench, *control.Value(), 1));
    CHECK(*control.Value()->Value() == SegmentB && control.Value()->Values().Size() == 1);
    REQUIRE(log.changed.HasValue() && log.checks.Size() == 2);
    CHECK(*log.changed == SegmentB && log.sets == 1);
    CHECK(log.checks[0] == Vec2(SegmentA, 0) && log.checks[1] == Vec2(SegmentB, 1));
    CHECK(control.Value()->Segment(1)->GetState() == CheckState::Checked);
    CHECK(control.Value()->Segment(0)->GetState() == CheckState::Unchecked);
    REQUIRE(ClickSegment(bench, *control.Value(), 1));
    CHECK(*control.Value()->Value() == SegmentB && log.sets == 1);
    CHECK(control.Value()->Segment(1)->GetState() == CheckState::Checked);
    REQUIRE(bench.app.SetFocus(0, *control.Value()));
    // 키보드 자리는 마지막으로 누른 칸(B)이다 — → 는 C, 끝에서 한 번 더는 그대로.
    control.Value()->OnKeyEvent(KeyEvent{.input = input::InputEvent::KeyDown(input::Key::Right)});
    control.Value()->OnKeyEvent(KeyEvent{.input = input::InputEvent::KeyDown(input::Key::Right)});
    CHECK(*control.Value()->Value() == SegmentC && *log.changed == SegmentC);
    control.Value()->OnKeyEvent(KeyEvent{.input = input::InputEvent::KeyDown(input::Key::Left)});
    CHECK(*control.Value()->Value() == SegmentB);
}

// 칸의 글자를 바꾸면 고름은 그대로고 칸 폭이 새 글자를 따른다. 글자 없는 칸은 바꾸지 못한다.
TEST(UiFramework_SegmentedControlChangesSegmentText) {
    BasicsBench bench;
    bench.shaper = MakeShaper(bench.allocator);
    auto control =
        SharedPtr<SegmentedControl>::TryMake(bench.allocator, bench.allocator, bench.shaper);
    REQUIRE(bench.shaper && control);
    const SegmentOption options[] = {{.value = SegmentA, .text = Text::FromValue("A")},
                                     {.value = SegmentB, .icon = icons::Search}};
    const uint64 initial[] = {SegmentB};
    REQUIRE(control.Value()->Initialize(
        {.options = options, .initial = initial, .fontSize = TestFontSize}));
    REQUIRE(bench.Make(control.Value()));
    const float narrow = control.Value()->GetDesiredSize().x;
    REQUIRE(control.Value()->SetSegmentText(0, Text::FromValue("A much longer name")));
    REQUIRE(bench.Frame());
    CHECK(control.Value()->GetDesiredSize().x > narrow);
    CHECK(*control.Value()->Value() == SegmentB);
    CHECK(control.Value()->SetSegmentText(0, Text()).Error() == ErrorCode::InvalidArgument);
    CHECK(control.Value()->SetSegmentText(1, Text::FromValue("B")).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(control.Value()->SetSegmentText(2, Text::FromValue("C")).Error() ==
          ErrorCode::InvalidArgument);
}

// 칸 폭은 가장 넓은 칸(글자 + 좌우 여백 8)이고 모든 칸이 같다(UE SUniformGridPanel) — 좁은 칸의
// 글자가 옆 칸으로 넘치지 않는다.
TEST(UiFramework_SegmentedControlCellsFitWidestLabel) {
    BasicsBench bench;
    bench.shaper = MakeShaper(bench.allocator);
    auto control =
        SharedPtr<SegmentedControl>::TryMake(bench.allocator, bench.allocator, bench.shaper);
    REQUIRE(bench.shaper && control);
    const SegmentOption options[] = {{.value = SegmentA, .text = Text::FromValue("L")},
                                     {.value = SegmentB, .text = Text::FromValue("Center")},
                                     {.value = SegmentC, .text = Text::FromValue("R")}};
    REQUIRE(control.Value()->Initialize({.options = options, .fontSize = TestFontSize}));
    REQUIRE(bench.Make(control.Value()));
    const Vec4 padding = DefaultSegmentedControlStyle().control.padding;
    const float wide = control.Value()->Segment(1)->GetDesiredSize().x;
    CHECK(control.Value()->Segment(0)->GetDesiredSize().x < wide);
    const float labelWidth = wide - padding.x - padding.z;
    CHECK(labelWidth >= 6 * TestFontSize * 0.5f);
    CHECK(control.Value()->GetDesiredSize().x >= wide * 3);
    // 칸 안 내용은 기본 가운데다(UE FSlot HAlign_Center).
    const CheckBox& cell = *control.Value()->Segment(0);
    REQUIRE(cell.ActiveChildren().Size() == 1);
    const Geometry& content = cell.ActiveChildren()[0]->GetGeometry();
    const float left = content.render.tx - cell.GetGeometry().render.tx;
    const float right = cell.GetGeometry().size.x - left - content.size.x;
    CHECK(math::Abs(left - right) <= 1.0f);
}

// 여럿 고름: Shift+누름은 더하기·빼기, 그냥 누름은 그 칸 하나(남는 값은 알리지 않는다 — UE보다
// 정확), 마지막 하나는 수정키로도 빼지 못하고, allowEmpty면 뺄 수 있다. Space는 초점 칸 토글이다.
TEST(UiFramework_SegmentedControlMultiSelection) {
    BasicsBench bench;
    bench.shaper = MakeShaper(bench.allocator);
    auto control =
        SharedPtr<SegmentedControl>::TryMake(bench.allocator, bench.allocator, bench.shaper);
    REQUIRE(bench.shaper && control);
    const SegmentOption options[] = {
        {.value = SegmentA, .text = Text::FromValue("A")},
        {.value = SegmentB, .icon = icons::Search},
        {.value = SegmentC, .text = Text::FromValue("C"), .visible = false}};
    const uint64 initial[] = {SegmentA};
    REQUIRE(control.Value()->Initialize(
        {.options = options, .multiSelect = true, .initial = initial, .fontSize = TestFontSize}));
    CHECK(control.Value()->GetAccessibleRole() == AccessibleRole::Group);
    CHECK(control.Value()->Segment(2)->GetVisibility() == Visibility::Collapsed);
    SegmentLog log(bench.allocator);
    Watch(*control.Value(), log);
    REQUIRE(bench.Make(control.Value()));
    REQUIRE(bench.app.RouteKey(0, input::InputEvent::KeyDown(input::Key::LeftShift)));
    REQUIRE(ClickSegment(bench, *control.Value(), 1));
    CHECK(control.Value()->Values().Size() == 2 && control.Value()->HasValue(SegmentB));
    REQUIRE(log.checks.Size() == 1);
    CHECK(log.checks[0] == Vec2(SegmentB, 1) && !log.changed.HasValue());
    REQUIRE(bench.app.RouteKey(0, input::InputEvent::KeyUp(input::Key::LeftShift)));
    log.checks.Clear();
    // 고른 칸 A를 그냥 누르면 A 하나가 남는다 — B만 Unchecked다.
    REQUIRE(ClickSegment(bench, *control.Value(), 0));
    CHECK(control.Value()->Values().Size() == 1 && *control.Value()->Value() == SegmentA);
    REQUIRE(log.checks.Size() == 1);
    CHECK(log.checks[0] == Vec2(SegmentB, 0));
    // 마지막 하나는 Shift로도 빼지 못한다.
    REQUIRE(bench.app.RouteKey(0, input::InputEvent::KeyDown(input::Key::LeftShift)));
    REQUIRE(ClickSegment(bench, *control.Value(), 0));
    CHECK(control.Value()->HasValue(SegmentA));
    REQUIRE(bench.app.RouteKey(0, input::InputEvent::KeyUp(input::Key::LeftShift)));
    // Space는 초점 칸(→ B)을 토글한다.
    control.Value()->OnKeyEvent(KeyEvent{.input = input::InputEvent::KeyDown(input::Key::Right)});
    CHECK(control.Value()->FocusedSegment() == 1 && control.Value()->Values().Size() == 1);
    control.Value()->OnKeyEvent(
        KeyEvent{.input = input::InputEvent::KeyDown(input::Key::Space), .chord = {.shift = true}});
    CHECK(control.Value()->HasValue(SegmentB) && control.Value()->HasValue(SegmentA));
    // 숨긴 칸은 건너뛴다(끝에서 멈춤).
    control.Value()->OnKeyEvent(KeyEvent{.input = input::InputEvent::KeyDown(input::Key::Right)});
    CHECK(control.Value()->FocusedSegment() == 1);

    auto empty =
        SharedPtr<SegmentedControl>::TryMake(bench.allocator, bench.allocator, bench.shaper);
    REQUIRE(empty);
    REQUIRE(empty.Value()->Initialize({.options = options,
                                       .multiSelect = true,
                                       .allowEmpty = true,
                                       .initial = initial,
                                       .fontSize = TestFontSize}));
    REQUIRE(bench.host->TryAddChild(empty.Value()));
    REQUIRE(bench.Frame());
    REQUIRE(bench.app.RouteKey(0, input::InputEvent::KeyDown(input::Key::LeftShift)));
    REQUIRE(ClickSegment(bench, *empty.Value(), 0));
    CHECK(empty.Value()->Values().IsEmpty() && !empty.Value()->Value().HasValue());
}

// 검사: 선택지 없음·값 겹침·없는 처음 값·없는 SetValues 값·하나 고름에 여럿·빈 집합(allowEmpty
// 아님).
TEST(UiFramework_SegmentedControlValidates) {
    SystemAllocator allocator;
    auto shaper = MakeShaper(allocator);
    REQUIRE(shaper);
    const SegmentOption twice[] = {{.value = SegmentA}, {.value = SegmentA}};
    const SegmentOption options[] = {{.value = SegmentA}, {.value = SegmentB}};
    const uint64 missing[] = {SegmentC};
    const uint64 both[] = {SegmentA, SegmentB};
    auto make = [&]() noexcept {
        auto made = SharedPtr<SegmentedControl>::TryMake(allocator, allocator, shaper);
        return made ? made.Value() : SharedPtr<SegmentedControl>{};
    };
    auto none = make();
    auto dup = make();
    auto bad = make();
    auto good = make();
    REQUIRE(none && dup && bad && good);
    CHECK(none->Initialize({}).Error() == ErrorCode::InvalidArgument);
    CHECK(dup->Initialize({.options = twice}).Error() == ErrorCode::InvalidArgument);
    CHECK(bad->Initialize({.options = options, .initial = missing}).Error() ==
          ErrorCode::InvalidArgument);
    REQUIRE(good->Initialize({.options = options}));
    CHECK(good->Initialize({.options = options}).Error() == ErrorCode::AlreadyExists);
    CHECK(good->SetValues(missing).Error() == ErrorCode::InvalidArgument);
    CHECK(good->SetValues(both).Error() == ErrorCode::InvalidArgument);
    CHECK(good->SetValues({}).Error() == ErrorCode::InvalidArgument);
    REQUIRE(good->SetValues(Span<const uint64>(both + 1, 1)));
    CHECK(*good->Value() == SegmentB);
}

namespace {

// 트리 시험 원본이다: 1(자식 11, 12(자식 121)), 2. 행은 펼침 화살표 자체다.
class ExpanderSource final : public TableRowSource {
public:
    uint32 RootCount() const noexcept override {
        return 2;
    }

    uint64 RootKey(uint32 index) const noexcept override {
        return index + 1;
    }

    uint32 ChildCount(uint64 parent) const noexcept override {
        return parent == 1 ? 2 : (parent == 12 ? 1 : 0);
    }

    uint64 ChildKey(uint64 parent, uint32 index) const noexcept override {
        return parent * 10 + index + 1;
    }

    Result<SharedPtr<Element>> CreateRow(Allocator& allocator) noexcept override {
        auto arrow = SharedPtr<ExpanderArrow>::TryMake(allocator, allocator);
        if (!arrow) {
            return Result<SharedPtr<Element>>::Failure(arrow.Error());
        }

        arrow.Value()->SetDrawWires(true);
        return Result<SharedPtr<Element>>::Success(arrow.Value());
    }

    Result<void> BindRow(Element& row, TableItem item) noexcept override {
        StaticElementCast<ExpanderArrow>(row).Bind(item);
        return Result<void>::Success();
    }
};

const TableItem* FindRow(const TreeView& tree, uint64 key) noexcept {
    static TableItem found;
    for (usize row = 0; row < 16; ++row) {
        const TableItem item = tree.ItemAtRow(row);
        if (item.key == key) {
            found = item;
            return &found;
        }
    }

    return nullptr;
}

ExpanderArrow* RowArrow(TreeView& tree, uint64 key) noexcept {
    for (usize i = 0; i < tree.RowCount(); ++i) {
        auto* arrow = ElementCast<ExpanderArrow>(tree.ChildAt(i));
        if (arrow && arrow->Item().key == key && arrow->GetVisibility() != Visibility::Collapsed) {
            return arrow;
        }
    }

    return nullptr;
}

Vec2 ArrowPoint(const ExpanderArrow& arrow) noexcept {
    const Geometry& geometry = arrow.GetGeometry();
    return geometry.render.Apply(
        {arrow.ArrowOffset() + ExpanderArrowSize * 0.5f, geometry.size.y * 0.5f});
}

} // namespace

// 트리 항목 정보: 자식 있음·펼침·마지막 자식·선 bit(조상에 뒤 형제가 있는 깊이)다.
TEST(UiFramework_TreeViewFillsExpanderItemInfo) {
    BasicsBench bench;
    ExpanderSource source;
    auto tree = SharedPtr<TreeView>::TryMake(bench.allocator, bench.allocator, source);
    REQUIRE(tree && tree.Value()->ExpandAll());
    REQUIRE(bench.Make(tree.Value()));
    const TableItem* one = FindRow(*tree.Value(), 1);
    REQUIRE(one);
    CHECK(one->hasChildren && one->expanded && !one->lastChild && one->wires == 1);
    const TableItem* second = FindRow(*tree.Value(), 12);
    REQUIRE(second);
    CHECK(second->depth == 1 && second->lastChild && second->hasChildren);
    // 12의 조상 1에는 뒤 형제 2가 있다(bit 0), 12 자신은 마지막(bit 1 없음).
    CHECK(second->wires == 1);
    const TableItem* leaf = FindRow(*tree.Value(), 121);
    REQUIRE(leaf);
    CHECK(leaf->depth == 2 && leaf->lastChild && !leaf->hasChildren && leaf->wires == 1);
    const TableItem* two = FindRow(*tree.Value(), 2);
    REQUIRE(two);
    CHECK(two->lastChild && !two->hasChildren && two->wires == 0);
}

// 펼침 화살표: 화살표 칸 누름은 그 키를 접고 펼치며(선택은 그대로), Shift면 자손까지, 들여쓰기 칸
// 누름은 화살표가 처리하지 않는다. 들여쓰기는 깊이 × 10이다.
TEST(UiFramework_ExpanderArrowTogglesTree) {
    BasicsBench bench;
    ExpanderSource source;
    auto tree = SharedPtr<TreeView>::TryMake(bench.allocator, bench.allocator, source);
    REQUIRE(tree && tree.Value()->ExpandAll());
    REQUIRE(bench.Make(tree.Value()));
    ExpanderArrow* nested = RowArrow(*tree.Value(), 12);
    REQUIRE(nested);
    CHECK(nested->ArrowOffset() == ExpanderDefaultIndent);
    CHECK(nested->ComputeDesiredSize(1).x == ExpanderDefaultIndent + ExpanderArrowSize);
    const Vec2 at = ArrowPoint(*nested);
    // 들여쓰기 자리에서는 밝아지지 않고 화살표 칸 위에서만 밝아진다.
    const Vec2 indent = nested->GetGeometry().render.Apply(
        {nested->ArrowOffset() * 0.5f, nested->GetGeometry().size.y * 0.5f});
    REQUIRE(bench.Pointer(PointerEventType::Move, indent));
    CHECK(!nested->IsArrowHovered());
    REQUIRE(bench.Pointer(PointerEventType::Move, at));
    CHECK(nested->IsArrowHovered());
    REQUIRE(bench.Pointer(PointerEventType::Move, indent));
    CHECK(!nested->IsArrowHovered());
    REQUIRE(bench.Pointer(PointerEventType::Down, at));
    REQUIRE(bench.Pointer(PointerEventType::Up, at));
    CHECK(!tree.Value()->IsExpanded(12) && tree.Value()->IsExpanded(1));
    REQUIRE(bench.Frame());
    // Shift+누름은 1과 모든 자손을 토글한다(1이 펼쳐져 있으니 모두 접는다).
    ExpanderArrow* top = RowArrow(*tree.Value(), 1);
    REQUIRE(top);
    REQUIRE(bench.app.RouteKey(0, input::InputEvent::KeyDown(input::Key::LeftShift)));
    const Vec2 topAt = ArrowPoint(*top);
    REQUIRE(bench.Pointer(PointerEventType::Down, topAt));
    REQUIRE(bench.Pointer(PointerEventType::Up, topAt));
    REQUIRE(bench.app.RouteKey(0, input::InputEvent::KeyUp(input::Key::LeftShift)));
    CHECK(!tree.Value()->IsExpanded(1) && !tree.Value()->IsExpanded(12));
    REQUIRE(bench.Frame());
    REQUIRE(bench.Pointer(PointerEventType::Down, topAt));
    REQUIRE(bench.Pointer(PointerEventType::Up, topAt));
    CHECK(tree.Value()->IsExpanded(1) && !tree.Value()->IsExpanded(12));
}

// 펼침 영역: 머리 누름은 토글하고 알린다(펼침 0.1초 CubicOut — 주입 시계), notify를 끄면 알리지
// 않는다, 접힘이 끝나면 본문은 Collapsed다. 최대 높이는 전체를 자르고, 제목에는 셰이퍼가 있어야
// 한다.
TEST(UiFramework_ExpandableAreaTogglesAndAnimates) {
    BasicsBench bench;
    bench.shaper = MakeShaper(bench.allocator);
    auto area = SharedPtr<ExpandableArea>::TryMake(bench.allocator, bench.allocator, bench.shaper);
    auto body = SharedPtr<SizeBox>::TryMake(bench.allocator, bench.allocator);
    REQUIRE(bench.shaper && area && body);
    REQUIRE(body.Value()->SetWidthOverride(50));
    REQUIRE(body.Value()->SetHeightOverride(RolloutBodyHeight));
    REQUIRE(area.Value()->Initialize(
        {.title = Text::FromValue("Details"), .body = body.Value(), .initiallyCollapsed = true}));
    CHECK(area.Value()->Initialize({}).Error() == ErrorCode::AlreadyExists);
    uint32 notified = 0;
    area.Value()->SetOnExpansionChanged(
        ExpandableArea::ExpansionHandler::CreateLambda([&notified](bool) noexcept { ++notified; }));
    REQUIRE(bench.Make(area.Value()));
    CHECK(!area.Value()->IsExpanded());
    CHECK(area.Value()->Rollout()->GetVisibility() == Visibility::Collapsed);
    // 본문 brush를 주지 않으면 본문 틀은 칠하지 않고(흰 바탕이 아니다), 주면 그 brush다.
    const auto* plainBody = ElementCast<Frame>(area.Value()->Rollout()->ChildAt(0));
    REQUIRE(plainBody != nullptr && plainBody->GetStyleBrush());
    CHECK(*plainBody->GetStyleBrush() == StyleBrush::None());
    const StyleBrush bodyBrush = StyleBrush::Color(ThemeSlot::Recessed);
    auto painted =
        SharedPtr<ExpandableArea>::TryMake(bench.allocator, bench.allocator, bench.shaper);
    REQUIRE(painted && painted.Value()->Initialize({.bodyBrush = bodyBrush}));
    const auto* paintedBody = ElementCast<Frame>(painted.Value()->Rollout()->ChildAt(0));
    REQUIRE(paintedBody != nullptr && paintedBody->GetStyleBrush());
    CHECK(*paintedBody->GetStyleBrush() == bodyBrush);
    const float collapsed = area.Value()->ComputeDesiredSize(1).y;
    const Vec2 head = BasicsBench::Center(*area.Value()->HeaderButton());
    REQUIRE(bench.Pointer(PointerEventType::Down, head));
    REQUIRE(bench.Pointer(PointerEventType::Up, head));
    CHECK(area.Value()->IsExpanded() && notified == 1);
    REQUIRE(area.Value()->Rollout()->IsAnimating());
    REQUIRE(bench.Frame());
    REQUIRE(bench.Frame(DefaultExpandableAreaStyle().rolloutSeconds * 0.5));
    CHECK(math::Abs(area.Value()->Rollout()->Scale() - CubicOutHalf) < 1e-4f);
    REQUIRE(bench.Frame(DefaultExpandableAreaStyle().rolloutSeconds * 0.5));
    REQUIRE(bench.Frame());
    CHECK(area.Value()->ComputeDesiredSize(1).y == collapsed + RolloutBodyHeight +
                                                       DefaultExpandableAreaStyle().bodyPadding.y +
                                                       DefaultExpandableAreaStyle().bodyPadding.w);
    // 머리는 펼침 상태를 접근성으로 알린다(초점 노드).
    REQUIRE(area.Value()->HeaderButton()->GetAccessibleState().expanded.HasValue());
    CHECK(*area.Value()->HeaderButton()->GetAccessibleState().expanded);
    // 프로그램 SetExpanded는 UE처럼 바로 바꾼다(애니메이션 없음), notify를 끄면 알리지 않는다.
    area.Value()->SetExpanded(false, false);
    CHECK(notified == 1 && !area.Value()->Rollout()->IsAnimating());
    CHECK(area.Value()->Rollout()->GetVisibility() == Visibility::Collapsed);
    CHECK(!*area.Value()->HeaderButton()->GetAccessibleState().expanded);
    area.Value()->SetExpanded(true);
    CHECK(notified == 2 && area.Value()->Rollout()->Scale() == 1);
    // 본문에 초점이 있을 때 접으면 초점은 머리로 간다.
    auto field = SharedPtr<EditableTextBox>::TryMake(bench.allocator, bench.allocator, bench.shaper,
                                                     Platform{}, false);
    REQUIRE(field && field.Value()->Initialize("", TestFontSize));
    REQUIRE(area.Value()->SetBodyContent(field.Value()));
    REQUIRE(bench.Frame());
    REQUIRE(bench.app.SetFocus(0, *field.Value()));
    area.Value()->SetExpanded(false);
    CHECK(bench.app.GetFocus(0).Get() == area.Value()->HeaderButton());

    auto capped =
        SharedPtr<ExpandableArea>::TryMake(bench.allocator, bench.allocator, bench.shaper);
    auto tall = SharedPtr<SizeBox>::TryMake(bench.allocator, bench.allocator);
    REQUIRE(capped && tall && tall.Value()->SetHeightOverride(500));
    REQUIRE(capped.Value()->Initialize({.title = Text::FromValue("Capped"),
                                        .body = tall.Value(),
                                        .animate = false,
                                        .maxHeight = 60}));
    REQUIRE(bench.host->TryAddChild(capped.Value()));
    REQUIRE(bench.Frame());
    CHECK(capped.Value()->ComputeDesiredSize(1).y == 60);
    auto bare = SharedPtr<ExpandableArea>::TryMake(bench.allocator, bench.allocator,
                                                   SharedPtr<TextShaper>{});
    REQUIRE(bare);
    CHECK(bare.Value()->Initialize({.title = Text::FromValue("No shaper")}).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(capped.Value()->GetAccessibleState().expanded.HasValue());
}

// 본문 채움(fillBody): 본문은 원하는 높이와 상관없이 머리 아래 남은 높이를 모두 쓴다. 기본은 원하는
// 높이 그대로다.
TEST(UiFramework_ExpandableAreaFillsItsSlot) {
    for (const bool fill : {false, true}) {
        BasicsBench bench;
        bench.shaper = MakeShaper(bench.allocator);
        auto area =
            SharedPtr<ExpandableArea>::TryMake(bench.allocator, bench.allocator, bench.shaper);
        auto body = SharedPtr<SizeBox>::TryMake(bench.allocator, bench.allocator);
        REQUIRE(bench.shaper && area && body);
        REQUIRE(body.Value()->SetHeightOverride(RolloutBodyHeight));
        REQUIRE(area.Value()->Initialize({.title = Text::FromValue("Project"),
                                          .body = body.Value(),
                                          .animate = false,
                                          .fillBody = fill}));
        REQUIRE(bench.Make(area.Value()));
        const float head = area.Value()->HeaderButton()->GetGeometry().size.y;
        const float rollout = area.Value()->Rollout()->GetGeometry().size.y;
        if (fill) {
            CHECK(rollout == area.Value()->GetGeometry().size.y - head);
        } else {
            CHECK(rollout < area.Value()->GetGeometry().size.y - head);
        }
    }
}

namespace {

bool TypeText(BasicsBench& bench, StringView text) noexcept {
    for (char c : text) {
        if (!bench.app.RouteKey(0, input::InputEvent::Text(static_cast<uint32>(c)))) {
            return false;
        }
    }

    return true;
}

bool PressKey(BasicsBench& bench, input::Key key) noexcept {
    return static_cast<bool>(bench.app.RouteKey(0, input::InputEvent::KeyDown(key))) &&
           static_cast<bool>(bench.app.RouteKey(0, input::InputEvent::KeyUp(key)));
}

} // namespace

// 문자열 콤보: 고름은 (자리, 글자, 까닭)으로 알리고, 선택지를 바꾸면 같은 글자를 따라가거나 푼다.
TEST(UiFramework_TextComboBoxTracksTextSelection) {
    SystemAllocator allocator;
    auto shaper = MakeShaper(allocator);
    auto combo = SharedPtr<TextComboBox>::TryMake(allocator, allocator, shaper);
    REQUIRE(shaper && combo);
    const StringView options[] = {"Low", "Medium", "High"};
    int32 lastIndex = -2;
    String lastText(allocator);
    CHECK(combo.Value()->Initialize({.options = options, .selected = 3}).Error() ==
          ErrorCode::InvalidArgument);
    REQUIRE(combo.Value()->Initialize(
        {.options = options,
         .selected = 1,
         .onSelectionChanged = TextComboBox::SelectionHandler::CreateLambda(
             [&](int32 index, StringView text, SelectionCause) noexcept {
                 lastIndex = index;
                 (void)lastText.TryAssign(text);
             })}));
    CHECK(combo.Value()->SelectedText() == "Medium" && combo.Value()->OptionCount() == 3);
    REQUIRE(combo.Value()->Select(2));
    CHECK(lastIndex == 2 && lastText.View() == "High");
    const StringView renamed[] = {"High", "Ultra"};
    REQUIRE(combo.Value()->SetOptions(renamed));
    CHECK(combo.Value()->SelectedIndex() == 0 && combo.Value()->SelectedText() == "High");
    const StringView gone[] = {"Ultra"};
    REQUIRE(combo.Value()->SetOptions(gone));
    CHECK(combo.Value()->SelectedIndex() == -1 && lastIndex == -1 && lastText.IsEmpty());
}

namespace {

// 콤보 머리에 보이는 글자다(없으면 빈 글자).
StringView ComboHeaderText(const TextComboBox& combo) noexcept {
    const ComboBox* inner = combo.Combo();
    const auto* label = inner != nullptr && inner->ChildCount() > 0
                            ? ElementCast<TextLabel>(inner->ChildAt(0))
                            : nullptr;
    return label != nullptr ? label->GetText() : StringView{};
}

} // namespace

// 고름이 없으면 머리에 emptyText를 보이고, 고르면 선택지 글자로 바뀌며, 선택지가 사라져 고름이
// 풀리면 다시 emptyText다. 문구를 바꾸면 고름이 없을 때만 바로 다시 보인다(고름 사건은 없다).
TEST(UiFramework_TextComboBoxShowsEmptyTextWithoutASelection) {
    SystemAllocator allocator;
    auto shaper = MakeShaper(allocator);
    auto made = SharedPtr<TextComboBox>::TryMake(allocator, allocator, shaper);
    REQUIRE(shaper && made);
    TextComboBox& combo = *made.Value();
    CHECK(combo.SetEmptyText(Invariant("Early")).Error() == ErrorCode::NotReady);
    const StringView options[] = {"Low", "High"};
    int32 events = 0;
    REQUIRE(
        combo.Initialize({.options = options,
                          .onSelectionChanged = TextComboBox::SelectionHandler::CreateLambda(
                              [&events](int32, StringView, SelectionCause) noexcept { ++events; }),
                          .emptyText = Invariant("Multiple Values")}));
    CHECK(ComboHeaderText(combo) == "Multiple Values");
    REQUIRE(combo.SetEmptyText(Invariant("Other")));
    CHECK(ComboHeaderText(combo) == "Other" && events == 0);
    REQUIRE(combo.Select(1));
    CHECK(ComboHeaderText(combo) == "High" && events == 1);
    REQUIRE(combo.SetEmptyText(Invariant("Gone")));
    CHECK(ComboHeaderText(combo) == "High");
    const StringView rest[] = {"Low"};
    REQUIRE(combo.SetOptions(rest));
    CHECK(combo.SelectedIndex() == -1 && ComboHeaderText(combo) == "Gone");
    REQUIRE(combo.SetEmptyText(Text()));
    CHECK(ComboHeaderText(combo).IsEmpty());
}

// EnableEllipsis는 표지·넘침 정책·자르기·전체 글 툴팁을 한 번에 건다.
TEST(UiFramework_EnableEllipsisSetsUpTheLabel) {
    SystemAllocator allocator;
    auto shaper = MakeShaper(allocator);
    REQUIRE(shaper);
    auto label = MakePlainLabel(allocator, shaper, Text::FromValue("A long asset name"), 10);
    REQUIRE(label);
    REQUIRE(EnableEllipsis(*label.Value(), allocator, shaper, 10));
    CHECK(label.Value()->GetOverflow() == TextOverflow::End);
    CHECK(label.Value()->HasToolTip());
    CHECK(EnableEllipsis(*label.Value(), allocator, {}, 10).Error() == ErrorCode::InvalidArgument);
}

namespace {

// 콤보 툴팁 시험의 선택지 크기다.
constexpr Vec2 ComboTipOptionSize{40, 12};

// TextComboBox 툴팁 경고를 센다(빈 Text는 경고하지 않는다 — 31.7절 개정 3).
class ComboTipWarningSink final : public RuntimeLogSink {
public:
    Result<void> Write(const LogEvent& event) noexcept override {
        if ((event.level == LogLevel::Warning || event.level == LogLevel::Error) &&
            event.category == "UiFramework.TextComboBox") {
            ++warnings;
        }

        return Result<void>::Success();
    }

    uint32 warnings = 0;
};

// element 아래 첫 TextLabel이다(깊이 우선).
const TextLabel* FindComboTipLabel(const Element& element) noexcept {
    if (const auto* label = ElementCast<TextLabel>(&element)) {
        return label;
    }

    for (usize i = 0; i < element.ChildCount(); ++i) {
        if (const Element* child = element.ChildAt(i)) {
            if (const TextLabel* found = FindComboTipLabel(*child)) {
                return found;
            }
        }
    }

    return nullptr;
}

// owner의 툴팁을 만들어 그 글자가 expected인지 본다.
bool ComboTipShows(Element& owner, StringView expected) noexcept {
    if (!owner.HasToolTip()) {
        return false;
    }

    auto tip = owner.MakeToolTip();
    const TextLabel* label = tip && tip.Value() ? FindComboTipLabel(*tip.Value()) : nullptr;
    return label != nullptr && label->GetText() == expected;
}

// 열린 콤보 목록의 행 묶음이다(SizeBox → 바탕 Frame → ScrollView → 행 묶음).
Element* ComboTipRows(ComboBox& combo) noexcept {
    Element* node = combo.MenuContent();
    for (int32 depth = 0; depth < 3 && node != nullptr; ++depth) {
        node = node->ChildCount() == 1 ? node->ChildAt(0) : nullptr;
    }

    return node;
}

constexpr float ComboTipHalf = 0.5f;

// hover 시험 배치: 목록이 아래로 펼쳐질 자리가 있는 영역과 그 왼쪽 위의 콤보 칸이다.
constexpr Vec2 ComboTipHoverArea{400, 400};
constexpr Vec4 ComboTipHoverSlot{10, 10, 120, 24};

// 창 좌표의 Element 가운데다. 팝업 층 행은 render 변환이 아니라 창 영역으로 가리킨다.
Optional<Vec2> ComboTipWindowCenter(const Element& element) noexcept {
    auto bounds = element.GetGeometry().WindowBounds();
    if (!bounds) {
        return {};
    }

    return (bounds.Value().min + bounds.Value().max) * ComboTipHalf;
}

// 0과 3은 문구, 1은 기본 생성 Text, 2는 빈 원문이다.
Text ComboTipFor(usize index) noexcept {
    switch (index) {
    case 0:
        return Text::FromValue("Tip 0");
    case 2:
        return Text::FromValue("");
    case 3:
        return Text::FromValue("Tip 3");
    default:
        return Text();
    }
}

Result<SharedPtr<Element>> MakeComboTipOption(Allocator& allocator) noexcept {
    auto frame = SharedPtr<Frame>::TryMake(allocator, allocator);
    if (!frame) {
        return Result<SharedPtr<Element>>::Failure(frame.Error());
    }

    frame.Value()->SetDesiredSize(ComboTipOptionSize);
    return Result<SharedPtr<Element>>::Success(frame.Value());
}

} // namespace

// 문자열 콤보 선택지별 툴팁(31.7절 개정 3 — UE SEnumComboBox): 처음 고른 값부터 머리(안쪽
// ComboBox)에 그 문구, 펼친 행마다 그 문구, 빈 Text·기본 생성 Text는 툴팁 없음(경고 없음), 고름을
// 따라 바뀌고, SetOptions가 번호를 옮기면 새 번호의 문구, 고름이 풀리면 뗀다. 같은 번호를 다시
// 고르면 다시 달지 않는다. 호출자가 TextComboBox에 단 툴팁은 그대로다.
TEST(UiFramework_TextComboBoxOptionToolTipsFollowRowsAndSelection) {
    BasicsBench bench;
    ComboTipWarningSink sink;
    LogSystemConfig config;
    config.mode = LogMode::Manual;
    config.globalMinimum = LogLevel::Trace;
    LogSystem logs(bench.allocator, config);
    REQUIRE(logs.AddSink(sink));
    REQUIRE(logs.Start());
    bench.shaper = MakeShaper(bench.allocator);
    auto combo = SharedPtr<TextComboBox>::TryMake(bench.allocator, bench.allocator, bench.shaper);
    REQUIRE(bench.shaper && combo);
    const StringView options[] = {"Low", "Medium", "High", "Ultra"};
    REQUIRE(
        combo.Value()->Initialize({.options = options,
                                   .selected = 3,
                                   .toolTipFor = TextComboBox::LabelFactory::CreateLambda(
                                       [](usize index) noexcept { return ComboTipFor(index); })}));
    REQUIRE(
        SetTextToolTip(*combo.Value(), bench.allocator, bench.shaper, Text::FromValue("Outer")));
    REQUIRE(bench.Make(combo.Value()));
    ComboBox* inner = combo.Value()->Combo();
    REQUIRE(inner != nullptr);
    // 처음 고른 값(3)의 문구가 머리에 있다. 호출자 툴팁은 바깥에 그대로다.
    CHECK(ComboTipShows(*inner, "Tip 3"));
    CHECK(ComboTipShows(*combo.Value(), "Outer"));

    // 펼친 행: 0·3은 문구, 1(기본 생성)·2(빈 원문)는 없음.
    REQUIRE(inner->Open());
    REQUIRE(bench.Frame());
    Element* rows = ComboTipRows(*inner);
    REQUIRE(rows != nullptr && rows->ChildCount() == 4);
    CHECK(ComboTipShows(*rows->ChildAt(0), "Tip 0"));
    CHECK(!rows->ChildAt(1)->HasToolTip() && !rows->ChildAt(2)->HasToolTip());
    CHECK(ComboTipShows(*rows->ChildAt(3), "Tip 3"));
    inner->Close();

    // 고름을 따라간다. 같은 번호를 다시 고르면 다시 달지 않는다.
    REQUIRE(combo.Value()->Select(1));
    CHECK(!inner->HasToolTip());
    REQUIRE(combo.Value()->Select(0));
    CHECK(ComboTipShows(*inner, "Tip 0"));
    const uint64 revision = inner->ToolTipRevision();
    REQUIRE(combo.Value()->Select(0));
    CHECK(inner->ToolTipRevision() == revision);
    // 같은 목록으로 SetOptions해도 문구가 같으면 다시 달지 않는다(hover 중인 툴팁을 끊지 않는다).
    REQUIRE(combo.Value()->SetOptions(options));
    CHECK(inner->ToolTipRevision() == revision && ComboTipShows(*inner, "Tip 0"));

    // SetOptions가 고른 글자(Low)를 3번으로 옮기면 3번의 문구다(옮김은 사건이 없다).
    const StringView moved[] = {"Ultra", "High", "Medium", "Low"};
    REQUIRE(combo.Value()->SetOptions(moved));
    CHECK(combo.Value()->SelectedIndex() == 3 && ComboTipShows(*inner, "Tip 3"));
    // 고른 글자가 없어지면 고름이 풀리고 툴팁을 뗀다.
    const StringView gone[] = {"Ultra"};
    REQUIRE(combo.Value()->SetOptions(gone));
    CHECK(combo.Value()->SelectedIndex() == -1 && !inner->HasToolTip());
    CHECK(ComboTipShows(*combo.Value(), "Outer"));
    (void)logs.Pump();
    CHECK(sink.warnings == 0);
    bench.app.SetRoot({});
    logs.Stop();
}

// 콤보가 글자보다 좁으면 글자를 제 칸에서 자른다(화살표 위로 넘치지 않는다 — 31.7절 개정 4).
TEST(UiFramework_TextComboBoxClipsNarrowLabel) {
    BasicsBench bench;
    bench.shaper = MakeShaper(bench.allocator);
    auto combo = SharedPtr<TextComboBox>::TryMake(bench.allocator, bench.allocator, bench.shaper);
    auto host = SharedPtr<AnchorCanvas>::TryMake(bench.allocator, bench.allocator);
    REQUIRE(bench.shaper && combo && host);
    const StringView options[] = {"A label that is far wider than the combo"};
    REQUIRE(combo.Value()->Initialize({.options = options, .selected = 0}));
    REQUIRE(
        host.Value()->TryAddSlot(combo.Value(), {.offset = Vec4(10, 10, 60, 24), .alignment = {}}));
    const auto frame = [&bench]() noexcept {
        bench.app.BeginFrame();
        return bench.app.UpdatePaintCache(Geometry::Root(ComboTipHoverArea, {}), 1).IsOk();
    };
    bench.app.SetRoot(host.Value());
    REQUIRE(frame());
    const TextLabel* label = FindComboTipLabel(*combo.Value()->Combo());
    REQUIRE(label != nullptr);
    CHECK(label->GetEffectiveClipping() == ElementClipping::ClipToBounds &&
          label->GetGeometry().size.x < 60);

    // 넉넉하면 자르지 않는다(그리기 묶음을 나누지 않는다).
    const StringView small[] = {"A"};
    REQUIRE(combo.Value()->SetOptions(small) && combo.Value()->Select(0) && frame());
    label = FindComboTipLabel(*combo.Value()->Combo());
    REQUIRE(label != nullptr);
    CHECK(label->GetEffectiveClipping() == ElementClipping::Inherit);
    bench.app.SetRoot({});
}

// toolTipFor가 없으면 머리·행 모두 툴팁이 없다(지금과 같다).
TEST(UiFramework_TextComboBoxWithoutToolTipForHasNone) {
    BasicsBench bench;
    bench.shaper = MakeShaper(bench.allocator);
    auto combo = SharedPtr<TextComboBox>::TryMake(bench.allocator, bench.allocator, bench.shaper);
    REQUIRE(bench.shaper && combo);
    const StringView options[] = {"Low", "High"};
    REQUIRE(combo.Value()->Initialize({.options = options, .selected = 0}));
    REQUIRE(bench.Make(combo.Value()));
    ComboBox* inner = combo.Value()->Combo();
    REQUIRE(inner != nullptr);
    CHECK(!inner->HasToolTip() && !combo.Value()->HasToolTip());
    REQUIRE(inner->Open());
    REQUIRE(bench.Frame());
    Element* rows = ComboTipRows(*inner);
    REQUIRE(rows != nullptr && rows->ChildCount() == 2);
    CHECK(!rows->ChildAt(0)->HasToolTip() && !rows->ChildAt(1)->HasToolTip());
    bench.app.SetRoot({});
}

// 행 꾸미기(31.7절 개정 3): 펼칠 때마다 행마다 한 번 번호 순서로 불리고(거르기로 접힌 행 포함),
// 실패하면 그 오류로 목록을 열지 못한다.
TEST(UiFramework_ComboBoxDecorateRowRunsPerRowAndFailsTheOpen) {
    constexpr usize Count = 4;
    BasicsBench bench;
    auto combo = SharedPtr<ComboBox>::TryMake(bench.allocator, bench.allocator);
    REQUIRE(combo);
    Allocator* memory = &bench.allocator;
    Array<usize> calls(bench.allocator);
    bool fail = false;
    REQUIRE(combo.Value()->Construct(
        {.count = Count,
         .selected = 0,
         .makeOption = ComboBox::MakeOption::CreateLambda(
             [memory](usize, bool) noexcept { return MakeComboTipOption(*memory); }),
         .decorateRow = ComboBox::DecorateRow::CreateLambda(
             [&calls, &fail](usize index, Element& row) noexcept -> Result<void> {
                 if (fail && index == 2) {
                     return Result<void>::Failure(ErrorCode::OutOfMemory);
                 }

                 // 행은 아직 목록에 붙지 않았다.
                 if (row.Parent() != nullptr) {
                     return Result<void>::Failure(ErrorCode::InvalidArgument);
                 }

                 return calls.TryPushBack(index);
             })}));
    combo.Value()->SetOptionFilter(
        Delegate<bool(usize)>::CreateLambda([](usize index) noexcept { return index != 1; }));
    REQUIRE(bench.Make(combo.Value()));
    REQUIRE(combo.Value()->Open());
    REQUIRE(calls.Size() == Count);
    for (usize i = 0; i < Count; ++i) {
        CHECK(calls[i] == i);
    }

    // 다시 펼치면 새 행을 다시 꾸민다.
    combo.Value()->Close();
    REQUIRE(combo.Value()->Open());
    CHECK(calls.Size() == Count * 2);
    combo.Value()->Close();

    // 실패는 목록 열기 실패다. 실패 뒤에도 다시 열 수 있다.
    fail = true;
    auto failed = combo.Value()->Open();
    CHECK(!failed && failed.Error() == ErrorCode::OutOfMemory);
    CHECK(!combo.Value()->IsOpen());
    fail = false;
    REQUIRE(combo.Value()->Open());
    CHECK(combo.Value()->IsOpen());
    bench.app.SetRoot({});
}

// 실제 hover 경로: 머리 위에서는 안쪽 콤보의 고른 값 문구가 열리고(바깥 호출자 툴팁이 아니다),
// 펼친 목록의 툴팁 없는 행은 머리 툴팁을 물려받지 않는다(팝업 층은 콤보 아래가 아니다).
// 목록이 창 안에 펼쳐지게 넓은 영역의 AnchorCanvas에 콤보를 제 크기로 둔다(100x100 시험대에서는
// 콤보가 창을 채워 목록이 창 밖에 놓인다).
TEST(UiFramework_TextComboBoxHoverShowsSelectedOptionToolTip) {
    BasicsBench bench;
    bench.shaper = MakeShaper(bench.allocator);
    auto combo = SharedPtr<TextComboBox>::TryMake(bench.allocator, bench.allocator, bench.shaper);
    auto host = SharedPtr<Overlay>::TryMake(bench.allocator, bench.allocator);
    auto canvas = SharedPtr<AnchorCanvas>::TryMake(bench.allocator, bench.allocator);
    REQUIRE(bench.shaper && combo && host && canvas);
    const StringView options[] = {"Low", "Medium", "High", "Ultra"};
    REQUIRE(
        combo.Value()->Initialize({.options = options,
                                   .selected = 3,
                                   .toolTipFor = TextComboBox::LabelFactory::CreateLambda(
                                       [](usize index) noexcept { return ComboTipFor(index); })}));
    REQUIRE(
        SetTextToolTip(*combo.Value(), bench.allocator, bench.shaper, Text::FromValue("Outer")));
    REQUIRE(host.Value()->TryAddChild(canvas.Value()));
    REQUIRE(
        canvas.Value()->TryAddSlot(combo.Value(), {.offset = ComboTipHoverSlot, .alignment = {}}));
    bench.app.SetClock(bench.clock.Function());
    bench.app.SetRoot(host.Value());
    const auto frame = [&bench](double seconds = 0) noexcept {
        bench.clock.Advance(seconds);
        bench.app.BeginFrame();
        return static_cast<bool>(
            bench.app.UpdatePaintCache(Geometry::Root(ComboTipHoverArea, {}), 1));
    };
    REQUIRE(frame());
    ComboBox* inner = combo.Value()->Combo();
    REQUIRE(inner != nullptr);
    const Optional<Vec2> header = ComboTipWindowCenter(*inner);
    REQUIRE(header);
    const double wait = bench.app.ToolTipDelay() + 1;
    REQUIRE(bench.Pointer(PointerEventType::Move, header.Value()));
    REQUIRE(frame(wait));
    REQUIRE(frame());
    CHECK(bench.app.IsToolTipOpen(0) && bench.shaper->last.View() == "Tip 3");
    bench.app.CloseToolTip(0);

    // 펼친 목록: 0번 행 위에서는 그 문구가 열리고, 툴팁 없는 1번 행 위에서는 열리지 않는다
    // (0번을 먼저 봐서 행 hover가 실제로 닿는 것을 확인한다).
    REQUIRE(inner->Open());
    REQUIRE(frame());
    Element* rows = ComboTipRows(*inner);
    REQUIRE(rows != nullptr && rows->ChildCount() == 4);
    const Optional<Vec2> first = ComboTipWindowCenter(*rows->ChildAt(0));
    const Optional<Vec2> second = ComboTipWindowCenter(*rows->ChildAt(1));
    REQUIRE(first && second);
    Element* hitFirst = bench.app.HitTest(first.Value());
    Element* hitSecond = bench.app.HitTest(second.Value());
    REQUIRE(hitFirst != nullptr && hitFirst->IsWithin(*rows->ChildAt(0)));
    REQUIRE(hitSecond != nullptr && hitSecond->IsWithin(*rows->ChildAt(1)));
    REQUIRE(bench.Pointer(PointerEventType::Move, first.Value()));
    REQUIRE(frame(wait));
    REQUIRE(frame());
    CHECK(bench.app.IsToolTipOpen(0) && bench.shaper->last.View() == "Tip 0");
    bench.app.CloseToolTip(0);
    REQUIRE(bench.Pointer(PointerEventType::Move, second.Value()));
    REQUIRE(frame(wait));
    REQUIRE(frame());
    CHECK(!bench.app.IsToolTipOpen(0));
    bench.app.SetRoot({});
}

// 편집 콤보: 고른 항목이 없으면 지우기·이름 바꾸기가 꺼지고, 이름 바꾸기 중에는 더하기도 꺼진다.
// 확인은 OnRenamed로 알리고 Escape는 알리지 않는다.
TEST(UiFramework_EditableComboBoxRenamesWithConfirmAndEscape) {
    BasicsBench bench;
    bench.shaper = MakeShaper(bench.allocator);
    auto combo = SharedPtr<EditableComboBox>::TryMake(bench.allocator, bench.allocator,
                                                      bench.shaper, Platform{});
    REQUIRE(bench.shaper && combo);
    const StringView options[] = {"One", "Two"};
    uint32 adds = 0;
    uint32 renames = 0;
    String renamed(bench.allocator);
    REQUIRE(combo.Value()->Initialize(
        {.options = options,
         .fontSize = TestFontSize,
         .onAdd = Delegate<void()>::CreateLambda([&adds]() noexcept { ++adds; }),
         .onGetEditableText =
             EditableComboBox::EditableTextFactory::CreateLambda([&](String& out) noexcept {
                 return static_cast<bool>(out.TryAssign(combo.Value()->Combo()->SelectedText()));
             }),
         .onRenamed = EditableComboBox::RenameHandler::CreateLambda(
             [&](StringView text, TextCommitReason) noexcept {
                 ++renames;
                 (void)renamed.TryAssign(text);
             })}));
    REQUIRE(bench.Make(combo.Value()));
    CHECK(!combo.Value()->RemoveButton()->IsEnabled() &&
          !combo.Value()->RenameButton()->IsEnabled());
    CHECK(combo.Value()->BeginRename().Error() == ErrorCode::NotReady);
    REQUIRE(combo.Value()->Combo()->Select(0));
    CHECK(combo.Value()->RemoveButton()->IsEnabled() && combo.Value()->RenameButton()->IsEnabled());
    REQUIRE(combo.Value()->BeginRename());
    CHECK(combo.Value()->IsRenaming() && !combo.Value()->AddButton()->IsEnabled());
    CHECK(combo.Value()->RenameBox()->Editor().GetText() == "One");
    REQUIRE(bench.Frame());
    const Vec2 confirm = BasicsBench::Center(*combo.Value()->ConfirmButton());
    REQUIRE(bench.Pointer(PointerEventType::Down, confirm));
    REQUIRE(bench.Pointer(PointerEventType::Up, confirm));
    CHECK(!combo.Value()->IsRenaming() && renames == 1 && renamed.View() == "One");
    REQUIRE(bench.Frame());
    REQUIRE(combo.Value()->BeginRename());
    REQUIRE(PressKey(bench, input::Key::Escape));
    CHECK(!combo.Value()->IsRenaming() && renames == 1);
    REQUIRE(bench.Frame());
    const Vec2 add = BasicsBench::Center(*combo.Value()->AddButton());
    REQUIRE(bench.Pointer(PointerEventType::Down, add));
    REQUIRE(bench.Pointer(PointerEventType::Up, add));
    CHECK(adds == 1);
}

// Escape는 한 번에 하나만 한다: 선택 풀기, 처음 글로 되돌리기, 편집 끝내기(Cleared로 한 번 확정).
// 그다음 Escape는 바깥으로 간다.
TEST(UiFramework_EditableTextBoxEscapeEndsTheEditLast) {
    uint32 commits = 0;
    TextCommitReason last = TextCommitReason::Enter;
    BasicsBench bench;
    bench.shaper = MakeShaper(bench.allocator);
    auto box = SharedPtr<EditableTextBox>::TryMake(bench.allocator, bench.allocator, bench.shaper,
                                                   Platform{}, false);
    REQUIRE(bench.shaper && box && box.Value()->Initialize("ab", TestFontSize));
    EditableText& editor = box.Value()->Editor();
    editor.SetRevertTextOnEscape(true);
    editor.SetOnTextCommitted(Delegate<void(StringView, TextCommitReason)>::CreateLambda(
        [&](StringView, TextCommitReason reason) noexcept {
            ++commits;
            last = reason;
        }));
    REQUIRE(bench.Make(box.Value()));
    REQUIRE(bench.app.SetFocus(0, *box.Value()));
    CHECK(editor.IsFocused());
    REQUIRE(PressKey(bench, input::Key::End));
    REQUIRE(TypeText(bench, "c"));
    REQUIRE(bench.app.RouteKey(0, input::InputEvent::KeyDown(input::Key::LeftShift)));
    REQUIRE(PressKey(bench, input::Key::Left));
    REQUIRE(bench.app.RouteKey(0, input::InputEvent::KeyUp(input::Key::LeftShift)));

    REQUIRE(PressKey(bench, input::Key::Escape));
    CHECK(editor.GetText() == "abc" && editor.IsFocused() && commits == 0);
    REQUIRE(PressKey(bench, input::Key::Escape));
    CHECK(editor.GetText() == "ab" && editor.IsFocused() && commits == 0);
    // 되돌린 글이 선택됐으면 그것부터 푼다.
    for (uint32 press = 0; press < 2 && editor.IsFocused(); ++press) {
        REQUIRE(PressKey(bench, input::Key::Escape));
    }

    CHECK(!editor.IsFocused() && commits == 1 && last == TextCommitReason::Cleared);
    CHECK(bench.app.GetFocus(0).Get() == box.Value().Get());
    REQUIRE(PressKey(bench, input::Key::Escape));
    CHECK(commits == 1);
    // 상자에 다시 초점을 주면 편집기가 받는다.
    REQUIRE(bench.app.SetFocus(0, *box.Value()));
    CHECK(editor.IsFocused());
}

// 제안 상자: 타자는 목록을 열고, ↓·↑는 고름과 상자 글자를 옮기며 끝 다음은 원문, Tab은 고르기만 →
// 확정, Escape는 원문, 닫힌 팝업의 ↑는 이력 마지막, Enter는 지금 글자로 확정한다(한 번씩).
TEST(UiFramework_SuggestionTextBoxKeyboard) {
    // 기록은 시험대보다 먼저 만들어 나중에 풀린다 — 시험대가 풀릴 때 초점을 잃은 편집기가
    // FocusLost로 확정해 기록에 쓴다.
    SystemAllocator logAllocator;
    uint32 commits = 0;
    String committed(logAllocator);
    BasicsBench bench;
    bench.shaper = MakeShaper(bench.allocator);
    auto box = SharedPtr<SuggestionTextBox>::TryMake(bench.allocator, bench.allocator, bench.shaper,
                                                     Platform{});
    REQUIRE(bench.shaper && box);
    REQUIRE(box.Value()->Initialize(
        {.fontSize = TestFontSize,
         .onShowingSuggestions = SuggestionTextBox::SuggestionFactory::CreateLambda(
             [&bench](StringView text, Array<String>& out) noexcept {
                 if (!text.StartsWith("a", StringComparison::CaseSensitive)) {
                     return;
                 }

                 const StringView words[] = {"apple", "apricot"};
                 for (StringView word : words) {
                     String copy(bench.allocator);
                     if (copy.TryAssign(word)) {
                         (void)out.TryPushBack(Move(copy));
                     }
                 }
             }),
         .onShowingHistory =
             SuggestionTextBox::HistoryFactory::CreateLambda([&bench](Array<String>& out) noexcept {
                 const StringView past[] = {"first", "last"};
                 for (StringView word : past) {
                     String copy(bench.allocator);
                     if (copy.TryAssign(word)) {
                         (void)out.TryPushBack(Move(copy));
                     }
                 }
             }),
         .onTextCommitted = SuggestionTextBox::CommitHandler::CreateLambda(
             [&](StringView text, TextCommitReason) noexcept {
                 ++commits;
                 (void)committed.TryAssign(text);
             })}));
    REQUIRE(bench.Make(box.Value()));
    REQUIRE(bench.app.SetFocus(0, *box.Value()->Box()));
    REQUIRE(TypeText(bench, "a"));
    CHECK(box.Value()->IsShowingSuggestions() && box.Value()->Suggestions().Size() == 2);
    CHECK(box.Value()->SelectedSuggestion() == -1);
    REQUIRE(PressKey(bench, input::Key::Down));
    CHECK(box.Value()->SelectedSuggestion() == 0 && box.Value()->GetText() == "apple");
    REQUIRE(PressKey(bench, input::Key::Down));
    REQUIRE(PressKey(bench, input::Key::Down));
    CHECK(box.Value()->SelectedSuggestion() == -1 && box.Value()->GetText() == "a");
    // Tab: 고른 것이 없으면 첫 제안을 고르기만 하고, 다시 누르면 확정한다.
    REQUIRE(PressKey(bench, input::Key::Tab));
    CHECK(box.Value()->SelectedSuggestion() == 0 && commits == 0 &&
          box.Value()->IsShowingSuggestions());
    REQUIRE(PressKey(bench, input::Key::Tab));
    CHECK(commits == 1 && committed.View() == "apple" && !box.Value()->IsShowingSuggestions());
    // Escape는 팝업을 닫고 입력한 원문으로 돌린다(확정 없음).
    REQUIRE(TypeText(bench, "x"));
    REQUIRE(box.Value()->IsShowingSuggestions());
    REQUIRE(PressKey(bench, input::Key::Down));
    REQUIRE(PressKey(bench, input::Key::Escape));
    CHECK(box.Value()->GetText() == "applex" && commits == 1 &&
          !box.Value()->IsShowingSuggestions());
    // 닫힌 팝업의 ↑는 이력의 마지막을 고른다.
    REQUIRE(PressKey(bench, input::Key::Up));
    CHECK(box.Value()->IsShowingSuggestions() && box.Value()->GetText() == "last");
    // Enter는 지금 글자로 한 번 확정하고 닫는다.
    REQUIRE(PressKey(bench, input::Key::Enter));
    CHECK(commits == 2 && committed.View() == "last" && !box.Value()->IsShowingSuggestions());
}

// 콘솔 꼴 목록: 높이와 최소 폭이 정한 값이고, 친 글자와 같은 자리를 모두 강조하며, 행마다 설명이
// 툴팁으로 달린다.
TEST(UiFramework_SuggestionTextBoxShowsAConsoleStyleList) {
    constexpr float ListHeight = 40;
    constexpr float ListWidth = 70;
    BasicsBench bench;
    bench.shaper = MakeShaper(bench.allocator);
    auto box = SharedPtr<SuggestionTextBox>::TryMake(bench.allocator, bench.allocator, bench.shaper,
                                                     Platform{});
    REQUIRE(bench.shaper && box);
    CHECK(box.Value()->Initialize({.listHeight = -1}).Error() == ErrorCode::InvalidArgument);
    REQUIRE(box.Value()->Initialize(
        {.fontSize = TestFontSize,
         .listFont = FontStyle{.typeface = Typeface::Mono, .size = TestFontSize},
         .listHeight = ListHeight,
         .listMinWidth = ListWidth,
         .toolTipFor = SuggestionTextBox::SuggestionToolTip::CreateLambda(
             [](StringView name) noexcept {
                 return name == "banana" ? Text::FromValue("A yellow fruit") : Text();
             }),
         .onShowingSuggestions = SuggestionTextBox::SuggestionFactory::CreateLambda(
             [&bench](StringView, Array<String>& out) noexcept {
                 const StringView words[] = {"banana", "apple"};
                 for (StringView word : words) {
                     String copy(bench.allocator);
                     if (copy.TryAssign(word)) {
                         (void)out.TryPushBack(Move(copy));
                     }
                 }
             })}));
    REQUIRE(bench.Make(box.Value()));
    REQUIRE(bench.app.SetFocus(0, *box.Value()->Box()));
    REQUIRE(TypeText(bench, "A"));
    REQUIRE(bench.Frame() && box.Value()->SuggestionRow(0) != nullptr);
    Element* const row = box.Value()->SuggestionRow(0);
    const SizeBox* list = nullptr;
    for (const Element* at = row; at != nullptr && list == nullptr; at = at->Parent()) {
        list = ElementCast<SizeBox>(at);
    }

    REQUIRE(list != nullptr);
    CHECK(list->GetDesiredSize().y == ListHeight && list->GetDesiredSize().x >= ListWidth);
    String tip(bench.allocator);
    REQUIRE(row->GetToolTipText(tip));
    CHECK(tip.View() == "A yellow fruit" && row->HasToolTip());
    CHECK(!box.Value()->SuggestionRow(1)->HasToolTip());

    const TextLabel* label = nullptr;
    for (const Element* at = row; at != nullptr && label == nullptr;) {
        at = at->ChildCount() > 0 ? at->ChildAt(0) : nullptr;
        label = ElementCast<TextLabel>(at);
    }

    REQUIRE(label != nullptr);
    const Span<const LabelDecoration> marks = label->Decorations();
    REQUIRE(marks.Size() == 6);
    for (usize at = 0; at < marks.Size(); ++at) {
        CHECK(marks[at].highlight.HasValue() == (at % 2 == 1));
    }
}

namespace {

// 깊은 사슬 원본이다: 마디 k(1..DeepTreeDepth)는 자식 [k + 1, 잎]을 가진다 — 사슬 자식에는 늘 뒤
// 형제(잎)가 있다.
constexpr uint32 DeepTreeDepth = 70;
constexpr uint64 DeepLeafKey = 1000000;

class DeepSource final : public TableRowSource {
public:
    uint32 RootCount() const noexcept override {
        return 1;
    }

    uint64 RootKey(uint32) const noexcept override {
        return 1;
    }

    uint32 ChildCount(uint64 parent) const noexcept override {
        return parent >= 1 && parent < DeepTreeDepth ? 2 : 0;
    }

    uint64 ChildKey(uint64 parent, uint32 index) const noexcept override {
        return index == 0 ? parent + 1 : DeepLeafKey + parent;
    }

    Result<SharedPtr<Element>> CreateRow(Allocator& allocator) noexcept override {
        auto arrow = SharedPtr<ExpanderArrow>::TryMake(allocator, allocator);
        if (!arrow) {
            return Result<SharedPtr<Element>>::Failure(arrow.Error());
        }

        return Result<SharedPtr<Element>>::Success(arrow.Value());
    }

    Result<void> BindRow(Element& row, TableItem item) noexcept override {
        StaticElementCast<ExpanderArrow>(row).Bind(item);
        if (item.key == DeepTreeDepth) {
            deepest = item;
        }

        return Result<void>::Success();
    }

    TableItem deepest{};
};

} // namespace

// 키보드 자리는 처음 값·SetValues의 첫 칸을 따른다. 알림 콜백 안의 SetValues는 안전하다(알림은
// 사본을 돈다).
TEST(UiFramework_SegmentedControlFocusFollowsValuesAndSurvivesReentry) {
    SystemAllocator allocator;
    auto shaper = MakeShaper(allocator);
    auto control = SharedPtr<SegmentedControl>::TryMake(allocator, allocator, shaper);
    REQUIRE(shaper && control);
    const SegmentOption options[] = {{.value = SegmentA, .text = Text::FromValue("A")},
                                     {.value = SegmentB, .text = Text::FromValue("B")},
                                     {.value = SegmentC, .text = Text::FromValue("C")}};
    const uint64 last[] = {SegmentC};
    REQUIRE(control.Value()->Initialize({.options = options, .initial = last}));
    CHECK(control.Value()->FocusedSegment() == 2);
    control.Value()->OnKeyEvent(KeyEvent{.input = input::InputEvent::KeyDown(input::Key::Right)});
    CHECK(*control.Value()->Value() == SegmentC);
    control.Value()->OnKeyEvent(KeyEvent{.input = input::InputEvent::KeyDown(input::Key::Left)});
    CHECK(*control.Value()->Value() == SegmentB);
    const uint64 first[] = {SegmentA};
    REQUIRE(control.Value()->SetValues(first));
    CHECK(control.Value()->FocusedSegment() == 0);
    // 알림 안에서 다른 값으로 되돌려도 반복이 깨지지 않는다.
    uint32 checks = 0;
    SegmentedControl* raw = control.Value().Get();
    control.Value()->SetOnValueChecked(SegmentedControl::CheckedHandler::CreateLambda(
        [&checks, raw, &first](uint64, CheckState) noexcept {
            ++checks;
            (void)raw->SetValues(first);
        }));
    control.Value()->OnKeyEvent(KeyEvent{.input = input::InputEvent::KeyDown(input::Key::Right)});
    CHECK(checks == 2 && *control.Value()->Value() == SegmentA);
}

// 깊이 64를 넘는 마디도 선 bit는 64단계까지만 채운다(사슬 자식마다 뒤 형제가 있어 bit 1..63이
// 켜진다).
TEST(UiFramework_TreeViewWireBitsStopAtMaxDepth) {
    SystemAllocator allocator;
    DeepSource source;
    auto tree = SharedPtr<TreeView>::TryMake(allocator, allocator, source);
    REQUIRE(tree && tree.Value()->ExpandAll());
    Application app(allocator);
    app.SetRoot(tree.Value());
    REQUIRE(app.UpdatePaintCache(Geometry::Root({400, 4000}, {}), 1));
    CHECK(source.deepest.depth == DeepTreeDepth - 1);
    CHECK(source.deepest.wires == ~uint64{1});
}

// 키 미리보기가 상자보다 먼저 키 누름과 글자를 보고, 참이면 상자가 받지 않는다. listPlacement
// Above는 제안을 상자 위에 연다.
TEST(UiFramework_SuggestionTextBoxKeyPreviewAndPlacement) {
    BasicsBench bench;
    bench.shaper = MakeShaper(bench.allocator);
    auto box = SharedPtr<SuggestionTextBox>::TryMake(bench.allocator, bench.allocator, bench.shaper,
                                                     Platform{});
    auto column = SharedPtr<VerticalStack>::TryMake(bench.allocator, bench.allocator);
    auto space = SharedPtr<SizeBox>::TryMake(bench.allocator, bench.allocator);
    REQUIRE(bench.shaper && box && column && space);
    uint32 downs = 0;
    REQUIRE(box.Value()->Initialize(
        {.fontSize = TestFontSize,
         .listPlacement = MenuPlacement::Above,
         .onKeyPreview =
             Delegate<bool(const KeyEvent&)>::CreateLambda([&downs](const KeyEvent& key) noexcept {
                 if (key.input.type == input::InputEventType::KeyDown) {
                     ++downs;
                     return key.input.key == input::Key::Down;
                 }

                 return key.input.type == input::InputEventType::Text &&
                        key.input.codePoint == static_cast<uint32>('`');
             }),
         .onShowingSuggestions = SuggestionTextBox::SuggestionFactory::CreateLambda(
             [&bench](StringView, Array<String>& out) noexcept {
                 String copy(bench.allocator);
                 if (copy.TryAssign("apple")) {
                     (void)out.TryPushBack(Move(copy));
                 }
             })}));
    // 상자를 화면 아래쪽에 둔다(위에 목록 자리가 있다).
    REQUIRE(space.Value()->SetHeightOverride(EditorBasicsViewport.y * 0.6f));
    REQUIRE(column.Value()->TryAddSlot(space.Value(), Auto));
    REQUIRE(column.Value()->TryAddSlot(box.Value(), Auto));
    REQUIRE(bench.Make(column.Value()));
    REQUIRE(bench.app.SetFocus(0, *box.Value()->Box()));
    REQUIRE(TypeText(bench, "`"));
    CHECK(box.Value()->GetText().IsEmpty());
    REQUIRE(TypeText(bench, "a`"));
    CHECK(box.Value()->GetText() == "a" && box.Value()->IsShowingSuggestions());
    REQUIRE(PressKey(bench, input::Key::Down));
    CHECK(downs == 1 && box.Value()->SelectedSuggestion() == -1);

    REQUIRE(bench.Frame() && box.Value()->SuggestionRow(0) != nullptr);
    auto row = box.Value()->SuggestionRow(0)->GetGeometry().WindowBounds();
    auto edit = box.Value()->GetGeometry().WindowBounds();
    REQUIRE(row && edit);
    CHECK(row.Value().max.y <= edit.Value().min.y);
}

// 제안 상자: 최대 높이를 넘는 목록은 그 높이에서 잘리고 스크롤한다. ↑로 고른 마지막 행과 다시 ↓로
// 돌아온 첫 행이 목록 안에 보인다(UE RequestScrollIntoView).
TEST(UiFramework_SuggestionTextBoxScrollsLongLists) {
    constexpr usize Count = 60;
    BasicsBench bench;
    bench.shaper = MakeShaper(bench.allocator);
    auto box = SharedPtr<SuggestionTextBox>::TryMake(bench.allocator, bench.allocator, bench.shaper,
                                                     Platform{});
    REQUIRE(bench.shaper && box);
    REQUIRE(box.Value()->Initialize(
        {.fontSize = TestFontSize,
         .onShowingHistory =
             SuggestionTextBox::HistoryFactory::CreateLambda([&bench](Array<String>& out) noexcept {
                 for (usize i = 0; i < Count; ++i) {
                     StringBuilder<> text(bench.allocator);
                     String copy(bench.allocator);
                     if (text.TryAppendFormat("line {}", i) && copy.TryAssign(text.View())) {
                         (void)out.TryPushBack(Move(copy));
                     }
                 }
             })}));
    // 상자를 세로 스택에 두어 아래에 목록 자리를 남긴다(그대로 두면 상자가 viewport를 채운다).
    auto column = SharedPtr<VerticalStack>::TryMake(bench.allocator, bench.allocator);
    REQUIRE(column && column.Value()->TryAddSlot(box.Value(), Auto));
    REQUIRE(bench.Make(column.Value()));
    REQUIRE(bench.app.SetFocus(0, *box.Value()->Box()));
    REQUIRE(PressKey(bench, input::Key::Up));
    REQUIRE(bench.Frame() && box.Value()->Suggestions().Size() == Count);
    CHECK(box.Value()->SelectedSuggestion() == static_cast<int32>(Count) - 1);
    const auto rowInList = [&box](usize index) noexcept {
        const Element* row = box.Value()->SuggestionRow(index);
        const Element* view = row;
        while (view != nullptr && ElementCast<ScrollView>(view) == nullptr) {
            view = view->Parent();
        }

        if (row == nullptr || view == nullptr) {
            return false;
        }

        auto inner = row->GetGeometry().WindowBounds();
        auto outer = view->GetGeometry().WindowBounds();
        // 목록 높이는 최대 높이(UE MaxDesiredHeight 250)를 넘지 않는다.
        constexpr float MaxHeight = 250.0f;
        constexpr float Tolerance = 0.5f;
        return inner && outer && outer.Value().Size().y <= MaxHeight + Tolerance &&
               inner.Value().min.y >= outer.Value().min.y - Tolerance &&
               inner.Value().max.y <= outer.Value().max.y + Tolerance;
    };
    CHECK(rowInList(Count - 1) && !rowInList(0));
    REQUIRE(PressKey(bench, input::Key::Down) && PressKey(bench, input::Key::Down));
    REQUIRE(bench.Frame());
    CHECK(box.Value()->SelectedSuggestion() == 0);
    CHECK(rowInList(0) && !rowInList(Count - 1));
}

// 제안 상자: 바깥 누름으로 초점을 잃으면 FocusLost로 한 번 확정하고 닫는다. 글자 바뀜 콜백이
// SetText로 글자를 바꾸면 바뀐 글자로 제안을 찾는다.
TEST(UiFramework_SuggestionTextBoxFocusLossAndReentry) {
    SystemAllocator logAllocator;
    uint32 commits = 0;
    TextCommitReason reason = TextCommitReason::Enter;
    String lastQuery(logAllocator);
    BasicsBench bench;
    bench.shaper = MakeShaper(bench.allocator);
    auto box = SharedPtr<SuggestionTextBox>::TryMake(bench.allocator, bench.allocator, bench.shaper,
                                                     Platform{});
    REQUIRE(bench.shaper && box);
    SuggestionTextBox* raw = box.Value().Get();
    REQUIRE(box.Value()->Initialize(
        {.fontSize = TestFontSize,
         .onShowingSuggestions = SuggestionTextBox::SuggestionFactory::CreateLambda(
             [&](StringView text, Array<String>& out) noexcept {
                 (void)lastQuery.TryAssign(text);
                 String copy(bench.allocator);
                 if (copy.TryAssign("zeta")) {
                     (void)out.TryPushBack(Move(copy));
                 }
             }),
         .onTextChanged = Delegate<void(StringView)>::CreateLambda([raw](StringView text) noexcept {
             // "q"를 치면 "z"로 바꾼다(콜백 재진입).
             if (text == "q") {
                 (void)raw->SetText("z");
             }
         }),
         .onTextCommitted = SuggestionTextBox::CommitHandler::CreateLambda(
             [&](StringView, TextCommitReason why) noexcept {
                 ++commits;
                 reason = why;
             })}));
    REQUIRE(bench.Make(box.Value()));
    REQUIRE(bench.app.SetFocus(0, *box.Value()->Box()));
    REQUIRE(TypeText(bench, "q"));
    CHECK(lastQuery.View() == "z" && box.Value()->GetText() == "z");
    CHECK(box.Value()->IsShowingSuggestions());
    // 다른 초점 요소로 옮긴다(마우스로 밖을 누른 것과 같은 초점 잃음).
    auto other = SharedPtr<Button>::TryMake(bench.allocator, bench.allocator);
    REQUIRE(other && bench.host->TryAddChild(other.Value()) && bench.Frame());
    REQUIRE(bench.app.SetFocus(0, *other.Value()));
    CHECK(commits == 1 && reason == TextCommitReason::FocusLost);
    CHECK(!box.Value()->IsShowingSuggestions());
}

// 편집 콤보: 이름 바꾸기를 Enter로 끝내면 초점은 콤보로 돌아간다(보이지 않는 상자에 남지 않는다).
TEST(UiFramework_EditableComboBoxReturnsFocusAfterRename) {
    BasicsBench bench;
    bench.shaper = MakeShaper(bench.allocator);
    auto combo = SharedPtr<EditableComboBox>::TryMake(bench.allocator, bench.allocator,
                                                      bench.shaper, Platform{});
    REQUIRE(bench.shaper && combo);
    const StringView options[] = {"One"};
    REQUIRE(combo.Value()->Initialize(
        {.options = options,
         .selected = 0,
         .fontSize = TestFontSize,
         .onGetEditableText = EditableComboBox::EditableTextFactory::CreateLambda(
             [](String& out) noexcept { return static_cast<bool>(out.TryAssign("One")); })}));
    REQUIRE(bench.Make(combo.Value()));
    REQUIRE(combo.Value()->BeginRename());
    REQUIRE(PressKey(bench, input::Key::Enter));
    CHECK(!combo.Value()->IsRenaming());
    CHECK(bench.app.GetFocus(0).Get() == static_cast<Element*>(combo.Value()->Combo()->Combo()));
}

// 편집 콤보: 확인 버튼을 누르면 초점이 버튼으로 가는 중에 상자가 확정된다. 이름은 한 번만 알리고,
// 다음 프레임에 초점이 콤보로 간다. 그 사이 다른 요소가 받은 초점은 빼앗지 않는다.
TEST(UiFramework_EditableComboBoxReturnsFocusAfterTheConfirmButton) {
    BasicsBench bench;
    bench.shaper = MakeShaper(bench.allocator);
    auto combo = SharedPtr<EditableComboBox>::TryMake(bench.allocator, bench.allocator,
                                                      bench.shaper, Platform{});
    auto other = SharedPtr<Button>::TryMake(bench.allocator, bench.allocator);
    REQUIRE(bench.shaper && combo && other);
    const StringView options[] = {"One"};
    uint32 renames = 0;
    REQUIRE(combo.Value()->Initialize(
        {.options = options,
         .selected = 0,
         .fontSize = TestFontSize,
         .onGetEditableText = EditableComboBox::EditableTextFactory::CreateLambda(
             [](String& out) noexcept { return static_cast<bool>(out.TryAssign("One")); }),
         .onRenamed = EditableComboBox::RenameHandler::CreateLambda(
             [&renames](StringView, TextCommitReason) noexcept { ++renames; })}));
    REQUIRE(bench.Make(combo.Value()));
    REQUIRE(bench.host->TryAddChild(other.Value()));
    other.Value()->SetVisibility(Visibility::HitTestInvisible);
    const Element* head = combo.Value()->Combo()->Combo();

    REQUIRE(combo.Value()->BeginRename() && bench.Frame());
    const Vec2 confirm = BasicsBench::Center(*combo.Value()->ConfirmButton());
    REQUIRE(bench.Pointer(PointerEventType::Down, confirm));
    REQUIRE(bench.Pointer(PointerEventType::Up, confirm));
    CHECK(!combo.Value()->IsRenaming() && renames == 1);
    REQUIRE(bench.Frame());
    CHECK(bench.app.GetFocus(0).Get() == head);

    REQUIRE(combo.Value()->BeginRename() && bench.Frame());
    REQUIRE(bench.Pointer(PointerEventType::Down, confirm));
    REQUIRE(bench.app.SetFocus(0, *other.Value()) && bench.Frame());
    CHECK(renames == 2);
    CHECK(bench.app.GetFocus(0).Get() == other.Value().Get());
}

} // namespace rocks::ui
