#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Controls/AxisColors.h>
#include <UiFramework/Controls/EditableText.h>
#include <UiFramework/Controls/EditableTextBox.h>
#include <UiFramework/Controls/VectorInputBox.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

// 벡터 입력 시험이다(Docs/Design/UiToolkit 24.7절 — UE SNumericVectorInputBox): 만들기 인자 검사,
// 같은 폭 칸과 표시 순서, 축 색, 미정 성분, 성분·벡터 사건, 비율 고정, 토글.

namespace rocks::ui {

namespace {

// 코드 포인트마다 8 px 폭 클러스터 하나다.
class VectorTestShaper final : public TextShaper {
    Allocator& allocator_;

public:
    explicit VectorTestShaper(Allocator& allocator) noexcept : allocator_(allocator) {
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
};

constexpr float VectorFontSize = 12.0f;
constexpr Vec2 VectorView{300, 24};

struct VectorBench {
    explicit VectorBench(Allocator& allocator) noexcept : app(allocator) {
    }

    Result<void> Build(Allocator& allocator, const VectorInputOptions& options) noexcept {
        auto made = SharedPtr<VectorTestShaper>::TryMake(allocator, allocator);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        shaper = made.Value();
        auto box = SharedPtr<VectorInputBox>::TryMake(allocator, allocator, shaper, Platform{});
        if (!box) {
            return Result<void>::Failure(box.Error());
        }

        vector = box.Value();
        auto ready = vector->Initialize(VectorFontSize, options);
        if (!ready) {
            return ready;
        }

        app.SetRoot(vector);
        return Layout();
    }

    Result<void> Layout() noexcept {
        return app.PrepareLayout(Geometry::Root(VectorView, {}), 1);
    }

    StringView BoxText(uint32 component) const noexcept {
        return vector->Entry(component)->TextBox()->Editor().GetText();
    }

    // 성분 칸 편집기에 초점을 주고 글자를 친 뒤 Enter다(초점 때 전체 선택이라 바꿔 친다).
    void TypeAndEnter(uint32 component, StringView text) noexcept {
        (void)app.SetFocus(0, SharedPtr<Element>{});
        (void)app.SetFocus(0, vector->Entry(component)->TextBox()->Editor(), FocusCause::Pointer);
        for (usize i = 0; i < text.ByteCount(); ++i) {
            (void)app.RouteKey(0, input::InputEvent::Text(static_cast<uint8>(text.Data()[i])));
        }

        (void)app.RouteKey(0, input::InputEvent::KeyDown(input::Key::Enter));
    }

