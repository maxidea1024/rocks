#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <UiCore/ManualClock.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Controls/EditableText.h>
#include <UiFramework/Controls/EditableTextBox.h>
#include <UiFramework/Layout/AnchorCanvas.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

// 편집기 caret 시험이다(Docs/Design/UiToolkit 22.5절): 초점 동안 다음 깜박임 경계(상호작용 뒤
// 0.25 + 0.5k초)에 타이머가 있어 잠든 루프도 그때 깨고, 상호작용은 경계를 처음부터 센다. 빈 글자의
// 줄 높이는 글꼴 줄 높이(셰이퍼로 잰 값)라 글자가 있을 때와 같다.

namespace rocks::ui {

namespace {

// 줄 높이가 글꼴 크기의 1.5배인 셰이퍼다(코드 포인트마다 8 px 클러스터).
class CaretTestShaper final : public TextShaper {
public:
    explicit CaretTestShaper(Allocator& allocator) noexcept : allocator_(allocator) {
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

        return label.SetShapedText(view.source, clusters.View(), {}, size * CaretTestLineScale,
                                   false);
    }

    static constexpr float CaretTestLineScale = 1.5f;

private:
    Allocator& allocator_;
};

constexpr float CaretTestFontSize = 10.0f;
constexpr Vec2 CaretTestWindow{300, 60};
// 타이머 마감 비교 허용 오차(초)다(경계 여유 0.001초를 포함한다).
constexpr double CaretDeadlineTolerance = 0.0015;

bool Near(double value, double expected) noexcept {
    return value > expected - CaretDeadlineTolerance && value < expected + CaretDeadlineTolerance;
}

} // namespace

TEST(UiFramework_EditableTextCaretBlinkWakesAtEdgesAndEmptyLineUsesFontHeight) {
    SystemAllocator allocator;
    ManualClock clock;
    Application app(allocator);
    app.SetClock(clock.Function());
    auto shaper = SharedPtr<CaretTestShaper>::TryMake(allocator, allocator);
    auto canvas = SharedPtr<AnchorCanvas>::TryMake(allocator, allocator);
    REQUIRE(shaper && canvas);
    auto made = SharedPtr<EditableTextBox>::TryMake(allocator, allocator, shaper.Value(),
                                                    Platform{}, false);
    REQUIRE(made);
    EditableTextBox& box = *made.Value();
    REQUIRE(box.Initialize({}, CaretTestFontSize));
    REQUIRE(
        canvas.Value()->TryAddSlot(made.Value(), {.offset = {10, 10, 200, 24}, .alignment = {}}));
    app.SetRoot(canvas.Value());
    const auto frame = [&](double seconds) noexcept {
        clock.Advance(seconds);
        app.BeginFrame();
        (void)app.PrepareLayout(Geometry::Root(CaretTestWindow, {}), 1);
    };
    frame(0);
    EditableText& editor = box.Editor();
    // 빈 글자도 글꼴 줄 높이(15)다 — 글자가 있을 때와 같다.
    const float lineHeight = CaretTestFontSize * CaretTestShaper::CaretTestLineScale;
    CHECK(editor.Label().LineHeight() == lineHeight);
    // 초점이 없으면 깜박임 타이머가 없다.
    CHECK(app.SecondsUntilNextTimer() == NoTimerDeadline);
    // 초점을 받으면 다음 경계(0.25초)에 타이머가 있고, 매 프레임 다시 기록하지 않는다.
    REQUIRE(app.SetFocus(0, editor, FocusCause::Pointer));
    CHECK(Near(app.SecondsUntilNextTimer(), 0.251));
    CHECK(!editor.IsVolatile());
    // 경계를 넘긴 프레임에서 다음 경계는 반주기(0.5초) 뒤다.
    frame(0.251);
    CHECK(Near(app.SecondsUntilNextTimer(), 0.5));
    frame(0.2);
    CHECK(Near(app.SecondsUntilNextTimer(), 0.3));
    // 타자는 경계를 처음부터 센다(다시 0.25초).
    (void)app.RouteKey(0, input::InputEvent::Text('a'));
    CHECK(Near(app.SecondsUntilNextTimer(), 0.251));
    CHECK(editor.Label().LineHeight() == lineHeight);
    // 글자를 지워도 줄 높이는 그대로다.
    (void)app.RouteKey(0, input::InputEvent::KeyDown(input::Key::Backspace));
    CHECK(editor.GetText().IsEmpty() && editor.Label().LineHeight() == lineHeight);
    // 초점을 잃으면 타이머가 없다.
    REQUIRE(app.SetFocus(0, {}));
    CHECK(app.SecondsUntilNextTimer() == NoTimerDeadline);
    app.Shutdown();
}

} // namespace rocks::ui
