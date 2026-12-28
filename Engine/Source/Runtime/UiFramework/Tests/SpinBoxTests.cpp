#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <UiCore/StyleSet.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Controls/EditableText.h>
#include <UiFramework/Controls/SpinBox.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

// 숫자 입력(스핀 상자) 시험이다(Docs/Design/UiToolkit 24.5절 — UE SSpinBox): 스타일 키·값, 표시
// 글자(자릿수·단위), 채움 비율(지수·중립), 끌기(문턱·범위 있음·없음·Delta 맞춤·확정 사건·커서
// 잠금·Esc 되돌림·놓음 다시 자르기·취소·capture 잃음·바깥 같은 값), 키(배수), 글자 모드(진입·수식
// 확정·잘못된 글자·초점 잃음·위아래 키 뒤 초점), 휠(글자 모드 초점일 때만), 터치 끌기, 실효 범위
// 검사, 동적 슬라이더 범위.

namespace rocks::ui {

namespace {

// 코드 포인트마다 8 px 폭 클러스터 하나다.
class SpinTestShaper final : public TextShaper {
public:
    explicit SpinTestShaper(Allocator& allocator) noexcept : allocator_(allocator) {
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

        return label.SetShapedText(view.source, clusters.View(), {}, size, false);
    }

private:
    Allocator& allocator_;
};

// 잠금·풀기 자리를 적는 커서 서비스다(23.5절).
class SpinCursorProbe final : public CursorService {
public:
    Result<void> LockPointer(Vec2 at) noexcept override {
        ++locks;
        lockedAt = at;
        return Result<void>::Success();
    }

    void UnlockPointer(Vec2 releaseAt) noexcept override {
        ++unlocks;
        releasedAt = releaseAt;
    }

    int locks = 0;
    int unlocks = 0;
    Vec2 lockedAt{};
    Vec2 releasedAt{};
};

constexpr float SpinFontSize = 12.0f;
constexpr Vec2 SpinView{120, 24};

// 앱 루트 하나인 스핀 상자와 사건 기록이다.
struct SpinBench {
    explicit SpinBench(Allocator& allocator) noexcept : app(allocator) {
    }

    Result<void> Build(Allocator& allocator) noexcept {
        auto shaper = SharedPtr<SpinTestShaper>::TryMake(allocator, allocator);
        if (!shaper) {
            return Result<void>::Failure(shaper.Error());
        }

        auto made = SharedPtr<SpinBox>::TryMake(allocator, allocator, shaper.Value(), Platform{});
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        spin = made.Value();
        auto ready = spin->Initialize(SpinFontSize);
        if (!ready) {
            return ready;
        }

        spin->SetOnChanged(Delegate<void(double)>::CreateLambda([this](double value) noexcept {
            ++changes;
            lastChanged = value;
        }));
        spin->SetOnCommitted(Delegate<void(double, SpinCommitReason)>::CreateLambda(
            [this](double value, SpinCommitReason reason) noexcept {
                ++commits;
                lastCommitted = value;
                lastReason = reason;
            }));
        spin->SetOnDragBegin(Delegate<void()>::CreateLambda([this]() noexcept { ++begins; }));
        spin->SetOnDragEnd(Delegate<void(double)>::CreateLambda([this](double value) noexcept {
            ++ends;
            lastEnded = value;
        }));
        // 그만둔 것은 되돌린 값의 확정보다 먼저 안다.
        spin->SetOnDragCanceled(Delegate<void()>::CreateLambda([this]() noexcept {
            ++cancels;
            commitsAtCancel = commits;
        }));
        app.SetRoot(spin);
        return Layout();
    }

    Result<void> Layout() noexcept {
        return app.PrepareLayout(Geometry::Root(SpinView, {}), 1);
    }

    Result<bool> Pointer(PointerEventType type, Vec2 at,
                         PointerSource source = PointerSource::Mouse) noexcept {
        return app.RoutePointer({.type = type, .position = at, .source = source});
    }

    Result<bool> Key(input::Key key) noexcept {
        return app.RouteKey(0, input::InputEvent::KeyDown(key));
    }

    // 글자를 한 자씩 친다(초점 편집기로 간다).
    void Type(StringView text) noexcept {
        for (usize i = 0; i < text.ByteCount(); ++i) {
            (void)app.RouteKey(0, input::InputEvent::Text(static_cast<uint8>(text.Data()[i])));
        }
    }

    StringView Shown() const noexcept {
        return spin->Editor() ? spin->Editor()->GetText() : StringView{};
    }

