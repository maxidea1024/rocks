#include "CurveViewTestBench.h"

#include <ToolElements/Colors/ColorPicker.h>
#include <ToolElements/Colors/ColorPickerButton.h>
#include <ToolElements/Curves/CurvePreview.h>
#include <ToolElements/Curves/GradientEditor.h>
#include <ToolElements/Distributions/DistributionCustomContent.h>
#include <ToolElements/Distributions/DistributionValueBox.h>
#include <ToolElements/Distributions/DistributionValueSource.h>
#include <UiFramework/Controls/ComboButton.h>
#include <UiFramework/Controls/EditableText.h>
#include <UiFramework/Controls/EditableTextBox.h>
#include <UiFramework/Controls/NumericEntryBox.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Menus/MenuRow.h>

// 분포 값 칸 시험이다(Docs/Design/UiToolkit 53.12.7절): 방식마다의 칸, 방식을 바꿀 때의 값,
// 실패하면 되돌리기, 끌기·치기·색 고르기 창의 편집 묶음, 밖에서 바뀐 값, 도메인 방식.

namespace rocks::ui {

namespace distribution_value_box_tests_file {

using namespace curve_test_support;

constexpr Vec2 DistributionView{500, 140};

constexpr DistributionMode Of(DistributionForm form,
                              DistributionLayout layout = DistributionLayout::Uniform) noexcept {
    return {.form = form, .layout = layout};
}

constexpr DistributionMode ConstantOne = Of(DistributionForm::Constant);
constexpr DistributionMode ConstantEach =
    Of(DistributionForm::Constant, DistributionLayout::PerChannel);
constexpr DistributionMode ConstantColor =
    Of(DistributionForm::Constant, DistributionLayout::Color);
constexpr DistributionMode RangeOne = Of(DistributionForm::Range);
constexpr DistributionMode RangeEach = Of(DistributionForm::Range, DistributionLayout::PerChannel);
constexpr DistributionMode RangeColor = Of(DistributionForm::Range, DistributionLayout::Color);
constexpr DistributionMode CurveOne = Of(DistributionForm::Curve);
constexpr DistributionMode CurveEach = Of(DistributionForm::Curve, DistributionLayout::PerChannel);
constexpr DistributionMode CurveColor = Of(DistributionForm::Curve, DistributionLayout::Color);
constexpr DistributionMode Domain{.form = DistributionForm::Custom, .custom = 7};
constexpr DistributionMode AllModes[] = {ConstantOne, ConstantEach, ConstantColor, RangeOne,
                                         RangeEach,   RangeColor,   CurveOne,      CurveEach,
                                         CurveColor,  Domain};

class RefusingSource final : public DistributionValueSource {
public:
    using DistributionValueSource::DistributionValueSource;

    Result<void> SetValues(DistributionEnd end, Span<const double> values,
                           EditChange change) noexcept override {
        ++(change == EditChange::Interactive ? interactive : final);
        // 앞의 끝은 쓰고 뒤의 끝에서 실패한다.
        return refuseMaximum && end == DistributionEnd::Maximum
                   ? Result<void>::Failure(ErrorCode::Unsupported)
                   : DistributionValueSource::SetValues(end, values, change);
    }

    bool refuseMaximum = false;
    int32 interactive = 0;
    int32 final = 0;
};

struct TestContent final : DistributionCustomContent {
    explicit TestContent(Allocator& allocator) noexcept : allocator_(allocator) {
    }

    Text Name(uint32 custom) const noexcept override {
        CHECK(custom == 7);
        return Text::FromValue("Attribute");
    }

    Text Description(uint32) const noexcept override {
        return Text();
    }

    VectorImageKey Icon(uint32) const noexcept override {
        return {};
    }

    Result<SharedPtr<Element>> MakeContent(uint32) noexcept override {
        auto made = SharedPtr<Frame>::TryMake(allocator_, allocator_);
        if (!made) {
            return Result<SharedPtr<Element>>::Failure(made.Error());
        }

        ++made_;
        return Result<SharedPtr<Element>>::Success(SharedPtr<Element>(made.Value()));
    }

    Allocator& allocator_;
    int32 made_ = 0;
};

struct BoxBench {
    explicit BoxBench(usize channelCount = 4) noexcept
        : source(allocator, value, {channels, channelCount}, AllModes) {
    }

