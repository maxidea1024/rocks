#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Controls/CheckBox.h>
#include <UiFramework/Controls/EditableText.h>
#include <UiFramework/Controls/EditableTextBox.h>
#include <UiFramework/Controls/NumericEntryBox.h>
#include <UiFramework/Popups/ToolTip.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

// 숫자 입력 칸 시험이다(Docs/Design/UiToolkit 24.6절 — UE SNumericEntryBox): 미정 표시와 스핀·상자
// 바꿈, 상자 경로 확정·미정 확정 받기, 레이블 자리(바깥·안쪽), 색 막대, 토글 비활성, 툴팁 글자.

namespace rocks::ui {

namespace {

// 코드 포인트마다 8 px 폭 클러스터 하나다.
class EntryTestShaper final : public TextShaper {
    // 마지막 글자(last)보다 먼저 만든다.
    Allocator& allocator_;

public:
    explicit EntryTestShaper(Allocator& allocator) noexcept : allocator_(allocator) {
    }

    Result<void> Shape(TextLabel& label, const Text& text, float size) noexcept override {
        TextPersistentView view;
        auto got = text.TryGetPersistentForm(view);
        if (!got) {
            return got;
        }

        Array<text::TextCluster> clusters(allocator_);
        auto points = view.source.TryCodePoints();
        if (!points) {
            return Result<void>::Failure(points.Error());
        }

        usize index = 0;
        for (char32_t point : points.Value()) {
            (void)point;
            auto offset = view.source.TryByteOffsetOfCodePoint(++index);
            if (!offset) {
                return Result<void>::Failure(offset.Error());
            }

            auto added = clusters.TryPushBack({.byteEnd = offset.Value(), .advance = 8.0f});
            if (!added) {
                return added;
            }
        }

        last.Clear();
        (void)last.TryAssign(view.source);
        return label.SetShapedText(view.source, clusters.View(), {}, size, false);
    }

    String last{allocator_};
};

constexpr float EntryFontSize = 12.0f;
constexpr Vec2 EntryView{160, 24};

struct EntryBench {
    explicit EntryBench(Allocator& allocator) noexcept : app(allocator) {
    }

    Result<void> Build(Allocator& allocator, bool allowSpin) noexcept {
        auto made = SharedPtr<EntryTestShaper>::TryMake(allocator, allocator);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        shaper = made.Value();
        auto box = SharedPtr<NumericEntryBox>::TryMake(allocator, allocator, shaper, Platform{});
        if (!box) {
            return Result<void>::Failure(box.Error());
        }

        entry = box.Value();
        auto ready = entry->Initialize(EntryFontSize, allowSpin);
        if (!ready) {
            return ready;
        }

        entry->SetOnValueCommitted(Delegate<void(double, SpinCommitReason)>::CreateLambda(
            [this](double value, SpinCommitReason reason) noexcept {
                ++commits;
                lastCommitted = value;
                lastReason = reason;
            }));
        app.SetRoot(entry);
        return Layout();
    }

    Result<void> Layout() noexcept {
        return app.PrepareLayout(Geometry::Root(EntryView, {}), 1);
    }

    StringView BoxText() const noexcept {
        return entry->TextBox()->Editor().GetText();
    }

    // 상자 편집기에 초점을 주고 글자를 친 뒤 Enter다.
    void TypeAndEnter(StringView text) noexcept {
        (void)app.SetFocus(0, entry->TextBox()->Editor(), FocusCause::Pointer);
        for (usize i = 0; i < text.ByteCount(); ++i) {
            (void)app.RouteKey(0, input::InputEvent::Text(static_cast<uint8>(text.Data()[i])));
        }

        (void)app.RouteKey(0, input::InputEvent::KeyDown(input::Key::Enter));
    }

