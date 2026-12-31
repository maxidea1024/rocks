#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/Graph/Live/AnimationGraphPlaybackSlider.h"
#include "AnimationBlendGridTestBench.h"
#include "AnimationEditsTestSupport.h"

#include <Core/Math/MathUtility.h>
#include <Core/Text/String.h>
#include <TestSupport/Test.h>
#include <UiCore/ManualClock.h>
#include <UiFramework/Controls/Slider.h>
#include <UiFramework/Text/TextShaper.h>

// 노드 안의 재생 위치 막대다(Docs/Design/AnimationGraph 26.4절): 손잡이가 따르는 자료, 끌기와 키,
// 꺼지는 때, 툴팁.
namespace animation_graph_playback_slider_tests_file {

using namespace rocks;
using namespace rocks::editor;

namespace {

using Playback = AnimationGraphPlaybackSlider::Playback;
using ui::PointerEventType;

constexpr double TipDelay = 0.5;
constexpr double FramesPerSecond = 30.0;
constexpr float Tolerance = 1.0e-3f;

// 마지막으로 모양을 지은 글을 적어 둔다.
class RecordingShaper final : public ui::TextShaper {
public:
    explicit RecordingShaper(Allocator& allocator) noexcept : last(allocator), shaper_(allocator) {
    }

    Result<void> ShapeStyled(ui::TextLabel& label, StringView resolved,
                             const ui::FontStyle& style) noexcept override {
        CHECK(last.TryAssign(resolved));
        return shaper_.ShapeStyled(label, resolved, style);
    }

    Result<void> Shape(ui::TextLabel& label, const Text& text, float size) noexcept override {
        return shaper_.Shape(label, text, size);
    }

    String last;

private:
    ui::test::ToolElementsTestShaper shaper_;
};

// app이 시계 delegate를 쥐므로 먼저 만들고 늦게 부순다.
struct SliderClock {
    ui::ManualClock clock;
};

struct SliderBench : SliderClock, animation_blend_grid_test_support::GridBenchBase {
    bool Make() noexcept {
        app.SetClock(clock.Function());
        auto madeShaper = SharedPtr<RecordingShaper>::TryMake(allocator, allocator);
        if (!madeShaper || !app.SetToolTipTiming(TipDelay, 0.0)) {
            return false;
        }

        shaper = madeShaper.Value();
        auto made = SharedPtr<AnimationGraphPlaybackSlider>::TryMake(
            allocator, allocator, SharedPtr<ui::TextShaper>(shaper));
        if (!made || !made.Value()->Initialize(Handler())) {
            return false;
        }

        slider = made.Value();
        return SetRoot(slider);
    }

    AnimationGraphPlaybackSlider::MoveHandler Handler() noexcept {
        return AnimationGraphPlaybackSlider::MoveHandler::CreateLambda(
            [this](float ratio) noexcept {
                ++moves;
                moved = ratio;
                return answer;
            });
    }

    void Show(double position, uint64 take) noexcept {
        slider->Show(Playback{.position = position, .length = 1.0, .frameRate = FramesPerSecond},
                     take);
    }

    float Value() const noexcept {
        return slider->Bar()->GetValue();
    }

    bool Is(float expected) const noexcept {
        return math::Abs(Value() - expected) <= Tolerance;
    }

    // 막대의 끝은 0과 1, 가운데는 0.5다.
    Vec2 At(float ratio) const noexcept {
        return Vec2(size.x * ratio, size.y * 0.5f);
    }

    bool Frame(double seconds) noexcept {
        clock.Advance(seconds);
        app.BeginFrame();
        return Paint();
    }

    bool OpenToolTip() noexcept {
        return MoveTo(At(0.5f)) && Frame(TipDelay * 2.0) && Frame(0.0) && app.IsToolTipOpen(0);
    }