    Application app;
    SharedPtr<VectorTestShaper> shaper;
    SharedPtr<VectorInputBox> vector;
};

float VectorFieldLeftOf(const Element& element) noexcept {
    return element.GetGeometry().render.Apply({}).x;
}

} // namespace

TEST(UiFramework_VectorInputBoxRejectsInvalidOptions) {
    SystemAllocator allocator;
    const VectorInputOptions tooFew{.componentCount = 1};
    const VectorInputOptions tooMany{.componentCount = 5};
    const VectorInputOptions repeated{.componentCount = 3, .swizzle = {0, 0, 1, 3}};
    const VectorInputOptions outside{.componentCount = 2, .swizzle = {0, 2, 1, 3}};
    const VectorInputOptions* const cases[] = {&tooFew, &tooMany, &repeated, &outside};
    for (const VectorInputOptions* options : cases) {
        auto box = SharedPtr<VectorInputBox>::TryMake(allocator, allocator, SharedPtr<TextShaper>{},
                                                      Platform{});
        REQUIRE(box);
        auto made = box.Value()->Initialize(VectorFontSize, *options);
        CHECK(!made && made.Error() == ErrorCode::InvalidArgument);
    }
}

TEST(UiFramework_VectorInputBoxLaysOutComponentsInSwizzleOrder) {
    SystemAllocator allocator;
    VectorBench bench(allocator);
    REQUIRE(bench.Build(allocator,
                        {.componentCount = 3, .colorAxisLabels = true, .swizzle = {2, 0, 1, 3}}));
    REQUIRE(bench.vector->ComponentCount() == 3);
    CHECK(!bench.vector->Entry(3));
    // 같은 폭 칸(300 / 3)을 표시 순서로 둔다: Z, X, Y.
    CHECK(VectorFieldLeftOf(*bench.vector->Entry(2)) == 0);
    CHECK(VectorFieldLeftOf(*bench.vector->Entry(0)) == 100);
    CHECK(VectorFieldLeftOf(*bench.vector->Entry(1)) == 200);
    CHECK(bench.vector->Entry(0)->GetGeometry().size == Vec2(100, VectorView.y));
    // 축 색 기본값(UE AxisDisplayInfo)이다.
    CHECK(bench.vector->ComponentColor(0) == AxisColorX);
    CHECK(bench.vector->ComponentColor(1) == AxisColorY);
    CHECK(bench.vector->ComponentColor(2) == AxisColorZ);
    CHECK(bench.vector->ComponentColor(3) == AxisColorW);
    // 미정 성분은 "Multiple Values"다.
    CHECK(!bench.vector->IsDetermined());
    CHECK(bench.BoxText(0) == VectorMultipleValuesText.Source());
    const double values[] = {1, 2, 3};
    REQUIRE(bench.vector->SetVector(values));
    CHECK(bench.vector->IsDetermined());
    CHECK(bench.BoxText(1) == "2.0");
    const double wrongCount[] = {1, 2};
    CHECK(!bench.vector->SetVector(wrongCount));
    CHECK(!bench.vector->SetComponent(3, 1.0));
    REQUIRE(bench.vector->SetComponent(1, {}));
    CHECK(!bench.vector->IsDetermined() && bench.BoxText(1) == VectorMultipleValuesText.Source());
    bench.app.Shutdown();
}

TEST(UiFramework_VectorInputBoxReportsComponentAndVectorCommits) {
    SystemAllocator allocator;
    VectorBench bench(allocator);
    REQUIRE(bench.Build(allocator, {.componentCount = 3}));
    uint32 lastComponent = MaxVectorComponents;
    double lastValue = 0;
    int vectorCommits = 0;
    double committed[MaxVectorComponents] = {};
    bench.vector->SetOnComponentCommitted(
        Delegate<void(uint32, double, SpinCommitReason)>::CreateLambda(
            [&](uint32 component, double value, SpinCommitReason) noexcept {
                lastComponent = component;
                lastValue = value;
            }));
    bench.vector->SetOnVectorCommitted(
        Delegate<void(Span<const double>, SpinCommitReason)>::CreateLambda(
            [&](Span<const double> values, SpinCommitReason) noexcept {
                ++vectorCommits;
                for (usize i = 0; i < values.Size(); ++i) {
                    committed[i] = values[i];
                }
            }));
    // 미정 성분이 있으면 벡터 사건은 없다.
    REQUIRE(bench.vector->SetComponent(0, 1.0));
    REQUIRE(bench.vector->SetComponent(1, 2.0));
    bench.TypeAndEnter(0, "5");
    CHECK(lastComponent == 0 && lastValue == 5);
    // 초점을 잃을 때도 확정한다(UE OnUserMovedFocus) — 아직 미정 성분이 있어 벡터 사건은 없다.
    (void)bench.app.SetFocus(0, SharedPtr<Element>{});
    CHECK(vectorCommits == 0);
    // 모든 성분이 정해지면 성분 사건 뒤 벡터 사건이다.
    REQUIRE(bench.vector->SetComponent(2, 3.0));
    bench.TypeAndEnter(2, "1+6");
    CHECK(lastComponent == 2 && lastValue == 7);
    CHECK(vectorCommits == 1);
    CHECK(committed[0] == 5 && committed[1] == 2 && committed[2] == 7);
    bench.app.Shutdown();
}

TEST(UiFramework_VectorInputBoxConstrainAdjustsTheOtherComponents) {
    SystemAllocator allocator;
    VectorBench bench(allocator);
    REQUIRE(bench.Build(allocator, {.componentCount = 3}));
    // 비율 고정: 바뀐 성분의 배율을 다른 성분에 곱한다(UE 비율 고정 스케일).
    int constrains = 0;
    bench.vector->SetConstrain(VectorInputBox::ConstrainVector::CreateLambda(
        [&](uint32 component, Span<const double> previous, Span<double> next) noexcept {
            ++constrains;
            if (previous[component] == 0) {
                return;
            }

            const double ratio = next[component] / previous[component];
            for (usize i = 0; i < next.Size(); ++i) {
                if (i != component) {
                    next[i] = previous[i] * ratio;
                }
            }
        }));
    // 미정이면 부르지 않는다.
    REQUIRE(bench.vector->SetComponent(0, 1.0));
    REQUIRE(bench.vector->SetComponent(1, 2.0));
    bench.TypeAndEnter(0, "2");
    CHECK(constrains == 0);
    CHECK(!bench.vector->Component(2));
    // 정해지면 다른 칸을 상자가 바로 맞춘다.
    const double values[] = {1, 2, 4};
    REQUIRE(bench.vector->SetVector(values));
    double reported[MaxVectorComponents] = {};
    bench.vector->SetOnVectorCommitted(
        Delegate<void(Span<const double>, SpinCommitReason)>::CreateLambda(
            [&](Span<const double> next, SpinCommitReason) noexcept {
                for (usize i = 0; i < next.Size(); ++i) {
                    reported[i] = next[i];
                }
            }));
    bench.TypeAndEnter(0, "3");
    CHECK(constrains > 0);
    CHECK(bench.vector->Component(0).Value() == 3);
    CHECK(bench.vector->Component(1).Value() == 6);
    CHECK(bench.vector->Component(2).Value() == 12);
    CHECK(reported[0] == 3 && reported[1] == 6 && reported[2] == 12);
    CHECK(bench.BoxText(2) == "12.0");
    // 칸 범위로 자른 값을 알린다.
    REQUIRE(bench.vector->SetValueRange(2, {}, 20.0));
    bench.TypeAndEnter(0, "6");
    CHECK(bench.vector->Component(1).Value() == 12);
    CHECK(bench.vector->Component(2).Value() == 20);
    CHECK(reported[2] == 20);
    bench.app.Shutdown();
}

TEST(UiFramework_VectorInputBoxTogglesComponents) {
    SystemAllocator allocator;
    VectorBench bench(allocator);
    REQUIRE(bench.Build(allocator, {.componentCount = 2, .displayToggle = true}));
    REQUIRE(bench.vector->Entry(0)->Toggle() && bench.vector->Entry(1)->Toggle());
    CHECK(bench.vector->IsComponentToggleChecked(1));
    REQUIRE(bench.vector->SetComponentToggle(1, false));
    CHECK(!bench.vector->IsComponentToggleChecked(1));
    CHECK(!bench.vector->Entry(1)->TextBox()->IsEnabled());
    CHECK(bench.vector->Entry(0)->TextBox()->IsEnabled());
    // 토글 없는 상자는 Unsupported다.
    VectorBench plain(allocator);
    REQUIRE(plain.Build(allocator, {.componentCount = 2}));
    auto toggled = plain.vector->SetComponentToggle(0, false);
    CHECK(!toggled && toggled.Error() == ErrorCode::Unsupported);
    plain.app.Shutdown();
    bench.app.Shutdown();
}

TEST(UiFramework_VectorInputBoxComponentsDragWithoutTheEntrySliderRange) {
    SystemAllocator allocator;
    VectorBench bench(allocator);
    REQUIRE(bench.Build(allocator, {.componentCount = 3, .allowSpin = true}));
    REQUIRE(bench.vector->SetComponent(0, 200.0));
    REQUIRE(bench.Layout());
    SpinBox* spin = bench.vector->Entry(0)->Spin();
    REQUIRE(spin);
    // 숫자 입력 칸 기본 슬라이더 범위(0–100)를 비운다 — 채움 막대 없음(범위 없는 끌기, UE).
    CHECK(!spin->FillFraction());
    // Delta 1·선형 감도 1(UE 기본): 문턱 뒤 12 px이면 12 / 1 × 1 × 1 = +12, 100으로 자르지 않는다.
    const Vec2 size = spin->GetGeometry().size;
    const Vec2 at = spin->GetGeometry().render.Apply({size.x * 0.5f, size.y * 0.5f});
    REQUIRE(bench.app.RoutePointer(
        {.type = PointerEventType::Down, .position = at, .source = PointerSource::Mouse}));
    REQUIRE(bench.app.RoutePointer({.type = PointerEventType::Move,
                                    .position = at + Vec2{6, 0},
                                    .source = PointerSource::Mouse}));
    REQUIRE(bench.app.RoutePointer({.type = PointerEventType::Move,
                                    .position = at + Vec2{18, 0},
                                    .source = PointerSource::Mouse}));
    CHECK(spin->Value() == 212);
    REQUIRE(bench.app.RoutePointer({.type = PointerEventType::Up,
                                    .position = at + Vec2{18, 0},
                                    .source = PointerSource::Mouse}));
    CHECK(bench.vector->Component(0).Value() == 212);
    bench.app.Shutdown();
}

} // namespace rocks::ui
