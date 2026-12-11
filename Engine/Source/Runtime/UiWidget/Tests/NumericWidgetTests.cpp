#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Controls/EditableText.h>
#include <UiFramework/Controls/EditableTextBox.h>
#include <UiFramework/Controls/NumericEntryBox.h>
#include <UiFramework/Controls/SpinBox.h>
#include <UiFramework/Controls/VectorInputBox.h>
#include <UiFramework/Text/TextShaper.h>
#include <UiWidget/Numeric/NumericEntryBoxWidget.generated.h>
#include <UiWidget/Numeric/SpinBoxWidget.generated.h>
#include <UiWidget/Numeric/VectorInputBoxWidget.generated.h>
#include <UiWidget/Core/WidgetTree.generated.h>

// 숫자 Widget 시험이다(Docs/Design/UiToolkit 24.8절): SpinBoxWidget 새 계약(범위 쌍·Delta·단위),
// NumericEntryBoxWidget 미정·확정·미정 글자 사건, VectorInputBoxWidget 성분 미정·성분 사건.

namespace rocks::ui {

namespace {

// 코드 포인트마다 8 px 폭 클러스터 하나다.
class NumericWidgetShaper final : public TextShaper {
public:
    explicit NumericWidgetShaper(Allocator& allocator) noexcept : allocator_(allocator) {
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

constexpr Vec2 NumericWidgetView{300, 24};

// 위젯 트리 하나와 셰이퍼다.
struct NumericWidgetBench {
    explicit NumericWidgetBench(Allocator& allocator) noexcept
        : types(allocator), registration(types, allocator),
          objects(allocator, types, {0x4e554d, 7}), access(objects.OwnerAccess()), scope(access),
          app(allocator) {
    }

    Result<void> Build(Allocator& allocator) noexcept {
        auto registered = RegisterWidgetTypes(registration);
        if (!registered) {
            return registered;
        }

        auto made = objects.NewObject<WidgetTree>(access, GeneratedType<WidgetTree>::Id());
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        treeHandle = made.Value().Handle();
        auto shaped = SharedPtr<NumericWidgetShaper>::TryMake(allocator, allocator);
        if (!shaped) {
            return Result<void>::Failure(shaped.Error());
        }

        auto tree = objects.ResolveForWrite<WidgetTree>(access, treeHandle);
        if (!tree) {
            return Result<void>::Failure(tree.Error());
        }

        tree.Value().Get().Value()->SetTextShaper(shaped.Value());
        return Result<void>::Success();
    }

    // 위젯을 만들어 돌려준다(쓰기 빌림은 바로 놓는다 — 시험은 핸들로 다시 빌린다).
    Result<ObjectHandle> Construct(TypeId type, StringView name) noexcept {
        auto tree = objects.ResolveForWrite<WidgetTree>(access, treeHandle);
        if (!tree) {
            return Result<ObjectHandle>::Failure(tree.Error());
        }

        auto created = tree.Value().Get().Value()->ConstructWidget(objects, type, name);
        if (!created) {
            return Result<ObjectHandle>::Failure(created.Error());
        }

        return Result<ObjectHandle>::Success(created.Value().Handle());
    }

    // 편집기에 초점을 주고 글자를 친 뒤 Enter다(초점 때 전체 선택이라 바꿔 친다).
    void TypeAndEnter(EditableText& editor, StringView text) noexcept {
        (void)app.SetFocus(0, SharedPtr<Element>{});
        (void)app.SetFocus(0, editor, FocusCause::Pointer);
        for (usize i = 0; i < text.ByteCount(); ++i) {
            (void)app.RouteKey(0, input::InputEvent::Text(static_cast<uint8>(text.Data()[i])));
        }

        (void)app.RouteKey(0, input::InputEvent::KeyDown(input::Key::Enter));
    }

    TypeRegistry types;
    ModuleRegistration registration;
    ObjectRegistry objects;
    ObjectAccessContext access;
    ObjectAccessScope scope;
    Application app;
    ObjectHandle treeHandle{};
};

} // namespace

TEST(UiWidget_SpinBoxWidgetAppliesRangesDeltaAndUnits) {
    SystemAllocator allocator;
    NumericWidgetBench bench(allocator);
    REQUIRE(bench.Build(allocator));
    auto handle = bench.Construct(GeneratedType<SpinBoxWidget>::Id(), "spin");
    REQUIRE(handle);
    auto borrowed = bench.objects.ResolveForWrite<SpinBoxWidget>(bench.access, handle.Value());
    REQUIRE(borrowed);
    SpinBoxWidget& widget = *borrowed.Value().Get().Value();
    // 값 범위 쌍(UMG bOverride_*): 값을 범위로 자른다.
    REQUIRE(widget.SetValueRange(0.0f, 10.0f));
    REQUIRE(widget.SetValue(20.0f));
    CHECK(widget.Value() == 10.0f);
    CHECK(!widget.SetValueRange(5.0f, 1.0f));
    CHECK(!widget.SetDelta(-1.0f));
    CHECK(!widget.SetSliderExponent(0.0f));
    // 모르는 단위 기호는 거부한다.
    CHECK(!widget.SetUnits("not-a-unit", {}, false));
    // 표시 단위가 저장 단위와 호환되지 않으면 거부한다(cm·kg — 24.4절).
    CHECK(!widget.SetUnits("cm", "kg", false));
    CHECK(!widget.SetUnits({}, "cm", false));
    REQUIRE(widget.SetUnits("cm", "m", false));
    REQUIRE(widget.SetUnits("cm", {}, false));
    REQUIRE(widget.SetDelta(0.5f));
    REQUIRE(widget.SetFractionalDigits(0, 2));
    auto live = widget.TakeElement(bench.objects);
    REQUIRE(live);
    auto& spin = StaticElementCast<SpinBox>(*live.Value());
    // 슬라이더 범위를 정하지 않으면 값 범위를 따른다(UE) — 최대 값이면 다 찬다.
    CHECK(spin.Value() == 10 && spin.FillFraction().Value() == 1.0f);
    REQUIRE(spin.SetValue(-5.0));
    CHECK(spin.Value() == 0 && spin.FillFraction().Value() == 0.0f);
    // 만든 뒤의 설정은 Element에 바로 간다. 범위를 풀면 그쪽이 없다.
    REQUIRE(widget.SetValueRange({}, 100.0f));
    REQUIRE(widget.SetValue(-3.0f));
    CHECK(spin.Value() == -3 && widget.Value() == -3.0f);
}

TEST(UiWidget_NumericEntryBoxWidgetCommitsValuesAndUndeterminedText) {
    SystemAllocator allocator;
    NumericWidgetBench bench(allocator);
    REQUIRE(bench.Build(allocator));
    auto handle = bench.Construct(GeneratedType<NumericEntryBoxWidget>::Id(), "entry");
    REQUIRE(handle);
    auto borrowed =
        bench.objects.ResolveForWrite<NumericEntryBoxWidget>(bench.access, handle.Value());
    REQUIRE(borrowed);
    NumericEntryBoxWidget& widget = *borrowed.Value().Get().Value();
    REQUIRE(widget.SetValue(Optional<float>{}));
    REQUIRE(widget.SetLabel(Text::FromValue("Speed")));
    CHECK(widget.SetUndeterminedText(Text()).Error() == ErrorCode::InvalidArgument);
    auto live = widget.TakeElement(bench.objects);
    REQUIRE(live);
    auto& entry = StaticElementCast<NumericEntryBox>(*live.Value());
    CHECK(!entry.Value());
    CHECK(entry.TextBox()->Editor().GetText() == NumericUndeterminedText.Source());
    bench.app.SetRoot(live.Value());
    REQUIRE(bench.app.PrepareLayout(Geometry::Root(NumericWidgetView, {}), 1));
    // 미정 글자 구독이 있으면 글자를 그대로 받는다.
    String received(allocator);
    auto subscription = widget.OnUndeterminedCommitted().TryAddLambda(
        [&received](const String& text, WidgetSpinCommitReason) noexcept {
            (void)received.TryAssign(text.View());
        });
    REQUIRE(subscription);
    bench.TypeAndEnter(entry.TextBox()->Editor(), "abc");
    CHECK(received.View() == "abc" && !widget.Value());
    // 구독이 없으면 칸이 읽어 값으로 확정하고, 확정 사건이 값을 싣는다.
    REQUIRE(widget.OnUndeterminedCommitted().Remove(subscription.Value()));
    float committed = 0;
    REQUIRE(widget.OnCommitted().TryAddLambda(
        [&committed](float value, WidgetSpinCommitReason) noexcept { committed = value; }));
    bench.TypeAndEnter(entry.TextBox()->Editor(), "2*4");
    CHECK(committed == 8.0f);
    REQUIRE(widget.Value());
    CHECK(widget.Value().Value() == 8.0f);
    bench.app.Shutdown();
}

TEST(UiWidget_VectorInputBoxWidgetReportsComponentCommits) {
    SystemAllocator allocator;
    NumericWidgetBench bench(allocator);
    REQUIRE(bench.Build(allocator));
    auto handle = bench.Construct(GeneratedType<VectorInputBoxWidget>::Id(), "vector");
    REQUIRE(handle);
    auto borrowed =
        bench.objects.ResolveForWrite<VectorInputBoxWidget>(bench.access, handle.Value());
    REQUIRE(borrowed);
    VectorInputBoxWidget& widget = *borrowed.Value().Get().Value();
    CHECK(!widget.SetComponentCount(5));
    REQUIRE(widget.SetComponent(0, 1.0f));
    REQUIRE(widget.SetComponent(1, Optional<float>{}));
    REQUIRE(widget.SetComponent(2, 3.0f));
    CHECK(!widget.SetComponent(3, 1.0f));
    widget.SetColorAxisLabels(true);
    auto live = widget.TakeElement(bench.objects);
    REQUIRE(live);
    auto& vector = StaticElementCast<VectorInputBox>(*live.Value());
    REQUIRE(vector.ComponentCount() == 3);
    CHECK(vector.Component(0).Value() == 1 && !vector.Component(1));
    CHECK(vector.Entry(1)->TextBox()->Editor().GetText() == VectorMultipleValuesText.Source());
    bench.app.SetRoot(live.Value());
    REQUIRE(bench.app.PrepareLayout(Geometry::Root(NumericWidgetView, {}), 1));
    int32 component = -1;
    float value = 0;
    REQUIRE(widget.OnComponentCommitted().TryAddLambda(
        [&](int32 index, float next, WidgetSpinCommitReason) noexcept {
            component = index;
            value = next;
        }));
    bench.TypeAndEnter(vector.Entry(1)->TextBox()->Editor(), "7");
    CHECK(component == 1 && value == 7.0f);
    REQUIRE(widget.Component(1));
    CHECK(widget.Component(1).Value() == 7.0f);
    bench.app.Shutdown();
}

} // namespace rocks::ui