    SystemAllocator allocator;
    Application app{allocator};
    EditLog log;
    TestContent content{allocator};
    DistributionChannel channels[4] = {{Text::FromValue("R"), {1, 0, 0, 1}},
                                       {Text::FromValue("G"), {0, 1, 0, 1}},
                                       {Text::FromValue("B"), {0, 0, 1, 1}},
                                       {Text::FromValue("A"), {1, 1, 1, 1}}};
    DistributionValue value{allocator};
    RefusingSource source;
    SharedPtr<DistributionValueBox> box;
    Vec2 view = DistributionView;

    bool Make(const DistributionMode& mode = {}) noexcept {
        auto shaper = SharedPtr<RichTestShaper>::TryMake(allocator, allocator);
        auto host = SharedPtr<Overlay>::TryMake(allocator, allocator);
        if (!shaper || !host) {
            return false;
        }

        auto made = SharedPtr<DistributionValueBox>::TryMake(allocator, allocator, shaper.Value(),
                                                             Platform{});
        value.mode = mode;
        if (!made ||
            !made.Value()->Initialize({.fontSize = 8, .listener = &log, .custom = &content}) ||
            !host.Value()->TryAddChild(made.Value()) || !made.Value()->SetSource(&source)) {
            return false;
        }

        box = made.Value();
        app.SetRoot(host.Value());
        return Paint();
    }

    bool Paint() noexcept {
        return static_cast<bool>(app.UpdatePaintCache(Geometry::Root(view, {}), 1));
    }

    bool Send(PointerEventType type, Vec2 at, Vec2 delta = {}) noexcept {
        PointerEvent event{type, at};
        event.delta = delta;
        event.button = input::MouseButton::Left;
        event.clickCount = 1;
        return static_cast<bool>(app.RoutePointer(event)) && Paint();
    }

    static Vec2 CenterOf(const Element& element) noexcept {
        const Geometry& geometry = element.GetGeometry();
        return geometry.render.Apply(geometry.size * 0.5f);
    }

    bool Click(const Element& element) noexcept {
        const Vec2 at = CenterOf(element);
        return Send(PointerEventType::Down, at) && Send(PointerEventType::Up, at);
    }

    bool Tap(input::Key key) noexcept {
        return static_cast<bool>(app.RouteKey(0, input::InputEvent::KeyDown(key))) &&
               static_cast<bool>(app.RouteKey(0, input::InputEvent::KeyUp(key))) && Paint();
    }

    bool Type(EditableText& text, StringView value) noexcept {
        if (!app.SetFocus(0, text, FocusCause::Pointer)) {
            return false;
        }

        text.SelectAllText();
        for (usize i = 0; i < value.ByteCount(); ++i) {
            if (!app.RouteKey(0, input::InputEvent::Text(static_cast<uint8>(value.Data()[i])))) {
                return false;
            }
        }

        return Tap(input::Key::Enter);
    }

