#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <UiCore/ManualClock.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Colors/ColorPicker.h>
#include <UiFramework/Colors/EyeDropperButton.h>
#include <UiFramework/Layout/AnchorCanvas.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

// 스포이드 시험이다(Docs/Design/UiToolkit 25.8절 — UE SEyeDropperButton): 가짜 화면 색 서비스와
// 수동 시계 프레임으로 켜기(놓음)·키보드로는 켜지지 않음, 버튼을 벗어난 뒤에만 읽기·되돌아오면
// 멈춤, 같은 자리는 다시 알리지 않음, 읽기 실패 프레임 유지, 놓음 확정, Esc 취소, capture 잃음(밖
// 확정·위 취소), 서비스 없음 비활성, 선택기 연결(시작 색으로 취소·알파 유지·Esc는 스포이드만).

namespace rocks::ui {

namespace {

// 코드 포인트마다 8 px 폭 클러스터 하나다.
class DropperTestShaper final : public TextShaper {
public:
    explicit DropperTestShaper(Allocator& allocator) noexcept : allocator_(allocator) {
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

// 정해 둔 자리·색을 돌려주는 가짜 화면 색 서비스다(읽은 횟수를 센다).
class DropperScreenProbe final : public ScreenColorService {
public:
    Result<ScreenColorSample> ReadUnderCursor() noexcept override {
        ++reads;
        if (failure != ErrorCode::None) {
            return Result<ScreenColorSample>::Failure(failure);
        }

        return Result<ScreenColorSample>::Success(sample);
    }

    ScreenColorSample sample{{500, 400}, {0.25f, 0.5f, 0.75f, 1}};
    ErrorCode failure = ErrorCode::None;
    int reads = 0;
};

constexpr float DropperFontSize = 10.0f;
constexpr Vec2 DropperWindowSize{240, 120};
constexpr double DropperFrameStep = 1.0 / 60.0;
// 버튼 자리(캔버스 슬롯)와 그 가운데·바깥 점이다.
constexpr Vec2 DropperCenter{34, 24};
constexpr Vec2 DropperOutside{180, 90};

struct DropperBench {
    explicit DropperBench(Allocator& allocator) noexcept : app(allocator) {
        app.SetClock(clock.Function());
    }

    Result<void> Build(Allocator& allocator, bool withService) noexcept {
        auto shaper = SharedPtr<DropperTestShaper>::TryMake(allocator, allocator);
        auto made = shaper
                        ? SharedPtr<EyeDropperButton>::TryMake(allocator, allocator, shaper.Value())
                        : Result<SharedPtr<EyeDropperButton>>::Failure(shaper.Error());
        auto canvas = SharedPtr<AnchorCanvas>::TryMake(allocator, allocator);
        auto service = SharedPtr<DropperScreenProbe>::TryMake(allocator);
        if (!made || !canvas || !service) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        dropper = made.Value();
        probe = service.Value();
        auto ready = dropper->Initialize(DropperFontSize);
        if (ready) {
            ready =
                canvas.Value()->TryAddSlot(dropper, {.offset = {10, 10, 48, 28}, .alignment = {}});
        }

        if (!ready) {
            return ready;
        }

        dropper->SetOnBegin(Delegate<void()>::CreateLambda([this]() noexcept { ++begins; }));
        dropper->SetOnValueChanged(
            Delegate<void(LinearColor)>::CreateLambda([this](LinearColor color) noexcept {
                ++values;
                lastValue = color;
            }));
        dropper->SetOnComplete(Delegate<void(bool)>::CreateLambda([this](bool cancelled) noexcept {
            ++completes;
            lastCancelled = cancelled;
        }));
        if (withService) {
            ready = app.SetScreenColorService(probe);
            if (!ready) {
                return ready;
            }
        }

        app.SetRoot(canvas.Value());
        Frame();
        return Result<void>::Success();
    }

    // 프레임 하나(시각 전진 → 프레임 시작 → 배치 — 프레임 타이머가 돈다)다.
    void Frame() noexcept {
        clock.Advance(DropperFrameStep);
        app.BeginFrame();
        (void)app.PrepareLayout(Geometry::Root(DropperWindowSize, {}), 1);
    }

    void Pointer(PointerEventType type, Vec2 at) noexcept {
        (void)app.RoutePointer({.type = type, .position = at});
    }

    ManualClock clock;
    Application app;
    SharedPtr<EyeDropperButton> dropper;
    SharedPtr<DropperScreenProbe> probe;
    int begins = 0;
    int values = 0;
    int completes = 0;
    bool lastCancelled = false;
    LinearColor lastValue{};
};

} // namespace

TEST(UiFramework_EyeDropperSamplesOnlyAfterLeavingTheButton) {
    SystemAllocator allocator;
    DropperBench bench(allocator);
    REQUIRE(bench.Build(allocator, true));
    CHECK(bench.dropper->IsEnabled());
    // 키보드(Enter)로는 켜지지 않는다.
    REQUIRE(bench.app.SetFocus(0, *bench.dropper, FocusCause::Navigation));
    (void)bench.app.RouteKey(0, input::InputEvent::KeyDown(input::Key::Enter));
    (void)bench.app.RouteKey(0, input::InputEvent::KeyUp(input::Key::Enter));
    CHECK(!bench.dropper->IsActive());
    // 누르고 놓으면 켜진다. 아직 버튼 위라 읽지 않고 커서도 그대로다.
    bench.Pointer(PointerEventType::Down, DropperCenter);
    bench.Pointer(PointerEventType::Up, DropperCenter);
    REQUIRE(bench.dropper->IsActive());
    CHECK(bench.begins == 1);
    CHECK(bench.app.GetFocus(0).Get() == bench.dropper.Get());
    bench.Frame();
    CHECK(bench.probe->reads == 0);
    CHECK(bench.app.QueryMouseCursor(DropperCenter) != input::MouseCursor::EyeDropper);
    // 벗어나면 프레임마다 읽고, 자리가 바뀐 프레임만 알린다.
    bench.Pointer(PointerEventType::Move, DropperOutside);
    CHECK(bench.app.QueryMouseCursor(DropperOutside) == input::MouseCursor::EyeDropper);
    bench.Frame();
    CHECK(bench.probe->reads == 1 && bench.values == 1);
    CHECK(bench.lastValue == LinearColor(0.25f, 0.5f, 0.75f, 1));
    bench.Frame();
    CHECK(bench.probe->reads == 2 && bench.values == 1);
    bench.probe->sample.position = {501, 400};
    bench.probe->sample.color = {1, 0, 0, 1};
    bench.Frame();
    CHECK(bench.values == 2 && bench.lastValue.r == 1.0f);
    // 읽기 실패 프레임은 색을 바꾸지 않는다.
    bench.probe->failure = ErrorCode::NotReady;
    bench.probe->sample.position = {600, 400};
    bench.Frame();
    CHECK(bench.probe->reads == 4 && bench.values == 2);
    bench.probe->failure = ErrorCode::None;
    // 버튼 위로 돌아오면 멈추고, 다시 나가면 이어 간다.
    bench.Pointer(PointerEventType::Move, DropperCenter);
    bench.Frame();
    CHECK(bench.probe->reads == 4);
    bench.Pointer(PointerEventType::Move, DropperOutside);
    bench.Frame();
    CHECK(bench.probe->reads == 5 && bench.values == 3);
    // 다음 놓음은 확정이다.
    bench.Pointer(PointerEventType::Down, DropperOutside);
    bench.Pointer(PointerEventType::Up, DropperOutside);
    CHECK(!bench.dropper->IsActive() && bench.completes == 1 && !bench.lastCancelled);
    bench.Frame();
    CHECK(bench.probe->reads == 5);
    bench.app.Shutdown();
}

TEST(UiFramework_EyeDropperEndsOnEscapeAndCaptureLoss) {
    SystemAllocator allocator;
    // Esc는 취소다.
    {
        DropperBench bench(allocator);
        REQUIRE(bench.Build(allocator, true));
        const Vec2 idleSize = bench.dropper->GetDesiredSize();
        bench.Pointer(PointerEventType::Down, DropperCenter);
        bench.Pointer(PointerEventType::Up, DropperCenter);
        REQUIRE(bench.dropper->IsActive());
        bench.Frame();
        CHECK(bench.dropper->GetDesiredSize() == idleSize);
        REQUIRE(bench.app.RouteKey(0, input::InputEvent::KeyDown(input::Key::Escape)));
        CHECK(!bench.dropper->IsActive() && bench.completes == 1 && bench.lastCancelled);
        bench.app.Shutdown();
    }

    // 버튼 밖에서 capture를 잃으면 확정, 버튼 위에서 잃으면 취소다.
    {
        DropperBench bench(allocator);
        REQUIRE(bench.Build(allocator, true));
        bench.Pointer(PointerEventType::Down, DropperCenter);
        bench.Pointer(PointerEventType::Up, DropperCenter);
        bench.Pointer(PointerEventType::Move, DropperOutside);
        bench.app.ReleasePointerCaptures(*bench.dropper);
        CHECK(!bench.dropper->IsActive() && bench.completes == 1 && !bench.lastCancelled);
        bench.Pointer(PointerEventType::Down, DropperCenter);
        bench.Pointer(PointerEventType::Up, DropperCenter);
        REQUIRE(bench.dropper->IsActive());
        bench.app.ReleasePointerCaptures(*bench.dropper);
        CHECK(!bench.dropper->IsActive() && bench.completes == 2 && bench.lastCancelled);
        bench.app.Shutdown();
    }

    // 서비스가 없으면 비활성이라 누르고 놓아도 켜지지 않는다.
    {
        DropperBench bench(allocator);
        REQUIRE(bench.Build(allocator, false));
        CHECK(!bench.dropper->IsEnabled());
        bench.Pointer(PointerEventType::Down, DropperCenter);
        bench.Pointer(PointerEventType::Up, DropperCenter);
        CHECK(!bench.dropper->IsActive() && bench.begins == 0);
        bench.app.Shutdown();
    }
}

TEST(UiFramework_ColorPickerEyeDropperRevertsToItsStartColor) {
    SystemAllocator allocator;
    ManualClock clock;
    Application app(allocator);
    app.SetClock(clock.Function());
    auto shaper = SharedPtr<DropperTestShaper>::TryMake(allocator, allocator);
    auto probe = SharedPtr<DropperScreenProbe>::TryMake(allocator);
    REQUIRE(shaper && probe);
    auto picker = SharedPtr<ColorPicker>::TryMake(allocator, allocator, shaper.Value(), Platform{});
    REQUIRE(picker);
    int closeRequests = 0;
    ColorPickerArgs args;
    args.initialColor = {0, 0, 1, 0.5f};
    REQUIRE(picker.Value()->Initialize(Move(args), DropperFontSize));
    picker.Value()->SetOnRequestClose(
        Delegate<void()>::CreateLambda([&closeRequests]() noexcept { ++closeRequests; }));
    REQUIRE(app.SetScreenColorService(probe.Value()));
    app.SetRoot(picker.Value());
    const auto frame = [&]() noexcept {
        clock.Advance(DropperFrameStep);
        app.BeginFrame();
        (void)app.PrepareLayout(Geometry::Root(picker.Value()->ComputeDesiredSize(1), {}), 1);
    };
    frame();
    EyeDropperButton& dropper = *picker.Value()->EyeDropper();
    const Geometry& at = dropper.GetGeometry();
    const Vec2 center = at.render.Apply(at.size * 0.5f);
    (void)app.RoutePointer({.type = PointerEventType::Down, .position = center});
    (void)app.RoutePointer({.type = PointerEventType::Up, .position = center});
    REQUIRE(dropper.IsActive() && picker.Value()->IsInteractive());
    // 화면 색은 반영하되 알파는 지금 값(0.5)을 둔다.
    (void)app.RoutePointer({.type = PointerEventType::Move, .position = {2, 2}});
    frame();
    CHECK(picker.Value()->CurrentColor() == LinearColor(0.25f, 0.5f, 0.75f, 0.5f));
    // Esc는 스포이드만 취소하고(선택기는 닫지 않는다) 스포이드 시작 때 색으로 되돌린다.
    REQUIRE(app.RouteKey(0, input::InputEvent::KeyDown(input::Key::Escape)));
    CHECK(!dropper.IsActive() && !picker.Value()->IsInteractive() && closeRequests == 0);
    const LinearColor reverted = picker.Value()->CurrentColor();
    CHECK(math::Abs(reverted.r) < 1e-5f && math::Abs(reverted.g) < 1e-5f &&
          math::Abs(reverted.b - 1) < 1e-5f && reverted.a == 0.5f);
    // 켜진 채 닫히면 취소로 끝낸다.
    (void)app.RoutePointer({.type = PointerEventType::Down, .position = center});
    (void)app.RoutePointer({.type = PointerEventType::Up, .position = center});
    REQUIRE(dropper.IsActive());
    picker.Value()->NotifyClosed();
    CHECK(!dropper.IsActive() && !picker.Value()->IsInteractive());
    app.Shutdown();
}

} // namespace rocks::ui