    Application app;
    SharedPtr<EntryTestShaper> shaper;
    SharedPtr<NumericEntryBox> entry;
    int commits = 0;
    double lastCommitted = 0;
    SpinCommitReason lastReason = SpinCommitReason::Count;
};

} // namespace

TEST(UiFramework_NumericEntryBoxShowsUndeterminedValuesInTheTextBox) {
    SystemAllocator allocator;
    EntryBench bench(allocator);
    REQUIRE(bench.Build(allocator, true));
    // 미정: 스핀은 접히고 상자가 "---"를 보인다(UE).
    REQUIRE(bench.entry->Spin() && bench.entry->TextBox());
    CHECK(!bench.entry->Value());
    CHECK(bench.entry->Spin()->GetVisibility() == Visibility::Collapsed);
    CHECK(bench.entry->TextBox()->GetVisibility() == Visibility::Visible);
    CHECK(bench.BoxText() == NumericUndeterminedText.Source());
    // 값이 있으면 스핀이 보인다. 스핀 칸의 슬라이더 범위 기본은 0–100이다(UE).
    REQUIRE(bench.entry->SetValue(25.0));
    CHECK(bench.entry->Spin()->GetVisibility() == Visibility::Visible);
    CHECK(bench.entry->TextBox()->GetVisibility() == Visibility::Collapsed);
    CHECK(bench.entry->Spin()->Value() == 25);
    REQUIRE(bench.entry->Spin()->FillFraction());
    CHECK(bench.entry->Spin()->FillFraction().Value() == 0.25f);
    // 다시 미정.
    REQUIRE(bench.entry->SetValue({}));
    CHECK(bench.entry->Spin()->GetVisibility() == Visibility::Collapsed);
    REQUIRE(bench.entry->SetUndeterminedText(Text::FromValue("Multiple Values")));
    CHECK(bench.entry->SetUndeterminedText(Text()).Error() == ErrorCode::InvalidArgument);
    CHECK(bench.BoxText() == "Multiple Values");
    bench.app.Shutdown();
}

TEST(UiFramework_NumericEntryBoxCommitsTypedTextAndUndeterminedEntries) {
    SystemAllocator allocator;
    EntryBench bench(allocator);
    REQUIRE(bench.Build(allocator, false));
    REQUIRE(!bench.entry->Spin());
    REQUIRE(bench.entry->SetValueRange(0.0, 10.0));
    REQUIRE(bench.entry->SetValue(2.0));
    CHECK(bench.BoxText() == "2.0");
    // 상자 경로: 수식을 읽고 값 범위로 자른다.
    bench.TypeAndEnter("3*5");
    CHECK(bench.entry->Value() && bench.entry->Value().Value() == 10);
    CHECK(bench.commits == 1 && bench.lastReason == SpinCommitReason::Enter);
    CHECK(bench.BoxText() == "10.0");
    // 미정 값에 친 글자는 받는 쪽이 있으면 그대로 간다.
    REQUIRE(bench.app.SetFocus(0, SharedPtr<Element>{}));
    REQUIRE(bench.entry->SetValue({}));
    String received(allocator);
    bench.entry->SetOnUndeterminedCommitted(
        Delegate<bool(StringView, SpinCommitReason)>::CreateLambda(
            [&](StringView text, SpinCommitReason) noexcept {
                (void)received.TryAssign(text);
                return true;
            }));
    bench.TypeAndEnter("7");
    CHECK(received.View() == "7" && !bench.entry->Value());
    // 받는 쪽이 없으면 읽어 값으로 확정한다(스핀 칸이면 스핀으로 돌아간다).
    bench.entry->SetOnUndeterminedCommitted({});
    REQUIRE(bench.app.SetFocus(0, SharedPtr<Element>{}));
    bench.TypeAndEnter("4");
    CHECK(bench.entry->Value() && bench.entry->Value().Value() == 4);
    bench.app.Shutdown();
}

TEST(UiFramework_NumericEntryBoxRevertTextReachesTheSpinBox) {
    SystemAllocator allocator;
    EntryBench bench(allocator);
    REQUIRE(bench.Build(allocator, true));
    REQUIRE(bench.entry->SetValue(25.0) && bench.Layout());
    SpinBox& spin = *bench.entry->Spin();
    const PointerEvent down{.type = PointerEventType::Down, .position = {10, 12}};
    const PointerEvent up{.type = PointerEventType::Up, .position = {10, 12}};
    REQUIRE(bench.app.RoutePointer(down) && bench.app.RoutePointer(up) && spin.IsEditing());
    REQUIRE(bench.app.RouteKey(0, input::InputEvent::Text('7')));
    CHECK(spin.Editor()->GetText() == "7");
    REQUIRE(bench.entry->SetValue(40.0) && bench.entry->RevertText());
    REQUIRE(bench.app.SetFocus(0, SharedPtr<Element>{}));
    CHECK(bench.entry->Value() == Optional<double>(40.0) && bench.lastCommitted == 40);
    bench.app.Shutdown();
}

// 확정을 받은 쪽이 값을 비우면 뒤이은 변경 알림이 되살리지 않는다.
TEST(UiFramework_NumericEntryBoxStaysUndeterminedWhenTheCommitClearsIt) {
    SystemAllocator allocator;
    EntryBench bench(allocator);
    REQUIRE(bench.Build(allocator, true));
    REQUIRE(bench.entry->SetValue(25.0) && bench.Layout());
    bench.entry->SetOnValueCommitted(Delegate<void(double, SpinCommitReason)>::CreateLambda(
        [&](double, SpinCommitReason) noexcept { CHECK(bench.entry->SetValue({})); }));
    const PointerEvent down{.type = PointerEventType::Down, .position = {10, 12}};
    const PointerEvent up{.type = PointerEventType::Up, .position = {10, 12}};
    REQUIRE(bench.app.RoutePointer(down) && bench.app.RoutePointer(up) &&
            bench.entry->Spin()->IsEditing());
    REQUIRE(bench.app.SetFocus(0, SharedPtr<Element>{}));
    CHECK(!bench.entry->Value() && bench.BoxText() == NumericUndeterminedText.Source());
    // 다시 준 값은 그대로 보인다.
    REQUIRE(bench.entry->SetValue(30.0));
    CHECK(bench.entry->Value() == Optional<double>(30.0));
    bench.app.Shutdown();
}

TEST(UiFramework_NumericEntryBoxUndeterminedChangesUseTheirOwnDelegate) {
    SystemAllocator allocator;
    EntryBench bench(allocator);
    REQUIRE(bench.Build(allocator, false));
    REQUIRE(bench.entry->SetValue({}));
    int changes = 0;
    double lastChanged = 0;
    bench.entry->SetOnValueChanged(Delegate<void(double)>::CreateLambda([&](double value) noexcept {
        ++changes;
        lastChanged = value;
    }));
    // 확정용 delegate만 묶여 있으면 미정이어도 치는 동안 바뀐 값을 낸다(UE는 변경용으로 판단).
    bench.entry->SetOnUndeterminedCommitted(
        Delegate<bool(StringView, SpinCommitReason)>::CreateLambda(
            [](StringView, SpinCommitReason) noexcept { return true; }));
    REQUIRE(bench.app.SetFocus(0, bench.entry->TextBox()->Editor(), FocusCause::Pointer));
    REQUIRE(bench.app.RouteKey(0, input::InputEvent::Text('5')));
    CHECK(changes == 1 && lastChanged == 5);
    // 변경용 delegate가 처리하면 바뀐 값을 내지 않는다. 거짓이면 낸다.
    String received(allocator);
    bool handled = true;
    bench.entry->SetOnUndeterminedChanged(
        Delegate<bool(StringView)>::CreateLambda([&](StringView text) noexcept {
            (void)received.TryAssign(text);
            return handled;
        }));
    REQUIRE(bench.app.RouteKey(0, input::InputEvent::Text('6')));
    CHECK(changes == 1 && received.View() == "56");
    handled = false;
    REQUIRE(bench.app.RouteKey(0, input::InputEvent::Text('7')));
    CHECK(changes == 2 && lastChanged == 567);
    bench.app.Shutdown();
}

TEST(UiFramework_NumericEntryBoxRejectsIncompatibleUnitsAndInvertedRanges) {
    SystemAllocator allocator;
    EntryBench bench(allocator);
    REQUIRE(bench.Build(allocator, true));
    // 표시 단위가 저장 단위와 호환되지 않으면(cm·kg) 받지 않고 그대로다.
    REQUIRE(bench.entry->SetUnits({.underlying = NumericUnit::Centimeters}));
    REQUIRE(bench.entry->SetValue(150.0));
    CHECK(!bench.entry->SetUnits(
        {.underlying = NumericUnit::Centimeters, .display = NumericUnit::Kilograms}));
    REQUIRE(bench.entry->SetUnits(
        {.underlying = NumericUnit::Centimeters, .display = NumericUnit::Meters}));
    CHECK(bench.entry->Spin()->Editor()->GetText() == "1.5 m");
    // 단위 숨김 규칙을 어기면(저장 단위 없음, 표시 단위와 함께) 받지 않고 그대로다(24.4절).
    CHECK(!bench.entry->SetUnits({.hideUnits = true}));
    CHECK(!bench.entry->SetUnits({.underlying = NumericUnit::Centimeters,
                                  .display = NumericUnit::Meters,
                                  .hideUnits = true}));
    CHECK(bench.entry->Spin()->Editor()->GetText() == "1.5 m");
    REQUIRE(bench.entry->SetUnits({.underlying = NumericUnit::Centimeters, .hideUnits = true}));
    CHECK(bench.entry->Spin()->Editor()->GetText() == "150.0");
    // 형식 범위와 뒤집힌 값 범위는 받지 않는다(스핀이 있어도 없어도 같다).
    REQUIRE(bench.entry->SetUnits({}));
    REQUIRE(bench.entry->SetNumericKind(NumericKind::UInt8));
    CHECK(!bench.entry->SetValueRange({}, -10.0));
    REQUIRE(bench.entry->SetNumericKind(NumericKind::Double));
    REQUIRE(bench.entry->SetValueRange({}, -10.0));
    CHECK(!bench.entry->SetNumericKind(NumericKind::UInt8));
    bench.app.Shutdown();
}

TEST(UiFramework_NumericEntryBoxPlacesLabelsAndTogglesTheField) {
    SystemAllocator allocator;
    EntryBench bench(allocator);
    REQUIRE(bench.Build(allocator, true));
    REQUIRE(bench.entry->SetValue(1.0));
    // 바깥 글자 레이블은 칸 왼쪽 별도 칸이다(여백 3).
    auto label = NumericEntryBox::MakeLabel(allocator, bench.shaper, Text::FromValue("X"),
                                            EntryFontSize, ColorRef::FromTheme(ThemeSlot::White),
                                            ColorRef::FromTheme(ThemeSlot::Primary));
    REQUIRE(label && bench.entry->SetLabel(label.Value(), NumericLabelLocation::Outside));
    REQUIRE(bench.Layout());
    const float labelWidth = label.Value()->GetDesiredSize().x;
    CHECK(label.Value()->GetGeometry().render.Apply({}).x ==
          DefaultMetricValue(NumericEntryLabelPaddingMetric).x);
    CHECK(bench.entry->Spin()->GetGeometry().render.Apply({}).x ==
          labelWidth + DefaultMetricValue(NumericEntryLabelPaddingMetric).x +
              DefaultMetricValue(NumericEntryLabelPaddingMetric).z);
    CHECK(label.Value()->GetVisibility() == Visibility::HitTestInvisible);
    // 세로로는 칸의 가운데다.
    const Geometry& placed = label.Value()->GetGeometry();
    CHECK(placed.size.y == math::Min(label.Value()->GetDesiredSize().y, EntryView.y));
    CHECK(placed.render.Apply(placed.size * 0.5f).y == EntryView.y * 0.5f);
    // 안쪽 색 막대는 칸 위에 겹친다(폭 2, 칸 높이).
    auto bar = NumericEntryBox::MakeNarrowColorLabel(allocator, {1, 0, 0, 1});
    REQUIRE(bar && bench.entry->SetLabel(bar.Value(), NumericLabelLocation::Inside));
    REQUIRE(bench.Layout());
    CHECK(bench.entry->Spin()->GetGeometry().render.Apply({}).x == 0);
    CHECK(bar.Value()->GetGeometry().size == Vec2(2, EntryView.y));
    CHECK(bar.Value()->GetGeometry().render.Apply({}).x ==
          DefaultMetricValue(NumericEntryLabelPaddingMetric).x);
    // 축소한 화면에서도 막대는 1 장치 픽셀보다 얇아지지 않는다.
    {
        constexpr float SmallScale = 0.25f;
        PaintList list(allocator);
        REQUIRE(bar.Value()->ArrangeIfNeeded(
            Geometry::Root({2, EntryView.y}, {SmallScale, 0, 0, SmallScale, 0, 0})));
        REQUIRE(bar.Value()->OnPaint(list, 0));
        REQUIRE(list.Boxes().Size() == 1);
        CHECK(list.Boxes()[0].geometry.size.x * SmallScale == 1.0f);
        REQUIRE(bench.Layout());
    }

    // 토글을 끄면 칸이 비활성이다.
    bool toggled = true;
    bench.entry->SetOnToggleChanged(
        Delegate<void(bool)>::CreateLambda([&](bool on) noexcept { toggled = on; }));
    REQUIRE(bench.entry->SetToggle(true, true));
    REQUIRE(bench.entry->Toggle());
    CHECK(bench.entry->Spin()->IsEnabled() && bench.entry->IsToggleChecked());
    // 사용자가 누르면 끈다(SetState는 프로그램 변경이라 알리지 않는다).
    REQUIRE(bench.Layout());
    const Geometry& toggle = bench.entry->Toggle()->GetGeometry();
    const Vec2 center = toggle.render.Apply(toggle.size * 0.5f);
    REQUIRE(bench.app.RoutePointer({.type = PointerEventType::Down, .position = center}));
    REQUIRE(bench.app.RoutePointer({.type = PointerEventType::Up, .position = center}));
    CHECK(!toggled && !bench.entry->Spin()->IsEnabled() && !bench.entry->TextBox()->IsEnabled());
    REQUIRE(bench.entry->SetToggle(false, true));
    CHECK(!bench.entry->Toggle() && bench.entry->Spin()->IsEnabled());
    // 바깥 레이블이 있으면 레이블, 토글, 칸 차례다.
    auto outside = NumericEntryBox::MakeLabel(allocator, bench.shaper, Text::FromValue("X"),
                                              EntryFontSize, ColorRef::FromTheme(ThemeSlot::White),
                                              ColorRef::FromTheme(ThemeSlot::Primary));
    REQUIRE(outside && bench.entry->SetLabel(outside.Value(), NumericLabelLocation::Outside));
    REQUIRE(bench.entry->SetToggle(true, true));
    REQUIRE(bench.Layout());
    const auto leftOf = [](const Element& element) noexcept {
        return element.GetGeometry().render.Apply({}).x;
    };
    CHECK(leftOf(*outside.Value()) < leftOf(*bench.entry->Toggle()));
    CHECK(leftOf(*bench.entry->Toggle()) < leftOf(*bench.entry->Spin()));
    bench.app.Shutdown();
}

TEST(UiFramework_NumericEntryBoxToolTipShowsPrefixValueAndRange) {
    SystemAllocator allocator;
    EntryBench bench(allocator);
    REQUIRE(bench.Build(allocator, true));
    REQUIRE(bench.entry->SetValueRange(0.0, 10.0));
    REQUIRE(bench.entry->SetValue(2.5));
    REQUIRE(bench.entry->SetToolTipPrefix(Text::FromValue("X: ")));
    REQUIRE(bench.entry->HasToolTip());
    auto tip = bench.entry->MakeToolTip();
    REQUIRE(tip);
    CHECK(bench.shaper->last.View() == "X: 2.5 (0.0 \xE2\x80\x93 10.0)");
    // 거의 정수면 정확한 값을 지수 표기로 보인다(UE NearZeroWarning).
    REQUIRE(bench.entry->SetValueRange({}, {}));
    REQUIRE(bench.entry->SetValue(1e-12));
    tip = bench.entry->MakeToolTip();
    REQUIRE(tip);
    CHECK(bench.shaper->last.View().StartsWith("X: Exact value: 1"));
    bench.app.Shutdown();
}

} // namespace rocks::ui