    Application app;
    SharedPtr<SpinBox> spin;
    int changes = 0;
    int commits = 0;
    int begins = 0;
    int ends = 0;
    int cancels = 0;
    int commitsAtCancel = 0;
    double lastChanged = 0;
    double lastCommitted = 0;
    double lastEnded = 0;
    SpinCommitReason lastReason = SpinCommitReason::Count;
};

bool SpinNear(double a, double b) noexcept {
    return math::Abs(a - b) < 1e-4;
}

} // namespace

TEST(UiFramework_SpinBoxStylesAreRegisteredWithUeValues) {
    SystemAllocator allocator;
    StyleSet styles(allocator);
    REQUIRE(AddCoreStyles(styles));
    const SpinBoxStyle* spin = styles.Find<SpinBoxStyle>("SpinBox");
    const SpinBoxStyle* entry = styles.Find<SpinBoxStyle>("NumericEntrySpinBox");
    const SpinBoxStyle* dark = styles.Find<SpinBoxStyle>("NumericEntrySpinBox_Dark");
    REQUIRE(spin && entry && dark);
    CHECK(*spin == DefaultSpinBoxStyle() && *entry == DefaultSpinBoxStyle());
    // 채움은 투명 1 px 외곽선의 둥근 상자다(UE Transparent, 1 — 바탕 테두리에서 띄운다, 24.5절).
    CHECK(spin->activeFill.outlineWidth == 1.0f && spin->inactiveFill.outlineWidth == 1.0f);
    CHECK(spin->activeFill.outlineColor == ColorRef::Specified({0, 0, 0, 0}));
    CHECK(spin->background ==
          StyleBrush::RoundedBox(ThemeSlot::Input, 4, ThemeSlot::InputOutline, 1));
    CHECK(spin->activeBackground ==
          StyleBrush::RoundedBox(ThemeSlot::Input, 4, ThemeSlot::Primary, 1));
    // 채움 brush는 UE FSlateRoundedBoxBrush(색, 4, Transparent, 1)다.
    const auto fill = [](ThemeSlot slot) noexcept {
        StyleBrush brush = StyleBrush::RoundedBox(slot, 4);
        brush.outlineColor = ColorRef::Specified({0, 0, 0, 0});
        brush.outlineWidth = 1;
        return brush;
    };
    CHECK(spin->activeFill == fill(ThemeSlot::Primary));
    CHECK(spin->inactiveFill == fill(ThemeSlot::Dropdown));
    CHECK(spin->textPadding == SpinBoxTextPadding && spin->insetPadding == SpinBoxInsetPadding);
    CHECK(spin->foreground == ColorRef::FromTheme(ThemeSlot::ForegroundHover));
    CHECK(dark->activeBackground.mode == BrushMode::None);
    CHECK(dark->inactiveFill == fill(ThemeSlot::Secondary));
    CHECK(dark->textPadding == Vec4{});
}

TEST(UiFramework_SpinBoxShowsFormattedValuesAndFillFractions) {
    SystemAllocator allocator;
    SpinBench bench(allocator);
    REQUIRE(bench.Build(allocator));
    // 기본 자릿수 1–6(UE).
    REQUIRE(bench.spin->SetValue(2.5));
    CHECK(bench.Shown() == "2.5");
    REQUIRE(bench.spin->SetValue(3));
    CHECK(bench.Shown() == "3.0");
    // 단위 칸.
    REQUIRE(bench.spin->SetUnits({.underlying = NumericUnit::Centimeters}));
    CHECK(bench.Shown() == "3.0 cm");
    // 단위 숨김은 기호 없이 저장 단위 값이다(24.4절).
    REQUIRE(bench.spin->SetUnits({.underlying = NumericUnit::Centimeters, .hideUnits = true}));
    CHECK(bench.Shown() == "3.0");
    REQUIRE(bench.spin->SetUnits({}));
    // 정수 형식.
    REQUIRE(bench.spin->SetNumericKind(NumericKind::Int32));
    REQUIRE(bench.spin->SetValue(7.6));
    CHECK(bench.spin->Value() == 8 && bench.Shown() == "8");
    REQUIRE(bench.spin->SetNumericKind(NumericKind::Double));
    // 범위가 없으면 채움 막대도 없다. 값 범위가 둘 다 있으면 그 비율이다.
    CHECK(!bench.spin->FillFraction());
    REQUIRE(bench.spin->SetValueRange(0.0, 100.0));
    REQUIRE(bench.spin->SetValue(50));
    REQUIRE(bench.spin->FillFraction());
    CHECK(bench.spin->FillFraction().Value() == 0.5f);
    // 지수 2: 1 - (1 - 0.5)^2.
    REQUIRE(bench.spin->SetSliderExponent(2));
    CHECK(SpinNear(bench.spin->FillFraction().Value(), 0.75));
    // 중립값 50: 양쪽 모두 1 - (1 - d)^2(UE) — 75는 0.5 + 0.75 × 0.5, 25는 0.5 - 0.75 × 0.5.
    REQUIRE(bench.spin->SetValue(75));
    REQUIRE(bench.spin->SetSliderExponent(2, 50.0));
    CHECK(SpinNear(bench.spin->FillFraction().Value(), 0.875));
    REQUIRE(bench.spin->SetValue(25));
    CHECK(SpinNear(bench.spin->FillFraction().Value(), 0.125));
    REQUIRE(bench.spin->SetValue(50));
    // 슬라이더 범위가 값 범위보다 앞선다.
    REQUIRE(bench.spin->SetSliderExponent(1));
    REQUIRE(bench.spin->SetSliderRange(0.0, 200.0));
    CHECK(bench.spin->FillFraction().Value() == 0.25f);
    // 값 범위로 자른다.
    REQUIRE(bench.spin->SetValue(500));
    CHECK(bench.spin->Value() == 100);
    CHECK(!bench.spin->SetValueRange(5.0, 1.0));
    bench.app.Shutdown();
}

TEST(UiFramework_SpinBoxDragsWithinTheSliderRangeAndLocksTheCursor) {
    SystemAllocator allocator;
    SpinBench bench(allocator);
    REQUIRE(bench.Build(allocator));
    auto cursor = SharedPtr<SpinCursorProbe>::TryMake(allocator);
    REQUIRE(cursor && bench.app.SetCursorService(cursor.Value()));
    REQUIRE(bench.spin->SetValueRange(0.0, 100.0));
    REQUIRE(bench.spin->SetDelta(1));
    REQUIRE(bench.spin->SetValue(42));
    REQUIRE(bench.Pointer(PointerEventType::Down, {10, 12}));
    // 문턱(5 px) 안은 끌기가 아니다.
    REQUIRE(bench.Pointer(PointerEventType::Move, {14, 12}));
    CHECK(!bench.spin->IsDragging() && bench.begins == 0);
    // 문턱을 넘으면 끌기 시작 — 그 자리에서 커서를 잠근다(값은 아직 그대로).
    REQUIRE(bench.Pointer(PointerEventType::Move, {16, 12}));
    CHECK(bench.spin->IsDragging() && bench.begins == 1 && bench.spin->Value() == 42);
    CHECK(cursor.Value()->locks == 1 && cursor.Value()->lockedAt == Vec2(16, 12));
    // 잠근 뒤 이동량 12 px: 채움 0.42 × 120 + 12 = 62.4 → 52%(Delta 1에 맞춤).
    PointerEvent moved{.type = PointerEventType::Move, .position = {16, 12}};
    moved.hasDelta = true;
    moved.delta = {12, 0};
    REQUIRE(bench.app.RoutePointer(moved));
    CHECK(bench.spin->Value() == 52 && bench.lastChanged == 52);
    // 놓으면 확정(Spin)·끌기 끝이고, 커서는 잠금 자리로 돌아간다.
    REQUIRE(bench.Pointer(PointerEventType::Up, {16, 12}));
    CHECK(!bench.spin->IsDragging() && bench.ends == 1 && bench.lastEnded == 52);
    CHECK(bench.lastReason == SpinCommitReason::Spin && bench.lastCommitted == 52);
    CHECK(cursor.Value()->unlocks == 1 && cursor.Value()->releasedAt == Vec2(16, 12));
    CHECK(!bench.spin->IsEditing() && bench.cancels == 0);
    // 끄는 중 Esc는 끌기 전 값으로 되돌린다.
    REQUIRE(bench.Pointer(PointerEventType::Down, {10, 12}));
    REQUIRE(bench.Pointer(PointerEventType::Move, {20, 12}));
    REQUIRE(bench.Pointer(PointerEventType::Move, {40, 12}));
    CHECK(bench.spin->Value() != 52);
    REQUIRE(bench.Key(input::Key::Escape));
    CHECK(bench.spin->Value() == 52 && bench.lastCommitted == 52 && !bench.spin->IsDragging());
    CHECK(bench.cancels == 1 && bench.commitsAtCancel == bench.commits - 1);
    // Esc는 capture와 커서 잠금도 푼다(UE ReleaseMouseCapture) — 끌기 끝도 짝이 맞는다.
    CHECK(cursor.Value()->unlocks == 2 && bench.ends == 2);
    CHECK(!bench.app.HasPointerCapture(PointerSource::Mouse, 0, 0));
    (void)bench.Pointer(PointerEventType::Up, {40, 12});
    bench.app.Shutdown();
}

TEST(UiFramework_SpinBoxUnboundedDragScalesWithTheValueAndHonorsMultipliers) {
    SystemAllocator allocator;
    SpinBench bench(allocator);
    REQUIRE(bench.Build(allocator));
    REQUIRE(bench.spin->SetValue(10));
    REQUIRE(bench.Pointer(PointerEventType::Down, {10, 12}));
    REQUIRE(bench.Pointer(PointerEventType::Move, {16, 12}));
    // 범위 없음: 12 / 120 × max(|10|, 1) × 단계 1 = 1(서비스가 없으면 이동량은 위치 차이).
    REQUIRE(bench.Pointer(PointerEventType::Move, {28, 12}));
    CHECK(SpinNear(bench.spin->Value(), 11));
    // Shift는 ×10이다. 크기는 끌기 시작 값(10)으로 고정이라 값이 커져도 빨라지지 않는다(24.5절).
    REQUIRE(bench.app.RouteKey(0, input::InputEvent::KeyDown(input::Key::LeftShift)));
    REQUIRE(bench.Pointer(PointerEventType::Move, {40, 12}));
    CHECK(SpinNear(bench.spin->Value(), 11 + 12.0 / 120.0 * 10 * 10));
    REQUIRE(bench.Pointer(PointerEventType::Move, {52, 12}));
    CHECK(SpinNear(bench.spin->Value(), 21 + 12.0 / 120.0 * 10 * 10));
    (void)bench.app.RouteKey(0, input::InputEvent::KeyUp(input::Key::LeftShift));
    REQUIRE(bench.Pointer(PointerEventType::Up, {40, 12}));
    // 선형 감도와 Delta: 12 / 6 × Delta 0.5^1 × 1 = 1.
    REQUIRE(bench.spin->SetValue(0));
    bench.spin->SetLinearDeltaSensitivity(6);
    REQUIRE(bench.spin->SetDelta(0.5));
    REQUIRE(bench.Pointer(PointerEventType::Down, {10, 12}));
    REQUIRE(bench.Pointer(PointerEventType::Move, {16, 12}));
    REQUIRE(bench.Pointer(PointerEventType::Move, {28, 12}));
    CHECK(SpinNear(bench.spin->Value(), 1));
    REQUIRE(bench.Pointer(PointerEventType::Up, {28, 12}));
    // 끌기를 끄면 값이 바뀌지 않는다.
    bench.spin->SetSliderEnabled(false);
    REQUIRE(bench.Pointer(PointerEventType::Down, {10, 12}));
    REQUIRE(bench.Pointer(PointerEventType::Move, {60, 12}));
    CHECK(SpinNear(bench.spin->Value(), 1) && !bench.spin->IsDragging());
    (void)bench.Pointer(PointerEventType::Up, {60, 12});
    bench.app.Shutdown();
}

TEST(UiFramework_SpinBoxArrowKeysStepAndClampToTheSliderRange) {
    SystemAllocator allocator;
    SpinBench bench(allocator);
    REQUIRE(bench.Build(allocator));
    REQUIRE(bench.spin->SetValueRange(0.0, 100.0));
    REQUIRE(bench.spin->SetValue(5));
    REQUIRE(bench.app.SetFocus(0, bench.spin, FocusCause::Pointer));
    // Delta가 없으면 기본 단계 1(범위 > 10)이다.
    REQUIRE(bench.Key(input::Key::Up));
    CHECK(bench.spin->Value() == 6 && bench.lastReason == SpinCommitReason::ArrowKey);
    REQUIRE(bench.Key(input::Key::Left));
    CHECK(bench.spin->Value() == 5);
    // Delta가 있으면 Delta다. 슬라이더 범위로 자른 뒤 Delta에 맞춘다(UE — 5 + 4 → 6 → 8, 슬라이더
    // 범위는 느슨하다).
    REQUIRE(bench.spin->SetDelta(4));
    REQUIRE(bench.spin->SetSliderRange(0.0, 6.0));
    REQUIRE(bench.Key(input::Key::Right));
    CHECK(bench.spin->Value() == 8);
    // 값 범위는 넘지 않는다(UE는 맞춘 값이 최대를 넘는다 — 24.5절 보강).
    REQUIRE(bench.spin->SetValueRange(0.0, 6.0));
    REQUIRE(bench.spin->SetValue(5));
    REQUIRE(bench.Key(input::Key::Right));
    CHECK(bench.spin->Value() == 6);
    // 배수 키(Delta 없음, 범위 > 10이라 기본 단계 1): Ctrl ×0.1, Shift+Alt ×100, Ctrl+Alt ×0.01.
    REQUIRE(bench.spin->SetDelta(0));
    REQUIRE(bench.spin->SetSliderRange({}, {}));
    REQUIRE(bench.spin->SetValueRange(0.0, 10000.0));
    REQUIRE(bench.spin->SetValue(5000));
    REQUIRE(bench.app.RouteKey(0, input::InputEvent::KeyDown(input::Key::LeftControl)));
    REQUIRE(bench.Key(input::Key::Up));
    CHECK(SpinNear(bench.spin->Value(), 5000.1));
    REQUIRE(bench.app.RouteKey(0, input::InputEvent::KeyDown(input::Key::LeftAlt)));
    REQUIRE(bench.Key(input::Key::Up));
    CHECK(SpinNear(bench.spin->Value(), 5000.11));
    REQUIRE(bench.app.RouteKey(0, input::InputEvent::KeyUp(input::Key::LeftControl)));
    REQUIRE(bench.app.RouteKey(0, input::InputEvent::KeyDown(input::Key::LeftShift)));
    REQUIRE(bench.Key(input::Key::Up));
    CHECK(SpinNear(bench.spin->Value(), 5100.11));
    (void)bench.app.RouteKey(0, input::InputEvent::KeyUp(input::Key::LeftShift));
    (void)bench.app.RouteKey(0, input::InputEvent::KeyUp(input::Key::LeftAlt));
    bench.app.Shutdown();
}

TEST(UiFramework_SpinBoxTypesExpressionsInTextMode) {
    SystemAllocator allocator;
    SpinBench bench(allocator);
    REQUIRE(bench.Build(allocator));
    REQUIRE(bench.spin->SetValueRange(0.0, 100.0));
    REQUIRE(bench.spin->SetValue(3));
    // 끌지 않고 놓으면 글자 모드 — 편집기가 초점을 받는다.
    REQUIRE(bench.Pointer(PointerEventType::Down, {10, 12}));
    REQUIRE(bench.Pointer(PointerEventType::Up, {10, 12}));
    REQUIRE(bench.spin->IsEditing());
    CHECK(bench.app.GetFocus(0).Get() == bench.spin->Editor());
    // 전체 선택이라 친 글자가 바꾼다. 잘못된 글자('a')는 앞까지만 남는다.
    bench.Type("10+5*2");
    CHECK(bench.Shown() == "10+5*2");
    bench.Type("a");
    CHECK(bench.Shown() == "10+5*2");
    // Enter: 확정하고 글자 모드에 남는다.
    REQUIRE(bench.Key(input::Key::Enter));
    CHECK(bench.spin->Value() == 20 && bench.lastReason == SpinCommitReason::Enter);
    CHECK(bench.spin->IsEditing() && bench.Shown() == "20.0");
    // 값 범위로 자른다.
    bench.Type("*=10");
    REQUIRE(bench.Key(input::Key::Enter));
    CHECK(bench.spin->Value() == 100);
    // 글자 모드 초점에서는 휠이 바꾼다(기본 단계 1).
    PointerEvent wheel{.type = PointerEventType::Wheel, .position = {10, 12}};
    wheel.wheel = -1;
    REQUIRE(bench.app.RoutePointer(wheel));
    CHECK(bench.spin->Value() == 99 && bench.Shown() == "99.0");
    // 초점을 잃으면 확정하고 표시 모드로 돌아간다.
    bench.Type("7");
    REQUIRE(bench.app.SetFocus(0, SharedPtr<Element>{}));
    CHECK(bench.spin->Value() == 7 && bench.lastReason == SpinCommitReason::FocusLost);
    CHECK(!bench.spin->IsEditing());
    // 표시 모드에서는 휠이 바꾸지 않는다.
    REQUIRE(bench.app.RoutePointer(wheel));
    CHECK(bench.spin->Value() == 7);
    // 읽지 못한 글자는 값을 바꾸지 않는다.
    REQUIRE(bench.Pointer(PointerEventType::Down, {10, 12}));
    REQUIRE(bench.Pointer(PointerEventType::Up, {10, 12}));
    bench.Type("1/0");
    REQUIRE(bench.Key(input::Key::Enter));
    CHECK(bench.spin->Value() == 7 && bench.Shown() == "7.0");
    bench.app.Shutdown();
}

TEST(UiFramework_SpinBoxArrowKeyInTextModeReturnsFocusWithoutRecommitting) {
    SystemAllocator allocator;
    SpinBench bench(allocator);
    REQUIRE(bench.Build(allocator));
    REQUIRE(bench.spin->SetFractionalDigits(0, 2));
    REQUIRE(bench.spin->SetValue(1.23456));
    REQUIRE(bench.Pointer(PointerEventType::Down, {10, 12}));
    REQUIRE(bench.Pointer(PointerEventType::Up, {10, 12}));
    REQUIRE(bench.spin->IsEditing());
    // 글자 모드에서 위 키: 한 단계 확정 뒤 표시 모드이고, 초점은 편집기가 아니라 스핀 상자다.
    REQUIRE(bench.Key(input::Key::Up));
    CHECK(SpinNear(bench.spin->Value(), 2.23456) && !bench.spin->IsEditing());
    CHECK(bench.app.GetFocus(0).Get() == bench.spin.Get());
    // 초점을 잃어도 반올림된 표시 글자("2.23")를 다시 확정하지 않는다.
    const int commits = bench.commits;
    REQUIRE(bench.app.SetFocus(0, SharedPtr<Element>{}));
    CHECK(bench.commits == commits && SpinNear(bench.spin->Value(), 2.23456));
    // 스핀 상자가 초점을 가지면 Enter로 다시 글자 모드다.
    REQUIRE(bench.app.SetFocus(0, bench.spin, FocusCause::Pointer));
    REQUIRE(bench.Key(input::Key::Enter));
    CHECK(bench.spin->IsEditing() && bench.app.GetFocus(0).Get() == bench.spin->Editor());
    bench.app.Shutdown();
}

// 글자 모드에 들어갔다가 손대지 않고 나오면 보이는 자릿수로 줄지 않은 값을 확정한다.
TEST(UiFramework_SpinBoxKeepsTheExactValueWhenTheTextIsUntouched) {
    SystemAllocator allocator;
    SpinBench bench(allocator);
    REQUIRE(bench.Build(allocator));
    REQUIRE(bench.spin->SetFractionalDigits(0, 2));
    REQUIRE(bench.spin->SetValue(1.23456));
    REQUIRE(bench.Pointer(PointerEventType::Down, {10, 12}));
    REQUIRE(bench.Pointer(PointerEventType::Up, {10, 12}));
    REQUIRE(bench.spin->IsEditing() && bench.Shown() == "1.23");
    REQUIRE(bench.Key(input::Key::Enter));
    CHECK(bench.spin->Value() == 1.23456 && bench.lastReason == SpinCommitReason::Enter);
    REQUIRE(bench.app.SetFocus(0, SharedPtr<Element>{}));
    CHECK(bench.spin->Value() == 1.23456 && !bench.spin->IsEditing());
    // 고친 글은 그대로 읽는다.
    REQUIRE(bench.Pointer(PointerEventType::Down, {10, 12}));
    REQUIRE(bench.Pointer(PointerEventType::Up, {10, 12}));
    bench.Type("1.2");
    REQUIRE(bench.app.SetFocus(0, SharedPtr<Element>{}));
    CHECK(bench.spin->Value() == 1.2);
    bench.app.Shutdown();
}

// 글자 모드에서 휠로 바꾼 값은 Esc로 되돌아가고, 읽지 못할 글을 남기고 나가면 확정된다.
TEST(UiFramework_SpinBoxRevertTextDropsTypedText) {
    SystemAllocator allocator;
    SpinBench bench(allocator);
    REQUIRE(bench.Build(allocator));
    REQUIRE(bench.spin->SetValue(3));
    REQUIRE(bench.Pointer(PointerEventType::Down, {10, 12}));
    REQUIRE(bench.Pointer(PointerEventType::Up, {10, 12}));
    REQUIRE(bench.spin->IsEditing());
    bench.Type("77");
    // 치는 동안 밖에서 바뀐 값이다. 글자 모드와 초점은 그대로다.
    REQUIRE(bench.spin->SetValue(9) && bench.spin->RevertText());
    CHECK(bench.Shown() == "9.0" && bench.spin->IsEditing() && bench.commits == 0);
    CHECK(bench.spin->Editor()->SelectedText() == "9.0");
    // Escape도 새 값으로 돌아간다.
    bench.Type("55");
    REQUIRE(bench.Key(input::Key::Escape));
    CHECK(bench.Shown() == "9.0");
    REQUIRE(bench.app.SetFocus(0, SharedPtr<Element>{}));
    CHECK(bench.spin->Value() == 9 && bench.lastCommitted == 9 && !bench.spin->IsEditing());
    bench.app.Shutdown();
}

TEST(UiFramework_SpinBoxWheelInTextModeRevertsOrCommits) {
    SystemAllocator allocator;
    SpinBench bench(allocator);
    REQUIRE(bench.Build(allocator));
    REQUIRE(bench.spin->SetFractionalDigits(0, 2));
    REQUIRE(bench.spin->SetValue(1.23456));
    REQUIRE(bench.Pointer(PointerEventType::Down, {10, 12}));
    REQUIRE(bench.Pointer(PointerEventType::Up, {10, 12}));
    REQUIRE(bench.spin->IsEditing());
    PointerEvent wheel{.type = PointerEventType::Wheel, .position = {10, 12}};
    wheel.wheel = 1;
    REQUIRE(bench.app.RoutePointer(wheel));
    REQUIRE(bench.app.RoutePointer(wheel));
    CHECK(SpinNear(bench.spin->Value(), 3.23456) && bench.commits == 0);
    REQUIRE(bench.Key(input::Key::Escape));
    CHECK(bench.spin->Value() == 1.23456 && bench.lastChanged == 1.23456 &&
          bench.Shown() == "1.23" && bench.commits == 0);
    REQUIRE(bench.app.SetFocus(0, SharedPtr<Element>{}));
    CHECK(bench.spin->Value() == 1.23456 && bench.commits == 1);

    REQUIRE(bench.Pointer(PointerEventType::Down, {10, 12}));
    REQUIRE(bench.Pointer(PointerEventType::Up, {10, 12}));
    REQUIRE(bench.app.RoutePointer(wheel));
    bench.Type("-");
    REQUIRE(bench.app.SetFocus(0, SharedPtr<Element>{}));
    CHECK(SpinNear(bench.lastCommitted, 2.23456) && bench.commits == 2 &&
          bench.lastReason == SpinCommitReason::FocusLost && !bench.spin->IsEditing());
    bench.app.Shutdown();
}

TEST(UiFramework_SpinBoxRejectsInvertedEffectiveRanges) {
    SystemAllocator allocator;
    SpinBench bench(allocator);
    REQUIRE(bench.Build(allocator));
    // 형식 범위와 뒤집힌 값 범위(UInt8 최소 0 > 최대 -10)는 받지 않는다. 형식 쪽도 같다.
    REQUIRE(bench.spin->SetNumericKind(NumericKind::UInt8));
    CHECK(!bench.spin->SetValueRange({}, -10.0));
    REQUIRE(bench.spin->SetNumericKind(NumericKind::Double));
    REQUIRE(bench.spin->SetValueRange({}, -10.0));
    CHECK(!bench.spin->SetNumericKind(NumericKind::UInt8));
    CHECK(bench.spin->GetNumericKind() == NumericKind::Double);
    REQUIRE(bench.spin->SetValueRange({}, {}));
    // 값 최소 50 + 슬라이더 최대 10은 실효 슬라이더 범위가 뒤집힌다(어느 순서로 정해도).
    REQUIRE(bench.spin->SetValueRange(50.0, {}));
    CHECK(!bench.spin->SetSliderRange({}, 10.0));
    REQUIRE(bench.spin->SetValueRange({}, {}));
    REQUIRE(bench.spin->SetSliderRange({}, 10.0));
    CHECK(!bench.spin->SetValueRange(50.0, {}));
    REQUIRE(bench.spin->SetSliderRange({}, {}));
    // 최대만 정한 범위 없는 끌기: 크기는 형식 최대까지다(값 최대 0.5로 자르지 않는다) —
    // 12 / 120 × |−10| × 1 = 1.
    REQUIRE(bench.spin->SetValueRange({}, 0.5));
    REQUIRE(bench.spin->SetValue(-10));
    REQUIRE(bench.Pointer(PointerEventType::Down, {10, 12}));
    REQUIRE(bench.Pointer(PointerEventType::Move, {16, 12}));
    REQUIRE(bench.Pointer(PointerEventType::Move, {28, 12}));
    CHECK(SpinNear(bench.spin->Value(), -9));
    REQUIRE(bench.Pointer(PointerEventType::Up, {28, 12}));
    CHECK(SpinNear(bench.lastCommitted, -9));
    bench.app.Shutdown();
}

TEST(UiFramework_SpinBoxReleaseReclampsAndCancelledDragsPairTheirEnd) {
    SystemAllocator allocator;
    SpinBench bench(allocator);
    REQUIRE(bench.Build(allocator));
    // 값 범위 [0, 7]·Delta 4: 끝까지 끌면 놓을 때 Delta에 맞춘 8이 아니라 값 범위 7이다.
    REQUIRE(bench.spin->SetValueRange(0.0, 7.0));
    REQUIRE(bench.spin->SetDelta(4));
    REQUIRE(bench.spin->SetValue(4));
    REQUIRE(bench.Pointer(PointerEventType::Down, {10, 12}));
    REQUIRE(bench.Pointer(PointerEventType::Move, {16, 12}));
    REQUIRE(bench.Pointer(PointerEventType::Move, {2016, 12}));
    REQUIRE(bench.Pointer(PointerEventType::Up, {2016, 12}));
    CHECK(bench.spin->Value() == 7 && bench.lastCommitted == 7 && bench.lastEnded == 7);
    // Ctrl을 누른 채 끈 값은 맞추지 않는다. 떼고 놓으면 맞춘 값이 바뀌어 changed도 낸다.
    REQUIRE(bench.spin->SetValueRange(0.0, 100.0));
    REQUIRE(bench.spin->SetDelta(10));
    REQUIRE(bench.spin->SetValue(40));
    REQUIRE(bench.Pointer(PointerEventType::Down, {10, 12}));
    REQUIRE(bench.Pointer(PointerEventType::Move, {16, 12}));
    REQUIRE(bench.app.RouteKey(0, input::InputEvent::KeyDown(input::Key::LeftControl)));
    // 채움 0.4 × 120 + 12 × 0.1 = 49.2 → 41.
    REQUIRE(bench.Pointer(PointerEventType::Move, {28, 12}));
    CHECK(SpinNear(bench.spin->Value(), 41));
    REQUIRE(bench.app.RouteKey(0, input::InputEvent::KeyUp(input::Key::LeftControl)));
    const int changes = bench.changes;
    REQUIRE(bench.Pointer(PointerEventType::Up, {28, 12}));
    CHECK(bench.spin->Value() == 40 && bench.changes == changes + 1 && bench.lastChanged == 40);
    // 포인터 취소: 끌기 전 값 + committed(Spin) + 끌기 끝.
    int ends = bench.ends;
    REQUIRE(bench.Pointer(PointerEventType::Down, {10, 12}));
    REQUIRE(bench.Pointer(PointerEventType::Move, {16, 12}));
    REQUIRE(bench.Pointer(PointerEventType::Move, {76, 12}));
    CHECK(bench.spin->Value() != 40);
    REQUIRE(bench.Pointer(PointerEventType::Cancel, {76, 12}));
    CHECK(bench.spin->Value() == 40 && bench.ends == ends + 1 && bench.lastEnded == 40);
    CHECK(bench.lastReason == SpinCommitReason::Spin && !bench.spin->IsDragging());
    // capture 잃음(창 초점 잃음 — 모든 포인터 취소)도 같다.
    ends = bench.ends;
    REQUIRE(bench.Pointer(PointerEventType::Down, {10, 12}));
    REQUIRE(bench.Pointer(PointerEventType::Move, {16, 12}));
    REQUIRE(bench.Pointer(PointerEventType::Move, {76, 12}));
    bench.app.CancelAllPointers();
    CHECK(bench.spin->Value() == 40 && bench.ends == ends + 1 && !bench.spin->IsDragging());
    bench.app.Shutdown();
}

TEST(UiFramework_SpinBoxKeepsAccumulatingWhenABindingEchoesTheSameValue) {
    SystemAllocator allocator;
    SpinBench bench(allocator);
    REQUIRE(bench.Build(allocator));
    REQUIRE(bench.spin->SetValueRange(0.0, 100.0));
    REQUIRE(bench.spin->SetDelta(10));
    REQUIRE(bench.spin->SetValue(40));
    // 바뀐 값을 그대로 되돌려 주는 바인딩이다(UE 속성 바인딩).
    SpinBox* spin = bench.spin.Get();
    spin->SetOnChanged(Delegate<void(double)>::CreateLambda(
        [spin](double value) noexcept { (void)spin->SetValue(value); }));
    REQUIRE(bench.Pointer(PointerEventType::Down, {10, 12}));
    REQUIRE(bench.Pointer(PointerEventType::Move, {16, 12}));
    // 1 px마다 +0.83(맞춘 값은 40 그대로) — 8 px 누적하면 46.7 → 50이다.
    for (float x = 17; x <= 24; x += 1) {
        REQUIRE(bench.Pointer(PointerEventType::Move, {x, 12}));
    }

    CHECK(spin->Value() == 50);
    REQUIRE(bench.Pointer(PointerEventType::Up, {24, 12}));
    bench.app.Shutdown();
}

TEST(UiFramework_SpinBoxTouchDragChangesTheValueWithoutCursorLock) {
    SystemAllocator allocator;
    SpinBench bench(allocator);
    REQUIRE(bench.Build(allocator));
    auto cursor = SharedPtr<SpinCursorProbe>::TryMake(allocator);
    REQUIRE(cursor && bench.app.SetCursorService(cursor.Value()));
    REQUIRE(bench.spin->SetValueRange(0.0, 100.0));
    REQUIRE(bench.spin->SetDelta(1));
    REQUIRE(bench.spin->SetValue(42));
    REQUIRE(bench.Pointer(PointerEventType::Down, {10, 12}, PointerSource::Touch));
    REQUIRE(bench.Pointer(PointerEventType::Move, {16, 12}, PointerSource::Touch));
    REQUIRE(bench.Pointer(PointerEventType::Move, {28, 12}, PointerSource::Touch));
    CHECK(bench.spin->Value() == 52 && cursor.Value()->locks == 0);
    REQUIRE(bench.Pointer(PointerEventType::Up, {28, 12}, PointerSource::Touch));
    CHECK(bench.ends == 1 && bench.lastCommitted == 52);
    bench.app.Shutdown();
}

TEST(UiFramework_SpinBoxDynamicSliderRangeGrowsAndMovesWithAlt) {
    SystemAllocator allocator;
    SpinBench bench(allocator);
    REQUIRE(bench.Build(allocator));
    REQUIRE(bench.spin->SetSliderRange(0.0, 100.0));
    REQUIRE(bench.spin->SetValue(50.0));
    double bound = 0;
    bool maximum = false;
    int moves = 0;
    bench.spin->SetOnDynamicSliderRangeChanged(
        Delegate<void(double, bool)>::CreateLambda([&](double next, bool isMax) noexcept {
            ++moves;
            bound = next;
            maximum = isMax;
        }));
    // 꺼져 있으면 넘는 값도 슬라이더 범위를 바꾸지 않는다.
    REQUIRE(bench.spin->SetValue(150.0));
    CHECK(moves == 0 && bench.spin->FillFraction().Value() == 1.0f);
    // 켜면 넘는 값(새 값 기준)으로 끝을 넓힌다 — 켜는 순간 지금 값도 본다.
    bench.spin->SetDynamicSliderRange(true, true);
    CHECK(moves == 1 && maximum && bound == 150);
    REQUIRE(bench.spin->SetValue(-20.0));
    CHECK(moves == 2 && !maximum && bound == -20);
    CHECK(bench.spin->FillFraction().Value() == 0.0f);
    // 끝이 아닌 값에서 Alt+끌기는 끝을 옮기지 않는다.
    REQUIRE(bench.spin->SetValue(10.0));
    REQUIRE(bench.app.RouteKey(0, input::InputEvent::KeyDown(input::Key::LeftAlt)));
    const Vec2 center{SpinView.x * 0.5f, SpinView.y * 0.5f};
    REQUIRE(bench.Pointer(PointerEventType::Down, center));
    REQUIRE(bench.Pointer(PointerEventType::Move, center + Vec2{10, 0}));
    REQUIRE(bench.Pointer(PointerEventType::Move, center + Vec2{20, 0}));
    CHECK(moves == 2);
    REQUIRE(bench.Pointer(PointerEventType::Up, center + Vec2{20, 0}));
    // 끝(최대 150)에서 Alt+끌기는 범위 폭(170)에 비례해 끝을 옮긴다.
    REQUIRE(bench.spin->SetValue(150.0));
    REQUIRE(bench.Pointer(PointerEventType::Down, center));
    REQUIRE(bench.Pointer(PointerEventType::Move, center + Vec2{10, 0}));
    const int before = moves;
    REQUIRE(bench.Pointer(PointerEventType::Move, center + Vec2{10 + SpinView.x, 0}));
    // 폭만큼 끌면 비율 1 × 범위 폭(150 − (−20) = 170)만큼 옮긴다 — 150 + 170 = 320.
    CHECK(moves == before + 1 && maximum && SpinNear(bound, 320));
    REQUIRE(bench.Pointer(PointerEventType::Up, center + Vec2{10 + SpinView.x, 0}));
    (void)bench.app.RouteKey(0, input::InputEvent::KeyUp(input::Key::LeftAlt));
    bench.app.Shutdown();
}

TEST(UiFramework_SpinBoxDynamicSliderRangeShrinksWithoutInvertingAndNeedsASliderEnd) {
    SystemAllocator allocator;
    SpinBench bench(allocator);
    REQUIRE(bench.Build(allocator));
    REQUIRE(bench.spin->SetSliderRange(0.0, 100.0));
    REQUIRE(bench.spin->SetValue(100.0));
    double bound = 0;
    bool maximum = false;
    int moves = 0;
    bench.spin->SetOnDynamicSliderRangeChanged(
        Delegate<void(double, bool)>::CreateLambda([&](double next, bool isMax) noexcept {
            ++moves;
            bound = next;
            maximum = isMax;
        }));
    bench.spin->SetDynamicSliderRange(true, false);
    CHECK(moves == 0);
    // 끝(최대 100)에서 Alt+왼쪽으로 크게 끌면 최대는 최소(0) 아래로 가지 않는다.
    REQUIRE(bench.app.RouteKey(0, input::InputEvent::KeyDown(input::Key::LeftAlt)));
    const Vec2 center{SpinView.x * 0.5f, SpinView.y * 0.5f};
    REQUIRE(bench.Pointer(PointerEventType::Down, center));
    REQUIRE(bench.Pointer(PointerEventType::Move, center + Vec2{-10, 0}));
    REQUIRE(bench.Pointer(PointerEventType::Move, center + Vec2{-10 - SpinView.x * 5, 0}));
    CHECK(moves == 1 && maximum && bound == 0);
    REQUIRE(bench.Pointer(PointerEventType::Up, center + Vec2{-10 - SpinView.x * 5, 0}));
    (void)bench.app.RouteKey(0, input::InputEvent::KeyUp(input::Key::LeftAlt));
    bench.app.Shutdown();

    // 슬라이더 범위가 없으면 켜도 끝이 움직이지 않는다.
    SpinBench unbounded(allocator);
    REQUIRE(unbounded.Build(allocator));
    int openMoves = 0;
    unbounded.spin->SetOnDynamicSliderRangeChanged(
        Delegate<void(double, bool)>::CreateLambda([&](double, bool) noexcept { ++openMoves; }));
    unbounded.spin->SetDynamicSliderRange(true, true);
    REQUIRE(unbounded.spin->SetValue(1.0e6));
    REQUIRE(unbounded.spin->SetValue(-1.0e6));
    CHECK(openMoves == 0 && !unbounded.spin->FillFraction());
    unbounded.app.Shutdown();
}

} // namespace rocks::ui
