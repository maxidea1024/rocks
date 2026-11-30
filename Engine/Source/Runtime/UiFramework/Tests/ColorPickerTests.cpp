#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <UiCore/ManualClock.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Colors/ColorArea.h>
#include <UiFramework/Colors/ColorPicker.h>
#include <UiFramework/Colors/ColorPickerMath.h>
#include <UiFramework/Colors/ColorSlider.h>
#include <UiFramework/Colors/ColorWheel.h>
#include <UiFramework/Controls/EditableText.h>
#include <UiFramework/Controls/EditableTextBox.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

// 고급 선택기 시험이다(Docs/Design/UiToolkit 25.6절 — UE SColorPicker): 처음 상태, 갱신 조건 조합
// (실시간·놓을 때만·확인 때만·인라인), 휠 V·A 보정, 확인·취소·닫기 규칙과 콜백 순서, 16진(같은
// 글자· 잘못된 글자·sRGB), 성능 느림(콜백 안 시계 전진), 모드 전환(오른쪽 누름 저장 안 함·버튼
// 저장), Esc.

namespace rocks::ui {

namespace {

// 코드 포인트마다 8 px 폭 클러스터 하나다.
class PickerTestShaper final : public TextShaper {
public:
    explicit PickerTestShaper(Allocator& allocator) noexcept : allocator_(allocator) {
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

constexpr float PickerFontSize = 10.0f;

struct PickerBench {
    explicit PickerBench(Allocator& allocator) noexcept : app(allocator) {
        app.SetClock(clock.Function());
    }

    Result<void> Build(Allocator& allocator, ColorPickerArgs&& args) noexcept {
        auto shaper = SharedPtr<PickerTestShaper>::TryMake(allocator, allocator);
        if (!shaper) {
            return Result<void>::Failure(shaper.Error());
        }

        auto made =
            SharedPtr<ColorPicker>::TryMake(allocator, allocator, shaper.Value(), Platform{});
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        picker = made.Value();
        args.onCommitted =
            Delegate<void(LinearColor)>::CreateLambda([this](LinearColor color) noexcept {
                ++commits;
                lastCommitted = color;
                clock.Advance(commitCost);
            });
        args.onInteractiveBegin = Delegate<void()>::CreateLambda([this]() noexcept { ++begins; });
        args.onInteractiveEnd = Delegate<void()>::CreateLambda([this]() noexcept { ++ends; });
        args.onClosed = Delegate<void()>::CreateLambda([this]() noexcept { ++closes; });
        args.onSettingsChanged = Delegate<void(const ColorPickerSettings&)>::CreateLambda(
            [this](const ColorPickerSettings&) noexcept { ++settingsChanges; });
        auto ready = picker->Initialize(Move(args), PickerFontSize);
        if (!ready) {
            return ready;
        }

        picker->SetOnRequestClose(
            Delegate<void()>::CreateLambda([this]() noexcept { ++closeRequests; }));
        app.SetRoot(picker);
        return app.PrepareLayout(Geometry::Root(picker->ComputeDesiredSize(1), {}), 1);
    }

    Result<bool> Pointer(PointerEventType type, Vec2 at,
                         input::MouseButton button = input::MouseButton::Left) noexcept {
        return app.RoutePointer({.type = type, .position = at, .button = button});
    }

    // 색상환 안 로컬 점(색 영역 원점 기준)을 창 좌표로.
    Vec2 WheelPoint(Vec2 local) const noexcept {
        return picker->ActiveArea()->GetGeometry().render.Apply(local);
    }

    ManualClock clock;
    Application app;
    SharedPtr<ColorPicker> picker;
    double commitCost = 0;
    int commits = 0;
    int begins = 0;
    int ends = 0;
    int closes = 0;
    int closeRequests = 0;
    int settingsChanges = 0;
    LinearColor lastCommitted{};
};

bool PickerNear(float a, float b, float tolerance = 1e-3f) noexcept {
    return math::Abs(a - b) <= tolerance;
}

} // namespace

TEST(UiFramework_ColorPickerShowsTheInitialColor) {
    SystemAllocator allocator;
    PickerBench bench(allocator);
    ColorPickerArgs args;
    args.initialColor = {1, 0, 0, 0.5f};
    REQUIRE(bench.Build(allocator, Move(args)));
    // 내용 폭 462(UE DEFAULT_WINDOW_SIZE)에 팝업 틀(창 틀 여백)을 더한다. 위에는 제목 막대가 있다.
    const WindowStyle& window = DefaultWindowStyle();
    CHECK(bench.picker->ComputeDesiredSize(1).x ==
          462 + window.borderPadding.x + window.borderPadding.z);
    CHECK(bench.picker->ActiveArea()->GetGeometry().render.Apply({}).y ==
          window.borderPadding.y + window.buttonSize.y + ColorPickerPadding);
    CHECK(bench.picker->CurrentColor() == LinearColor(1, 0, 0, 0.5f));
    CHECK(PickerNear(bench.picker->CurrentHsv().g, 1) &&
          PickerNear(bench.picker->CurrentHsv().b, 1));
    REQUIRE(bench.picker->Slider(ColorPickerChannel::Red));
    CHECK(bench.picker->Slider(ColorPickerChannel::Red)->Value() == 1.0);
    CHECK(bench.picker->Slider(ColorPickerChannel::Alpha)->Value() == 0.5);
    // 16진은 sRGB 대문자 8자리다.
    char hex[Color::HexTextCapacity] = {};
    bench.picker->WriteHexText(hex);
    CHECK(StringView(hex) == "FF000080");
    REQUIRE(bench.picker->HexBox());
    CHECK(bench.picker->HexBox()->Editor().GetText() == "FF000080");
    CHECK(bench.commits == 0);
    bench.app.Shutdown();
}

TEST(UiFramework_ColorPickerRefreshPoliciesFollowUe) {
    SystemAllocator allocator;
    // 기본: 끄는 동안 실시간 반영, 끝에도 반영.
    {
        PickerBench bench(allocator);
        ColorPickerArgs args;
        args.initialColor = {1, 1, 1, 1};
        REQUIRE(bench.Build(allocator, Move(args)));
        REQUIRE(bench.Pointer(PointerEventType::Down, bench.WheelPoint({150, 100})));
        CHECK(bench.begins == 1 && bench.commits == 1);
        (void)bench.Pointer(PointerEventType::Up, bench.WheelPoint({150, 100}));
        CHECK(bench.ends == 1 && bench.commits == 2);
        bench.app.Shutdown();
    }

    // 놓을 때만: 끄는 동안 반영하지 않고 끝에 한 번.
    {
        PickerBench bench(allocator);
        ColorPickerArgs args;
        args.onlyRefreshOnMouseUp = true;
        REQUIRE(bench.Build(allocator, Move(args)));
        REQUIRE(bench.Pointer(PointerEventType::Down, bench.WheelPoint({150, 100})));
        CHECK(bench.commits == 0);
        (void)bench.Pointer(PointerEventType::Up, bench.WheelPoint({150, 100}));
        CHECK(bench.commits == 1);
        bench.app.Shutdown();
    }

    // 확인 때만: 끝에도 반영하지 않고 확인에서 반영한다.
    {
        PickerBench bench(allocator);
        ColorPickerArgs args;
        args.onlyRefreshOnOk = true;
        REQUIRE(bench.Build(allocator, Move(args)));
        REQUIRE(bench.Pointer(PointerEventType::Down, bench.WheelPoint({150, 100})));
        (void)bench.Pointer(PointerEventType::Up, bench.WheelPoint({150, 100}));
        CHECK(bench.commits == 0);
        bench.picker->Ok();
        CHECK(bench.commits == 1 && bench.closeRequests == 1);
        bench.app.Shutdown();
    }

    // 인라인 + 확인 때만: 인라인은 확인이 없어 실시간으로 반영한다.
    {
        PickerBench bench(allocator);
        ColorPickerArgs args;
        args.onlyRefreshOnOk = true;
        args.inlineForm = true;
        REQUIRE(bench.Build(allocator, Move(args)));
        CHECK(!bench.picker->HexBox());
        REQUIRE(bench.Pointer(PointerEventType::Down, bench.WheelPoint({150, 100})));
        CHECK(bench.commits == 1);
        (void)bench.Pointer(PointerEventType::Up, bench.WheelPoint({150, 100}));
        bench.app.Shutdown();
    }
}

TEST(UiFramework_ColorPickerWheelRestoresValueAndAlpha) {
    SystemAllocator allocator;
    PickerBench bench(allocator);
    ColorPickerArgs args;
    args.initialColor = {0, 0, 0, 0};
    REQUIRE(bench.Build(allocator, Move(args)));
    // 검정·투명에서 휠을 누르면 V = 1·A = 1이다(UE 1050–1062행).
    REQUIRE(bench.Pointer(PointerEventType::Down, bench.WheelPoint({150, 100})));
    CHECK(PickerNear(bench.picker->CurrentHsv().b, 1) &&
          PickerNear(bench.picker->CurrentHsv().a, 1));
    (void)bench.Pointer(PointerEventType::Up, bench.WheelPoint({150, 100}));
    bench.app.Shutdown();
}

TEST(UiFramework_ColorPickerOkCancelAndCloseRules) {
    SystemAllocator allocator;
    // 취소: 취소 콜백이 없으면 처음 색으로 강제 반영 + 닫기 요청.
    {
        PickerBench bench(allocator);
        ColorPickerArgs args;
        args.initialColor = {0.2f, 0.4f, 0.6f, 1};
        REQUIRE(bench.Build(allocator, Move(args)));
        REQUIRE(bench.Pointer(PointerEventType::Down, bench.WheelPoint({190, 100})));
        (void)bench.Pointer(PointerEventType::Up, bench.WheelPoint({190, 100}));
        bench.picker->Cancel();
        CHECK(bench.closeRequests == 1);
        CHECK(PickerNear(bench.lastCommitted.r, 0.2f) && PickerNear(bench.lastCommitted.b, 0.6f));
        bench.picker->NotifyClosed();
        bench.picker->NotifyClosed();
        CHECK(bench.closes == 1);
        bench.app.Shutdown();
    }

    // 취소 콜백이 있으면 그것만 처음 색으로 부른다.
    {
        PickerBench bench(allocator);
        ColorPickerArgs args;
        args.initialColor = {0.2f, 0.4f, 0.6f, 1};
        LinearColor cancelled{};
        args.onCancelled = Delegate<void(LinearColor)>::CreateLambda(
            [&cancelled](LinearColor color) noexcept { cancelled = color; });
        REQUIRE(bench.Build(allocator, Move(args)));
        const int commits = bench.commits;
        bench.picker->Cancel();
        CHECK(PickerNear(cancelled.g, 0.4f) && bench.commits == commits);
        bench.app.Shutdown();
    }

    // 확인·취소 없이 닫힘: 확인 때만 갱신이면 처음 색으로 되돌리고, 끄는 중이면 끝을 먼저 낸다.
    {
        PickerBench bench(allocator);
        ColorPickerArgs args;
        args.initialColor = {0.2f, 0.4f, 0.6f, 1};
        args.onlyRefreshOnOk = true;
        REQUIRE(bench.Build(allocator, Move(args)));
        REQUIRE(bench.Pointer(PointerEventType::Down, bench.WheelPoint({190, 100})));
        CHECK(bench.picker->IsInteractive());
        bench.picker->NotifyClosed();
        CHECK(!bench.picker->IsInteractive() && bench.ends == 1 && bench.closes == 1);
        // 확인 때만이고 인라인이 아니면 되돌림 반영도 막힌다(UE와 같다).
        CHECK(bench.commits == 0);
        bench.app.Shutdown();
    }
}

TEST(UiFramework_ColorPickerHexCommitsParsesAndRejects) {
    SystemAllocator allocator;
    PickerBench bench(allocator);
    ColorPickerArgs args;
    args.initialColor = {3, 0, 0, 1};
    REQUIRE(bench.Build(allocator, Move(args)));
    EditableTextBox& box = *bench.picker->HexBox();
    EditableText& editor = box.Editor();
    const auto type = [&](StringView text) noexcept {
        (void)bench.app.SetFocus(0, editor, FocusCause::Pointer);
        editor.SelectAllText();
        for (usize i = 0; i < text.ByteCount(); ++i) {
            (void)bench.app.RouteKey(0,
                                     input::InputEvent::Text(static_cast<uint8>(text.Data()[i])));
        }

        (void)bench.app.RouteKey(0, input::InputEvent::KeyDown(input::Key::Enter));
    };
    // 표시값(HDR을 1로 자른 FF0000FF)과 같은 글자는 아무것도 하지 않는다 — HDR이 잘리지 않는다.
    type("FF0000FF");
    CHECK(bench.picker->CurrentColor().r == 3.0f && bench.commits == 0);
    // 잘못된 글자는 오류 표시이고 색은 그대로다.
    type("XYZ");
    CHECK(box.HasError() && bench.picker->CurrentColor().r == 3.0f);
    // sRGB 16진(80 → 선형 약 0.216), 오류는 지운다.
    type("#008000");
    CHECK(!box.HasError());
    CHECK(PickerNear(bench.picker->CurrentColor().g, LinearColor::FromSRGB(Color(0, 0x80, 0)).g) &&
          bench.picker->CurrentColor().r == 0.0f);
    CHECK(bench.commits == 1);
    bench.app.Shutdown();
}

TEST(UiFramework_ColorPickerPausesLiveUpdatesWhenCommitsAreSlow) {
    SystemAllocator allocator;
    PickerBench bench(allocator);
    ColorPickerArgs args;
    REQUIRE(bench.Build(allocator, Move(args)));
    // 반영 콜백이 0.2초 걸린다(콜백 안에서 수동 시계를 앞당긴다).
    bench.commitCost = 0.2;
    REQUIRE(bench.Pointer(PointerEventType::Down, bench.WheelPoint({150, 100})));
    CHECK(bench.commits == 1 && bench.picker->IsPerformanceLimited());
    // 느린 동안 끄는 이동은 반영하지 않는다.
    REQUIRE(bench.Pointer(PointerEventType::Move, bench.WheelPoint({150, 140})));
    CHECK(bench.commits == 1);
    // 끝은 반영하고(빠르면) 표지를 푼다.
    bench.commitCost = 0;
    (void)bench.Pointer(PointerEventType::Up, bench.WheelPoint({150, 100}));
    CHECK(bench.commits == 2 && !bench.picker->IsPerformanceLimited());
    bench.app.Shutdown();
}

TEST(UiFramework_ColorPickerCyclesModesAndHandlesEscape) {
    SystemAllocator allocator;
    PickerBench bench(allocator);
    ColorPickerArgs args;
    REQUIRE(bench.Build(allocator, Move(args)));
    CHECK(bench.picker->Settings().mode == ColorPickerMode::Wheel);
    // 색 영역 오른쪽 누름은 다음 모드이고 저장하지 않는다.
    REQUIRE(bench.Pointer(PointerEventType::Down, bench.WheelPoint({20, 20}),
                          input::MouseButton::Right));
    CHECK(bench.picker->Settings().mode == ColorPickerMode::Spectrum && bench.settingsChanges == 0);
    (void)bench.Pointer(PointerEventType::Up, bench.WheelPoint({20, 20}),
                        input::MouseButton::Right);
    // 모드 바꾸기(버튼과 같은 경로)는 저장한다.
    bench.picker->SetMode(ColorPickerMode::Square, true);
    CHECK(bench.picker->Settings().mode == ColorPickerMode::Square && bench.settingsChanges == 1);
    // Esc는 취소다.
    REQUIRE(bench.app.SetFocus(0, *bench.picker->ActiveArea(), FocusCause::Pointer));
    REQUIRE(bench.app.RouteKey(0, input::InputEvent::KeyDown(input::Key::Escape)));
    CHECK(bench.closeRequests == 1);
    bench.app.Shutdown();
}

} // namespace rocks::ui