    SharedPtr<RecordingShaper> shaper;
    SharedPtr<AnimationGraphPlaybackSlider> slider;
    // 옮기기의 답이다. 비면 실패다.
    Optional<uint64> answer = uint64{1};
    int32 moves = 0;
    float moved = -1.0f;
};

} // namespace

TEST(EditorAnimation_PlaybackSliderShowsThePosition) {
    SliderBench bench;
    REQUIRE(bench.Make());
    // 아직 자료가 없다.
    CHECK(!bench.slider->Bar()->IsInteractable() && bench.Is(0.0f));
    bench.Show(0.25, 1);
    CHECK(bench.slider->Bar()->IsInteractable() && bench.Is(0.25f));
    bench.Show(2.0, 2);
    CHECK(bench.Is(1.0f));

    // 돌지 않는 노드와 길이가 0인 클립은 처음에 있고 꺼진다.
    bench.slider->Show({}, 3);
    CHECK(!bench.slider->Bar()->IsInteractable() && bench.Is(0.0f));
    bench.slider->Show(Playback{.position = 0.5, .length = 0.0, .frameRate = FramesPerSecond}, 4);
    CHECK(!bench.slider->Bar()->IsInteractable() && bench.Is(0.0f));

    // 컴포지션이 이끄는 그룹이면 자리는 보이고 꺼진다.
    bench.slider->Show(Playback{.position = 0.75,
                                .length = 1.0,
                                .frameRate = FramesPerSecond,
                                .followsComposition = true},
                       5);
    CHECK(!bench.slider->Bar()->IsInteractable() && bench.Is(0.75f));
    REQUIRE(bench.Click(bench.At(0.25f)));
    CHECK(bench.moves == 0 && bench.Is(0.75f));
}

TEST(EditorAnimation_PlaybackSliderArguments) {
    SliderBench bench;
    REQUIRE(bench.Make());
    CHECK(bench.slider->Initialize(bench.Handler()).Error() == ErrorCode::AlreadyExists);
    AnimationGraphPlaybackSlider unbound(bench.allocator, bench.MakeShaper());
    CHECK(unbound.Bar() == nullptr);
    CHECK(unbound.Initialize({}).Error() == ErrorCode::InvalidArgument);
    // 만들지 못한 막대에 보이는 것은 할 일이 없다.
    unbound.Show(Playback{.position = 0.5, .length = 1.0}, 1);
    AnimationGraphPlaybackSlider unshaped(bench.allocator, {});
    CHECK(unshaped.Initialize(bench.Handler()).Error() == ErrorCode::InvalidArgument);
}

// 옮긴 뒤에 모은 자료가 올 때까지 손잡이는 포인터의 자리에 있다.
TEST(EditorAnimation_PlaybackSliderDrags) {
    SliderBench bench;
    REQUIRE(bench.Make());
    bench.Show(0.125, 4);
    bench.answer = uint64{4};
    REQUIRE(bench.Down(bench.At(0.5f)));
    CHECK(bench.moves == 1 && math::Abs(bench.moved - 0.5f) <= Tolerance && bench.Is(0.5f));
    // 옮기기 전에 모은 것이다.
    bench.Show(0.15625, 4);
    CHECK(bench.Is(0.5f));
    bench.Show(0.53125, 5);
    CHECK(bench.Is(0.53125f));

    bench.answer = uint64{5};
    REQUIRE(bench.MoveTo(bench.At(1.0f)));
    CHECK(bench.moves == 2 && bench.moved == 1.0f && bench.Is(1.0f));
    bench.Show(0.5625, 5);
    REQUIRE(bench.Up(bench.At(1.0f)));
    CHECK(bench.moves == 2 && bench.Is(1.0f));
    bench.Show(0.0, 6);
    CHECK(bench.Is(0.0f));
}

// 누른 채 멈추면 손잡이는 재생을 따라 가고, 놓아도 되돌아가지 않는다.
TEST(EditorAnimation_PlaybackSliderHolds) {
    SliderBench bench;
    REQUIRE(bench.Make());
    bench.Show(0.0, 1);
    REQUIRE(bench.Down(bench.At(0.5f)) && bench.moves == 1);
    bench.Show(0.75, 2);
    CHECK(bench.Is(0.75f));
    REQUIRE(bench.Up(bench.At(0.5f)));
    CHECK(bench.moves == 1 && bench.Is(0.75f));

    // 다시 누르면 같은 자리로도 옮긴다.
    REQUIRE(bench.Down(bench.At(0.5f)));
    CHECK(bench.moves == 2 && bench.Is(0.5f));
    // 끌고 갔다 돌아온 것은 옮긴 것이다.
    REQUIRE(bench.MoveTo(bench.At(0.0f)) && bench.MoveTo(bench.At(0.5f)));
    CHECK(bench.moves == 4 && bench.Is(0.5f));
    REQUIRE(bench.Up(bench.At(0.5f)));
}

// 멈춘 게임이면 자료가 와도 끄는 동안 포인터의 자리에 있고, 놓으면 지금 자리로 돌아간다.
TEST(EditorAnimation_PlaybackSliderPaused) {
    SliderBench bench;
    REQUIRE(bench.Make());
    const Optional<Playback> paused(
        Playback{.position = 0.25, .length = 1.0, .frameRate = FramesPerSecond, .isPaused = true});
    bench.slider->Show(paused, 1);
    REQUIRE(bench.Down(bench.At(0.5f)));
    CHECK(bench.moves == 1 && bench.Is(0.5f));
    bench.slider->Show(paused, 2);
    CHECK(bench.Is(0.5f));
    REQUIRE(bench.MoveTo(bench.At(1.0f)));
    bench.slider->Show(paused, 3);
    CHECK(bench.moves == 2 && bench.Is(1.0f));
    REQUIRE(bench.Up(bench.At(1.0f)));
    CHECK(bench.moves == 2 && bench.Is(0.25f));

    // 게임이 다시 돌면 자료를 따른다.
    REQUIRE(bench.Down(bench.At(0.5f)));
    bench.Show(0.75, 4);
    CHECK(bench.Is(0.75f));
    REQUIRE(bench.Up(bench.At(0.5f)));
    CHECK(bench.Is(0.75f));
}

// 옮기지 못하면 자료의 자리로 돌아간다. 앞에 옮긴 것이 아직 자료에 없으면 그대로 있는다.
TEST(EditorAnimation_PlaybackSliderFails) {
    SliderBench bench;
    REQUIRE(bench.Make());
    bench.Show(0.25, 1);
    bench.answer.Reset();
    REQUIRE(bench.Click(bench.At(0.5f)));
    CHECK(bench.moves == 1 && bench.Is(0.25f));

    // 끄는 동안 노드가 멈추면 꺼진 채 처음으로 간다.
    bench.answer = uint64{1};
    REQUIRE(bench.Down(bench.At(0.5f)) && bench.moves == 2);
    bench.slider->Show({}, 1);
    CHECK(!bench.slider->Bar()->IsInteractable() && bench.Is(0.0f));
    REQUIRE(bench.MoveTo(bench.At(1.0f)) && bench.Up(bench.At(1.0f)));
    CHECK(bench.moves == 2 && bench.Is(0.0f));
    bench.Show(0.25, 1);
    CHECK(bench.Is(0.25f));
}

// 왼쪽과 오른쪽 키는 한 프레임씩이다.
TEST(EditorAnimation_PlaybackSliderKeys) {
    SliderBench bench;
    REQUIRE(bench.Make());
    bench.Show(0.0, 1);
    REQUIRE(bench.Click(bench.At(0.5f)));
    REQUIRE(bench.Key(input::Key::Right));
    CHECK(bench.moves == 2 && bench.Is(0.5f + 1.0f / static_cast<float>(FramesPerSecond)));
    REQUIRE(bench.Key(input::Key::Left) && bench.Key(input::Key::Left));
    CHECK(bench.moves == 4 && bench.Is(0.5f - 1.0f / static_cast<float>(FramesPerSecond)));
}

TEST(EditorAnimation_PlaybackSliderToolTip) {
    SliderBench bench;
    REQUIRE(bench.Make());
    CHECK(!bench.slider->HasToolTip());
    bench.Show(0.4, 1);
    REQUIRE(bench.slider->HasToolTip() && bench.OpenToolTip());
    CHECK(bench.shaper->last.View() == "Frame 12 (0.40s)");
    // 떠 있는 채 글이 바뀐다.
    bench.Show(0.5, 2);
    CHECK(bench.app.IsToolTipOpen(0) && bench.shaper->last.View() == "Frame 15 (0.50s)");

    bench.slider->Show(Playback{.position = 0.5,
                                .length = 1.0,
                                .frameRate = FramesPerSecond,
                                .followsComposition = true},
                       3);
    REQUIRE(bench.MoveTo(bench.At(0.0f)) && bench.OpenToolTip());
    CHECK(bench.shaper->last.View() == "A composition leads this sync group");
    bench.slider->Show(
        Playback{.position = 0.5, .length = 1.0, .frameRate = FramesPerSecond, .isPaused = true},
        4);
    REQUIRE(bench.MoveTo(bench.At(0.0f)) && bench.OpenToolTip());
    CHECK(bench.shaper->last.View() ==
          "Frame 15 (0.50s)\nThe game is paused. The change applies when it resumes.");
    bench.slider->Show({}, 5);
    CHECK(!bench.slider->HasToolTip());
}

// 끄는 동안 막대가 노드보다 오래 남아도 사라진 것을 부르지 않는다.
TEST(EditorAnimation_PlaybackSliderGoesFirst) {
    SliderBench bench;
    REQUIRE(bench.Make());
    bench.Show(0.0, 1);
    const SharedPtr<ui::Element> bar = bench.slider->ChildRefAt(0);
    REQUIRE(bar && bar.Get() == bench.slider->Bar());
    REQUIRE(bench.Down(bench.At(0.5f)) && bench.moves == 1);
    const WeakPtr<AnimationGraphPlaybackSlider> gone(bench.slider);
    bench.app.SetRoot({});
    bench.slider.Reset();
    REQUIRE(!gone.Lock());
    (void)bar->OnPointerEvent({PointerEventType::Up, bench.At(1.0f)});
    CHECK(bench.moves == 1);
}

} // namespace animation_graph_playback_slider_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
