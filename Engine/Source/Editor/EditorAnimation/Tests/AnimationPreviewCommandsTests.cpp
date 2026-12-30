#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/Preview/AnimationPreviewCommands.h"
#include "../Private/Preview/AnimationPreviewControl.h"
#include "../Private/Preview/AnimationPreviewScrubBar.h"
#include "../Private/Preview/AnimationPreviewTimeline.h"
#include "AnimationBlendWindowTestBench.h"

#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Controls/Slider.h>

#include <Base/InitializerList.h>

// 미리 보기의 재생 명령과 눈금 막대다(Docs/Design/AnimationBlend 10.11.2, 10.11.3절). 재생하는 것은
// 부른 일을 적어 두는 대역이다.
namespace animation_preview_commands_tests_file {

using namespace rocks;
using namespace rocks::editor;
using namespace rocks::editor::animation_blend_window_test_support;

namespace {

using Command = AnimationPreviewCommand;
using Direction = AnimationPreviewDirection;
using Kind = AnimationPreviewKind;

constexpr uint64 Domain = 0x50524556544553ull;
constexpr double RangeStart = 0.25;
constexpr double RangeEnd = 0.75;
constexpr StringView StillReason = "The time does not move";

class FakePlayback final : public AnimationPreviewControl, public AnimationPreviewTimeline {
public:
    using AnimationPreviewControl::Timeline;

    explicit FakePlayback(bool withTimeline) noexcept : hasTimeline(withTimeline) {
    }

    AnimationPreview* Preview() const noexcept override {
        return nullptr;
    }

    AnimationPreviewTimeline* Timeline() noexcept override {
        return hasTimeline ? this : nullptr;
    }

    bool HasRootMotion() const noexcept override {
        return hasRootMotion;
    }

    bool CanPlay() const noexcept override {
        return canPlay;
    }

    bool IsPlaying() const noexcept override {
        return isPlaying;
    }

    void SetPlaying(bool playing) noexcept override {
        isPlaying = playing;
    }

    void StepForward() noexcept override {
        ++steps;
    }

    bool CanRestart() const noexcept override {
        return canPlay;
    }

    void Restart() noexcept override {
        ++restarts;
    }

    const AnimationPreviewSpeed& Speed() const noexcept override {
        return speed;
    }

    void ChooseSpeed(AnimationPreviewSpeedChoice choice) noexcept override {
        speed.Choose(choice);
    }

    Result<void> SetCustomSpeed(double value) noexcept override {
        return speed.SetCustom(value);
    }

    bool CanTogglePostProcess() const noexcept override {
        return canPlay;
    }

    bool IsPostProcessShown() const noexcept override {
        return isPostProcessShown;
    }

    void ShowPostProcess(bool isShown) noexcept override {
        isPostProcessShown = isShown;
    }

    bool CanSeek() const noexcept override {
        return canPlay && canSeek;
    }

    Text WhyStill() const noexcept override {
        return isStill ? Text::FromValue(StillReason) : Text();
    }

    double Position() const noexcept override {
        return position;
    }

    void Seek(double to) noexcept override {
        ++seeks;
        position = to;
        isPlaying = false;
    }

    // 재생하는 구간이 전체가 아닌 것처럼 0과 1이 아닌 자리로 간다.
    void ToStart() noexcept override {
        Seek(RangeStart);
    }

    void ToEnd() noexcept override {
        Seek(RangeEnd);
    }

    Text PositionText() const noexcept override {
        return Text();
    }

    Text PositionToolTip() const noexcept override {
        return Text();
    }

    AnimationPreviewDirection Direction() const noexcept override {
        return direction;
    }

    void Play(AnimationPreviewDirection to) noexcept override {
        direction = to;
        isPlaying = true;
    }

    void StepBackward() noexcept override {
        --steps;
    }

    bool IsLooping() const noexcept override {
        return isLooping;
    }

    void SetLooping(bool looping) noexcept override {
        isLooping = looping;
    }

    AnimationPreviewSpeed speed;
    double position = 0.5;
    int32 steps = 0;
    int32 restarts = 0;
    int32 seeks = 0;
    AnimationPreviewDirection direction = AnimationPreviewDirection::Forward;
    bool hasTimeline = false;
    bool hasRootMotion = true;
    bool canPlay = true;
    bool canSeek = true;
    bool isStill = false;
    bool isPlaying = false;
    bool isLooping = true;
    bool isPostProcessShown = true;
};

struct CommandsBench {
    explicit CommandsBench(Kind kind) noexcept
        : shell(allocator), set(allocator), list(allocator, set, shell.commands.Bindings()) {
        auto made = SharedPtr<FakePlayback>::TryMake(allocator, kind == Kind::Timeline);
        if (!made) {
            return;
        }

        playback = Move(made.Value());
        ready = shell.ready &&
                DefineAnimationPreviewCommands(set, Domain, kind, Text::FromValue("Preview"),
                                               allocator) &&
                MapAnimationPreviewCommands(list, Domain, kind, Control());
    }