    void SetRange(uint32 channel, double low, double high) noexcept {
        value.constants[0][channel] = low;
        value.constants[1][channel] = high;
    }
};

TEST(ToolElements_DistributionBoxShowsFieldsOfEveryMode) {
    BoxBench bench;
    REQUIRE(bench.Make());
    DistributionValueBox& box = *bench.box;
    for (const DistributionMode& mode : AllModes) {
        REQUIRE(box.SelectMode(mode));
        REQUIRE(bench.Paint());
        CHECK(bench.source.Mode() == mode);
        const bool each = mode.layout == DistributionLayout::PerChannel;
        const bool color = mode.layout == DistributionLayout::Color;
        const bool numeric =
            mode.form == DistributionForm::Constant || mode.form == DistributionForm::Range;
        const bool range = mode.form == DistributionForm::Range;
        const bool curve = mode.form == DistributionForm::Curve;
        CHECK((box.ValueField(0, DistributionEnd::Minimum) != nullptr) == (numeric && !color));
        CHECK((box.ValueField(3, DistributionEnd::Minimum) != nullptr) == (numeric && each));
        CHECK((box.ValueField(0, DistributionEnd::Maximum) != nullptr) == (range && !color));
        CHECK((box.ColorField(DistributionEnd::Minimum) != nullptr) == (numeric && color));
        CHECK((box.ColorField(DistributionEnd::Maximum) != nullptr) == (range && color));
        CHECK((box.Preview(0) != nullptr) == (curve && !color));
        CHECK((box.Preview(3) != nullptr) == (curve && each));
        CHECK((box.Gradient() != nullptr) == (curve && color));
    }

    CHECK(bench.content.made_ == 1);
    CHECK(bench.log.kept == 9 && bench.log.dropped == 0 && !bench.log.open);
    // 같은 방식을 고르면 편집이 아니다.
    REQUIRE(box.SelectMode(Domain));
    CHECK(bench.log.kept == 9);
}

TEST(ToolElements_DistributionBoxMovesValuesBetweenModes) {
    BoxBench bench;
    bench.value.constants[0][0] = 2;
    REQUIRE(bench.Make());
    DistributionValueBox& box = *bench.box;
    // 상수 → 범위는 두 끝이 같다.
    REQUIRE(box.SelectMode(RangeOne));
    CHECK(bench.value.constants[0][0] == 2 && bench.value.constants[1][0] == 2);

    // 하나로 → 채널마다는 모두 같은 값이다.
    bench.SetRange(0, 1, 5);
    REQUIRE(box.SelectMode(RangeEach));
    CHECK(bench.value.constants[0][3] == 1 && bench.value.constants[1][3] == 5);

    // 범위 → 곡선은 0과 1의 키 둘이다.
    bench.SetRange(1, -1, 3);
    REQUIRE(box.SelectMode(CurveEach));
    const Span<const TangentCurveKey> keys = bench.value.curves[1].Keys();
    REQUIRE(keys.Size() == 2);
    CHECK(keys[0].time == 0.0f && keys[0].value == -1.0f);
    CHECK(keys[1].time == 1.0f && keys[1].value == 3.0f);
    CHECK(keys[0].interp == CurveInterp::Linear);

    // 곡선 → 범위는 첫 키와 마지막 키, 곡선 → 상수는 첫 키다.
    REQUIRE(box.SelectMode(RangeEach));
    CHECK(bench.value.constants[0][1] == -1 && bench.value.constants[1][1] == 3);
    REQUIRE(box.SelectMode(CurveEach) && box.SelectMode(ConstantEach));
    CHECK(bench.value.constants[0][0] == 1 && bench.value.constants[0][1] == -1);

    // 상수 → 곡선은 키 하나다. 앞 곡선의 키는 남지 않는다.
    REQUIRE(box.SelectMode(CurveOne));
    REQUIRE(bench.value.curves[0].Keys().Size() == 1);
    CHECK(bench.value.curves[0].Keys()[0].value == 1.0f);

    // 불투명도가 없던 값이 색이 되면 불투명하다.
    REQUIRE(box.SelectMode(CurveColor));
    REQUIRE(bench.value.curves[3].Keys().Size() == 1);
    CHECK(bench.value.curves[2].Keys()[0].value == 1.0f);
    CHECK(bench.value.curves[3].Keys()[0].value == 1.0f);

    // 도메인 방식에서 나오면 0에서 시작한다.
    REQUIRE(box.SelectMode(Domain) && box.SelectMode(ConstantColor));
    CHECK(bench.value.constants[0][0] == 0 && bench.value.constants[0][3] == 1);
}

TEST(ToolElements_DistributionBoxRestoresModeOnFailure) {
    BoxBench bench;
    bench.value.constants[0][0] = 4;
    REQUIRE(bench.Make());
    bench.source.refuseMaximum = true;
    auto refused = bench.box->SelectMode(RangeOne);
    CHECK(!refused && refused.Error() == ErrorCode::Unsupported);
    CHECK(bench.source.Mode() == ConstantOne && bench.value.constants[0][0] == 4);
    CHECK(bench.log.dropped == 1 && bench.log.kept == 0 && !bench.log.open);
    REQUIRE(bench.box->ValueField(0, DistributionEnd::Minimum) != nullptr);

    // 목록에 없는 방식과 읽기 전용은 묶음을 열지 않는다.
    auto unknown = bench.box->SelectMode({.form = DistributionForm::Custom, .custom = 9});
    CHECK(!unknown && unknown.Error() == ErrorCode::Unsupported);
    bench.source.refuseMaximum = false;
    bench.source.SetReadOnly(true);
    bench.box->Refresh();
    CHECK(!bench.box->ModeButton()->IsEnabled());
    CHECK(!bench.box->ValueField(0, DistributionEnd::Minimum)->IsEnabled());
    auto locked = bench.box->SelectMode(RangeOne);
    CHECK(!locked && locked.Error() == ErrorCode::Unsupported);
    CHECK(bench.log.begun == 1);
}

TEST(ToolElements_DistributionBoxTypesValues) {
    BoxBench bench;
    REQUIRE(bench.Make(RangeEach));
    REQUIRE(bench.box->ValueField(2, DistributionEnd::Maximum) != nullptr);
    SpinBox* spin = bench.box->ValueField(2, DistributionEnd::Maximum)->Spin();
    REQUIRE(spin != nullptr);
    // 누르고 놓으면 글자를 친다.
    REQUIRE(bench.Click(*spin));
    REQUIRE(bench.Type(*spin->Editor(), "7.5"));
    CHECK(bench.value.constants[1][2] == 7.5);
    CHECK(bench.value.constants[1][0] == 0 && bench.value.constants[0][2] == 0);
    CHECK(bench.log.kept == 1 && !bench.log.open);
    // 같은 값을 확정하면 편집이 아니다.
    REQUIRE(bench.Click(*spin));
    REQUIRE(bench.Type(*spin->Editor(), "7.5"));
    CHECK(bench.log.begun == 1);
}

TEST(ToolElements_DistributionBoxDragsValuesInOneEdit) {
    BoxBench bench;
    REQUIRE(bench.Make(ConstantEach));
    SpinBox* spin = bench.box->ValueField(1, DistributionEnd::Minimum)->Spin();
    REQUIRE(spin != nullptr);
    const Vec2 at = BoxBench::CenterOf(*spin);
    REQUIRE(bench.Send(PointerEventType::Down, at));
    REQUIRE(bench.Send(PointerEventType::Move, at + Vec2{20, 0}, {20, 0}));
    REQUIRE(bench.Send(PointerEventType::Move, at + Vec2{40, 0}, {20, 0}));
    CHECK(bench.box->IsEditing() && bench.log.open && bench.log.begun == 1);
    CHECK(bench.value.constants[0][1] > 0 && bench.value.constants[0][0] == 0);
    CHECK(bench.source.interactive > 0 && bench.source.final == 0);
    // 고치는 동안 밖에서 바뀐 방식은 끝난 뒤에 보인다.
    bench.value.constants[0][0] = 3;
    bench.box->Refresh();
    CHECK(bench.box->IsEditing());
    REQUIRE(bench.Send(PointerEventType::Up, at + Vec2{40, 0}));
    CHECK(!bench.box->IsEditing() && bench.log.kept == 1 && !bench.log.open);
    CHECK(bench.source.final == 1);
    REQUIRE(bench.box->ValueField(0, DistributionEnd::Minimum)->Value());
    CHECK(*bench.box->ValueField(0, DistributionEnd::Minimum)->Value() == 3);

    // 처음 값으로 돌아오면 묶음을 버린다.
    const double kept = bench.value.constants[0][1];
    REQUIRE(bench.Send(PointerEventType::Down, at));
    REQUIRE(bench.Send(PointerEventType::Move, at + Vec2{20, 0}, {20, 0}));
    REQUIRE(bench.Send(PointerEventType::Move, at + Vec2{40, 0}, {20, 0}));
    REQUIRE(bench.log.open);
    spin->OnPointerCaptureLost(PointerSource::Mouse, 0, 0);
    CHECK(!bench.box->IsEditing() && bench.log.dropped == 1 && !bench.log.open);
    CHECK(bench.value.constants[0][1] == kept);
    bench.app.Shutdown();
}

TEST(ToolElements_DistributionBoxPicksColorInOneEdit) {
    BoxBench bench;
    REQUIRE(bench.Make(RangeColor));
    ColorPickerButton* button = bench.box->ColorField(DistributionEnd::Maximum);
    REQUIRE(button != nullptr);
    REQUIRE(button->Open());
    REQUIRE(bench.Paint());
    REQUIRE(button->Picker() != nullptr);
    REQUIRE(bench.Type(button->Picker()->HexBox()->Editor(), "00FF00FF") &&
            bench.Type(button->Picker()->HexBox()->Editor(), "FF0000FF"));
    CHECK(bench.box->IsEditing() && bench.log.begun == 1);
    CHECK(bench.value.constants[1][0] == 1 && bench.value.constants[0][0] == 0);
    button->Picker()->Cancel();
    REQUIRE(bench.Paint());
    CHECK(bench.value.constants[1][0] == 0 && bench.log.dropped == 1 && !bench.log.open);

    REQUIRE(button->Open());
    REQUIRE(bench.Paint());
    REQUIRE(bench.Type(button->Picker()->HexBox()->Editor(), "FF0000FF"));
    button->Picker()->Ok();
    REQUIRE(bench.Paint());
    CHECK(bench.value.constants[1][0] == 1 && bench.value.constants[1][3] == 1);
    CHECK(bench.log.kept == 1 && !bench.box->IsEditing());

    // 바꾸지 않고 확인하면 편집이 아니다.
    REQUIRE(button->Open());
    REQUIRE(bench.Paint());
    button->Picker()->Ok();
    REQUIRE(bench.Paint());
    CHECK(bench.log.begun == 2);
    bench.app.Shutdown();
}

TEST(ToolElements_DistributionBoxFollowsOutsideChanges) {
    BoxBench bench;
    REQUIRE(bench.Make(ConstantOne));
    bench.value.constants[0][0] = 6;
    bench.box->Refresh();
    CHECK(*bench.box->ValueField(0, DistributionEnd::Minimum)->Value() == 6);

    // 되돌리기가 방식까지 바꾼다. 치던 글자는 새 방식의 값이 되지 않는다.
    SpinBox* spin = bench.box->ValueField(0, DistributionEnd::Minimum)->Spin();
    REQUIRE(bench.Click(*spin));
    REQUIRE(bench.app.RouteKey(0, input::InputEvent::Text('9')));
    bench.value.mode = CurveEach;
    REQUIRE(bench.source.Curve(1).AddKey(0, 1, {}).IsOk());
    REQUIRE(bench.source.Curve(1).AddKey(2, 3, {}).IsOk());
    bench.box->Refresh();
    REQUIRE(bench.Paint());
    CHECK(bench.value.constants[0][0] == 6 && bench.log.begun == 0);
    REQUIRE(bench.box->Preview(1) != nullptr);
    CHECK(bench.box->Preview(1)->KeyCount() == 2);
    CHECK(bench.box->Preview(1)->Points().Size() >= 2);
    CHECK(bench.box->Preview(0)->KeyCount() == 0);
    REQUIRE(bench.source.Curve(1).AddKey(1, 9, {}).IsOk());
    bench.box->Refresh();
    REQUIRE(bench.Paint());
    CHECK(bench.box->Preview(1)->KeyCount() == 3);
    bench.app.Shutdown();
}

TEST(ToolElements_DistributionBoxGradientShowsLaterKeys) {
    BoxBench bench;
    REQUIRE(bench.Make(Of(DistributionForm::Curve, DistributionLayout::Color)));
    REQUIRE(bench.box->Gradient() != nullptr);
    CHECK(bench.box->Gradient()->TimeRange().max == 1);
    // 만든 뒤 밖에서 더한 키도 보이게 넓힌다.
    REQUIRE(bench.source.Curve(0).AddKey(2, 1, {}).IsOk());
    bench.box->Refresh();
    REQUIRE(bench.box->Gradient() != nullptr);
    CHECK(bench.box->Gradient()->TimeRange().max == 2);
    bench.app.Shutdown();
}

TEST(ToolElements_DistributionBoxAsksToEditCurves) {
    BoxBench bench;
    REQUIRE(bench.Make(CurveEach));
    REQUIRE(bench.box->Preview(2) != nullptr);
    Element* button = bench.box->Preview(2)->Parent();
    REQUIRE(button != nullptr);
    CHECK(!button->IsEnabled());
    uint32 asked = 99;
    bench.box->SetOnEditCurve(Delegate<void(uint32)>::CreateLambda(
        [&asked](uint32 channel) noexcept { asked = channel; }));
    CHECK(button->IsEnabled());
    REQUIRE(bench.Click(*button));
    CHECK(asked == 2 && bench.log.begun == 0);

    // 그라데이션은 키가 있는 데까지 보인다.
    REQUIRE(bench.source.Curve(0).AddKey(-1, 0, {}).IsOk());
    REQUIRE(bench.source.Curve(0).AddKey(3, 1, {}).IsOk());
    REQUIRE(bench.box->SelectMode(CurveColor));
    REQUIRE(bench.box->Gradient() != nullptr);
    CHECK(bench.box->Gradient()->TimeRange() == Interval<double>(-1, 3));
    // 저장 모양이 같아 키를 다시 쓰지 않는다.
    CHECK(bench.value.curves[0].Keys().Size() == 2);
    bench.app.Shutdown();
}

void CollectRows(Element& element, Array<MenuRow*>& rows) noexcept {
    if (auto* row = ElementCast<MenuRow>(&element)) {
        CHECK(rows.TryPushBack(row));
        return;
    }

    for (usize i = 0; i < element.ChildCount(); ++i) {
        CollectRows(*element.ChildAt(i), rows);
    }
}

TEST(ToolElements_DistributionBoxPicksModeInMenu) {
    BoxBench bench(1);
    // 열 줄이 잘리지 않고 다 보이는 높이다.
    bench.view.y = 1000;
    REQUIRE(bench.Make(ConstantOne));
    REQUIRE(bench.box->ModeButton()->Open());
    REQUIRE(bench.Paint());
    REQUIRE(bench.box->ModeButton()->MenuContent() != nullptr);
    Array<MenuRow*> rows(bench.allocator);
    CollectRows(*bench.box->ModeButton()->MenuContent(), rows);
    REQUIRE(rows.Size() == 10);
    // 채널이 하나면 "Uniform"을 붙이지 않는다.
    CHECK(rows[0]->LabelText() == "Constant" && rows[3]->LabelText() == "Range");
    CHECK(rows[9]->LabelText() == "Attribute");
    CHECK(rows[0]->IsChecked() && !rows[3]->IsChecked());
    CHECK(rows[3]->CheckKind() == MenuCheckKind::Radio);
    CHECK(rows[3]->Icon() != VectorImageKey{} && rows[9]->Icon() != VectorImageKey{});
    REQUIRE(bench.Click(*rows[3]));
    CHECK(bench.source.Mode() == RangeOne);
    CHECK(bench.box->ModeButton()->MenuContent() == nullptr);
    bench.app.Shutdown();
}

TEST(ToolElements_DistributionBoxChecksArguments) {
    BoxBench bench;
    auto shaper = SharedPtr<RichTestShaper>::TryMake(bench.allocator, bench.allocator);
    REQUIRE(shaper);
    DistributionValueBox box(bench.allocator, shaper.Value(), Platform{});
    auto early = box.SetSource(&bench.source);
    CHECK(!early && early.Error() == ErrorCode::NotReady);
    auto reversed = box.Initialize({.minimum = 2.0, .maximum = 1.0});
    CHECK(!reversed && reversed.Error() == ErrorCode::InvalidArgument);
    REQUIRE(box.Initialize({}));
    auto again = box.Initialize({});
    CHECK(!again && again.Error() == ErrorCode::AlreadyExists);
    auto none = box.SelectMode(RangeOne);
    CHECK(!none && none.Error() == ErrorCode::NotReady);

    // 색은 채널 셋이 있어야 한다. 실패하면 빈 상자다.
    BoxBench narrow(2);
    narrow.value.mode = ConstantColor;
    auto color = box.SetSource(&narrow.source);
    CHECK(!color && color.Error() == ErrorCode::InvalidArgument);
    CHECK(box.ColorField(DistributionEnd::Minimum) == nullptr);
    // 도메인 방식은 내용을 주는 곳이 있어야 한다.
    bench.value.mode = Domain;
    auto domain = box.SetSource(&bench.source);
    CHECK(!domain && domain.Error() == ErrorCode::Unsupported);
    bench.value.mode = ConstantOne;
    REQUIRE(box.SetSource(&bench.source));
    CHECK(box.ValueField(0, DistributionEnd::Minimum) != nullptr);
    REQUIRE(box.SetSource(nullptr));
    CHECK(box.ValueField(0, DistributionEnd::Minimum) == nullptr);
}

} // namespace distribution_value_box_tests_file

} // namespace rocks::ui
