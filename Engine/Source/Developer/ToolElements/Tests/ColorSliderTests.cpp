#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <UiCore/PaintList.h>
#include <ToolElements/Colors/ColorSlider.h>
#include <UiFramework/Controls/SpinBox.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

// 색 막대 시험이다(Docs/Design/UiToolkit 25.5절 — UE SColorSlider): 가로·세로 배치, 선택자 위치
// (길이 − 두께), 막대 절대 끌기와 단계, 사건 순서, 동적 최대, 세로 그라데이션(시작이 아래), 잘못된
// 입력.

namespace rocks::ui {

namespace {

// 코드 포인트마다 8 px 폭 클러스터 하나다.
class SliderTestShaper final : public TextShaper {
public:
    explicit SliderTestShaper(Allocator& allocator) noexcept : allocator_(allocator) {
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

constexpr float SliderFontSize = 10.0f;

struct SliderBench {
    explicit SliderBench(Allocator& allocator) noexcept : list(allocator) {
    }

    Result<void> Build(Allocator& allocator, ColorSliderOrientation orientation) noexcept {
        auto shaper = SharedPtr<SliderTestShaper>::TryMake(allocator, allocator);
        if (!shaper) {
            return Result<void>::Failure(shaper.Error());
        }

        auto made =
            SharedPtr<ColorSlider>::TryMake(allocator, allocator, shaper.Value(), Platform{});
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        slider = made.Value();
        auto ready = slider->Initialize(SliderFontSize, orientation);
        if (!ready) {
            return ready;
        }

        slider->SetOnValueChanged(
            Delegate<void(double)>::CreateLambda([this](double value) noexcept {
                ++changes;
                lastChanged = value;
            }));
        slider->SetOnBarDragBegin(Delegate<void()>::CreateLambda([this]() noexcept { ++begins; }));
        slider->SetOnBarDragEnd(Delegate<void(double)>::CreateLambda([this](double value) noexcept {
            ++ends;
            lastEnded = value;
        }));
        return slider->Arrange(Geometry::Root(slider->ComputeDesiredSize(1), {}));
    }

    PointerReply Pointer(PointerEventType type, Vec2 at) noexcept {
        return slider->OnPointerEvent({.type = type, .position = at});
    }

    PaintList list;
    SharedPtr<ColorSlider> slider;
    int changes = 0;
    int begins = 0;
    int ends = 0;
    double lastChanged = 0;
    double lastEnded = 0;
};

bool SliderNear(double a, double b) noexcept {
    return math::Abs(a - b) < 1e-4;
}

} // namespace

TEST(ToolElements_ColorSliderLaysOutLabelBarAndSpinBox) {
    SystemAllocator allocator;
    SliderBench bench(allocator);
    REQUIRE(bench.Build(allocator, ColorSliderOrientation::Horizontal));
    CHECK(bench.slider->ComputeDesiredSize(1) == ColorSliderHorizontalSize);
    // [레이블 8] + 8 + [막대 123] + 8 + [숫자 칸 60].
    const Box2<float> bar = bench.slider->BarBounds();
    CHECK(bar.min == Vec2(16, 0) && bar.max == Vec2(139, 20));
    REQUIRE(bench.slider->Spin());
    CHECK(bench.slider->Spin()->GetGeometry().render.Apply({}) == Vec2(147, 0));
    CHECK(bench.slider->Spin()->GetGeometry().size == Vec2(60, 20));
    // 선택자: 비율 × (길이 − 두께 3), y 1·높이 18.
    REQUIRE(bench.slider->SetValue(0.5));
    const Box2<float> selector = bench.slider->SelectorBounds();
    CHECK(selector.min == Vec2(16 + 60, 1) && selector.max == Vec2(16 + 63, 19));
    CHECK(SliderNear(bench.slider->Spin()->Value(), 0.5));
}

TEST(ToolElements_ColorSliderDragsAbsolutelyAndSnapsToDelta) {
    SystemAllocator allocator;
    SliderBench bench(allocator);
    REQUIRE(bench.Build(allocator, ColorSliderOrientation::Horizontal));
    // 막대 위 비율 0.25 자리(16 + 1.5 + 0.25 × 120)를 누르면 그 값이다(단계 0.01).
    CHECK(bench.Pointer(PointerEventType::Down, {47.5f, 10}).capture);
    CHECK(bench.begins == 1 && bench.changes == 1 && SliderNear(bench.lastChanged, 0.25));
    CHECK(bench.slider->IsDragging());
    // 막대 밖으로 끌어도 범위로 자른다.
    REQUIRE(bench.Pointer(PointerEventType::Move, {400, 10}).handled);
    CHECK(SliderNear(bench.slider->Value(), 1.0));
    CHECK(bench.Pointer(PointerEventType::Up, {400, 10}).releaseCapture);
    CHECK(bench.ends == 1 && SliderNear(bench.lastEnded, 1.0) && !bench.slider->IsDragging());
    // 단계 0.1: 비율 0.26 → 0.3.
    REQUIRE(bench.slider->SetDelta(0.1));
    REQUIRE(bench.Pointer(PointerEventType::Down, {16 + 1.5f + 0.26f * 120, 10}).handled);
    CHECK(SliderNear(bench.slider->Value(), 0.3));
    (void)bench.Pointer(PointerEventType::Up, {0, 0});
    // 막대 밖 누름(레이블·숫자 칸 자리)은 처리하지 않는다.
    CHECK(!bench.Pointer(PointerEventType::Down, {4, 10}).handled);
}

TEST(ToolElements_ColorSliderGrowsTheSliderMaximumForHdr) {
    SystemAllocator allocator;
    SliderBench bench(allocator);
    REQUIRE(bench.Build(allocator, ColorSliderOrientation::Horizontal));
    REQUIRE(bench.slider->SetValue(2.5));
    CHECK(bench.slider->SliderMaximum() == 2.5);
    CHECK(bench.slider->SelectorBounds().max.x == 139);
    // 끄면 막대 최대는 그대로이고 선택자는 끝에 머문다.
    SliderBench fixed(allocator);
    REQUIRE(fixed.Build(allocator, ColorSliderOrientation::Horizontal));
    fixed.slider->SetDynamicMaximum(false);
    REQUIRE(fixed.slider->SetValue(2.5));
    CHECK(fixed.slider->SliderMaximum() == 1 && fixed.slider->Value() == 2.5);
    // 숫자 범위로 자른다.
    REQUIRE(fixed.slider->SetSpinRange(0.0, 1.0));
    CHECK(fixed.slider->Value() == 1.0);
}

TEST(ToolElements_ColorSliderVerticalPaintsTheStartAtTheBottom) {
    SystemAllocator allocator;
    SliderBench bench(allocator);
    REQUIRE(bench.Build(allocator, ColorSliderOrientation::Vertical));
    CHECK(!bench.slider->Spin());
    CHECK(bench.slider->ComputeDesiredSize(1) == ColorSliderVerticalSize);
    const LinearColor colors[] = {{0, 0, 0, 1}, {1, 0, 0, 1}};
    REQUIRE(bench.slider->SetGradient(colors));
    REQUIRE(bench.slider->SetValue(1.0));
    // 1이 위다: 선택자 top = 0.
    CHECK(bench.slider->SelectorBounds().min == Vec2(1, 0));
    REQUIRE(bench.slider->OnPaint(bench.list, 0));
    const Span<const PaintBox> boxes = bench.list.Boxes();
    REQUIRE(!boxes.IsEmpty());
    CHECK(boxes[0].gradientAxis == GradientAxis::Vertical);
    CHECK(boxes[0].color == colors[1] && boxes[0].endColor == colors[0]);
    // 아래 끝을 누르면 0이다.
    REQUIRE(bench.Pointer(PointerEventType::Down, {14, 199}).handled);
    CHECK(SliderNear(bench.slider->Value(), 0.0));
    (void)bench.Pointer(PointerEventType::Up, {14, 199});
}

TEST(ToolElements_ColorSliderRejectsInvalidSettings) {
    SystemAllocator allocator;
    SliderBench bench(allocator);
    REQUIRE(bench.Build(allocator, ColorSliderOrientation::Horizontal));
    const LinearColor one[] = {{1, 1, 1, 1}};
    CHECK(!bench.slider->SetGradient(one));
    CHECK(!bench.slider->SetSliderRange(1.0, 1.0));
    CHECK(!bench.slider->SetSpinRange(2.0, 1.0));
    CHECK(!bench.slider->SetDelta(-1.0));
    CHECK(!bench.slider->SetValue(platform::PlatformMath::QuietNaN<double>()));
    CHECK(bench.slider->Initialize(SliderFontSize, ColorSliderOrientation::Horizontal).Error() ==
          ErrorCode::AlreadyExists);
}

} // namespace rocks::ui