    WeakPtr<AnimationPreviewControl> Control() const noexcept {
        return WeakPtr<AnimationPreviewControl>(SharedPtr<AnimationPreviewControl>(playback));
    }

    bool Has(Command command) const noexcept {
        return set.Find(AnimationPreviewCommandId(Domain, command)) != nullptr;
    }

    bool IsEnabled(Command command) const noexcept {
        return list.IsEnabled(AnimationPreviewCommandId(Domain, command));
    }

    bool IsChecked(Command command) const noexcept {
        return list.IsChecked(AnimationPreviewCommandId(Domain, command));
    }

    Text Describe(Command command) const noexcept {
        return list.Describe(AnimationPreviewCommandId(Domain, command));
    }

    bool Run(Command command) const noexcept {
        return list.Execute(AnimationPreviewCommandId(Domain, command));
    }

    SystemAllocator allocator;
    TestShellCommands shell;
    ui::CommandSet set;
    ui::CommandList list;
    SharedPtr<FakePlayback> playback;
    bool ready = false;
};

} // namespace

// 창의 종류에 없는 명령은 단축키 표에도 없다.
TEST(EditorAnimation_PreviewCommandsByKind) {
    for (const Kind kind : {Kind::Live, Kind::Timeline}) {
        const CommandsBench bench(kind);
        REQUIRE(bench.ready);
        const bool isTimeline = kind == Kind::Timeline;
        for (uint8 index = 0; index < static_cast<uint8>(Command::Count); ++index) {
            const auto command = static_cast<Command>(index);
            CHECK(bench.Has(command) == HasAnimationPreviewCommand(kind, command));
        }

        CHECK(bench.Has(Command::Restart) == !isTimeline);
        CHECK(bench.Has(Command::PlayPause) && bench.Has(Command::StepForward) &&
              bench.Has(Command::Events));
        // 놓은 미리 보기에는 보일 이벤트가 없다.
        CHECK(!bench.IsEnabled(Command::Events) && !bench.IsChecked(Command::Events));
        for (const Command command :
             {Command::PlayForward, Command::PlayReverse, Command::StepBackward, Command::ToStart,
              Command::ToEnd, Command::Loop, Command::RootMotionLoopAndReset}) {
            CHECK(bench.Has(command) == isTimeline);
        }

        // 화살표는 자리가 있는 창에서만 쓴다.
        const ui::CommandInfo* const step =
            bench.set.Find(AnimationPreviewCommandId(Domain, Command::StepForward));
        REQUIRE(step != nullptr);
        CHECK((step->defaults.primary == ui::KeyChord{.key = input::Key::Right}) == isTimeline);
    }
}

TEST(EditorAnimation_PreviewCommandsPlayBothWays) {
    const CommandsBench bench(Kind::Timeline);
    REQUIRE(bench.ready);
    FakePlayback& playback = *bench.playback;
    REQUIRE(bench.Run(Command::PlayReverse));
    CHECK(playback.isPlaying && playback.direction == Direction::Reverse);
    // 다른 방향이면 돌아서고, 같은 방향이면 멈춘다.
    REQUIRE(bench.Run(Command::PlayForward));
    CHECK(playback.isPlaying && playback.direction == Direction::Forward);
    REQUIRE(bench.Run(Command::PlayForward));
    CHECK(!playback.isPlaying);

    REQUIRE(bench.Run(Command::ToEnd));
    CHECK(playback.position == RangeEnd);
    REQUIRE(bench.Run(Command::ToStart));
    CHECK(playback.position == RangeStart);
    REQUIRE(bench.Run(Command::StepForward) && bench.Run(Command::StepForward) &&
            bench.Run(Command::StepBackward));
    CHECK(playback.steps == 1);
    CHECK(bench.IsChecked(Command::Loop) && bench.Run(Command::Loop));
    CHECK(!bench.IsChecked(Command::Loop) && !playback.isLooping);

    // 옮길 시간이 없으면 자리의 명령만 꺼진다.
    playback.canSeek = false;
    for (const Command command :
         {Command::StepForward, Command::StepBackward, Command::ToStart, Command::ToEnd}) {
        CHECK(!bench.IsEnabled(command));
    }

    for (const Command command :
         {Command::PlayPause, Command::PlayForward, Command::PlayReverse, Command::Loop}) {
        CHECK(bench.IsEnabled(command));
    }
}

// 재생해도 시간이 가지 않으면 재생만 꺼지고 까닭을 툴팁에 보인다.
TEST(EditorAnimation_PreviewCommandsTellWhyTimeIsStill) {
    const CommandsBench bench(Kind::Timeline);
    REQUIRE(bench.ready);
    for (const bool isStill : {false, true}) {
        bench.playback->isStill = isStill;
        for (const Command command :
             {Command::PlayPause, Command::PlayForward, Command::PlayReverse}) {
            CHECK(bench.IsEnabled(command) == !isStill);
            CHECK(ShowsAs(bench.Describe(command), StillReason) == isStill);
        }

        CHECK(bench.IsEnabled(Command::ToEnd) && bench.IsEnabled(Command::Loop));
    }
}

// 자리가 없는 창의 한 프레임은 재생할 수 있으면 켜진다.
TEST(EditorAnimation_PreviewCommandsWithoutATimeline) {
    const CommandsBench bench(Kind::Live);
    REQUIRE(bench.ready);
    FakePlayback& playback = *bench.playback;
    playback.canSeek = false;
    REQUIRE(bench.IsEnabled(Command::StepForward) && bench.Run(Command::StepForward));
    REQUIRE(bench.Run(Command::Restart) && bench.Run(Command::PlayPause));
    CHECK(playback.steps == 1 && playback.restarts == 1 && playback.isPlaying);
    playback.canPlay = false;
    CHECK(!bench.IsEnabled(Command::StepForward) && !bench.IsEnabled(Command::PlayPause));
}

TEST(EditorAnimation_PreviewCommandsWithoutRootMotion) {
    const CommandsBench bench(Kind::Timeline);
    REQUIRE(bench.ready);
    const Command commands[] = {Command::RootMotionIgnore, Command::RootMotionLoop,
                                Command::RootMotionLoopAndReset};
    for (const Command command : commands) {
        CHECK(bench.IsEnabled(command));
        // 놓은 미리 보기에는 고른 방식이 없다.
        CHECK(!bench.IsChecked(command) && bench.Run(command));
    }

    bench.playback->hasRootMotion = false;
    for (const Command command : commands) {
        CHECK(!bench.IsEnabled(command));
    }
}

TEST(EditorAnimation_PreviewCommandsOutliveTheControl) {
    CommandsBench bench(Kind::Timeline);
    REQUIRE(bench.ready);
    bench.playback.Reset();
    for (uint8 index = 0; index < static_cast<uint8>(Command::Count); ++index) {
        const auto command = static_cast<Command>(index);
        CHECK(!bench.IsEnabled(command) && !bench.IsChecked(command));
        (void)bench.Run(command);
    }
}

// 막대는 누른 것만으로 멈추고, 놓은 뒤에는 하는 일이 없다.
TEST(EditorAnimation_PreviewScrubBarSeeks) {
    CommandsBench bench(Kind::Timeline);
    GridBenchBase screen;
    REQUIRE(bench.ready);
    FakePlayback& playback = *bench.playback;
    AnimationPreviewScrubBar scrub(bench.allocator);
    CHECK(scrub.Build({}, bench.Control()).Error() == ErrorCode::InvalidArgument);
    CHECK(scrub.Build(screen.MakeShaper(), {}).Error() == ErrorCode::InvalidArgument);
    playback.hasTimeline = false;
    CHECK(scrub.Build(screen.MakeShaper(), bench.Control()).Error() == ErrorCode::InvalidArgument);
    playback.hasTimeline = true;
    REQUIRE(scrub.Build(screen.MakeShaper(), bench.Control()));
    CHECK(scrub.Build(screen.MakeShaper(), bench.Control()).Error() == ErrorCode::AlreadyExists);
    REQUIRE(screen.SetRoot(scrub.Element()));
    scrub.Update();
    const ui::Slider& bar = *scrub.Bar();
    CHECK(bar.IsEnabled() && !bar.SupportsKeyboardFocus() && bar.GetValue() == 0.5f);

    const ui::Geometry& geometry = bar.GetGeometry();
    const auto at = [&geometry](float ratio) noexcept {
        return geometry.render.Apply(Vec2(geometry.size.x * ratio, geometry.size.y * 0.5f));
    };
    playback.isPlaying = true;
    REQUIRE(screen.Down(at(0.5f)));
    CHECK(!playback.isPlaying && playback.seeks > 0 && Near(playback.position, 0.5, 0.01));
    REQUIRE(screen.MoveTo(at(1.0f)));
    CHECK(playback.position == 1.0);
    REQUIRE(screen.Up(at(0.0f)));
    CHECK(playback.position == 0.0);

    playback.canSeek = false;
    playback.isPlaying = true;
    scrub.Update();
    REQUIRE(!bar.IsEnabled() && screen.Click(at(0.5f)));
    CHECK(playback.isPlaying && playback.position == 0.0);

    playback.canSeek = true;
    scrub.Update();
    scrub.Release();
    scrub.Release();
    scrub.Update();
    REQUIRE(screen.Click(at(0.5f)));
    CHECK(!bar.IsEnabled() && playback.isPlaying && playback.position == 0.0);
}

} // namespace animation_preview_commands_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
