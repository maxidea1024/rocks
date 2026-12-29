#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AnimationGraphPreviewTestBench.h"
#include "InspectorRowsTestSupport.h"

#include <EditorBackend/Documents/EditDocument.h>
#include <ToolElements/ToolBars/ToolBarBlock.h>
#include <ToolElements/ToolBars/ToolBarButton.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Controls/SearchBox.h>

// 그래프 창의 미리 보기가 재생하는 것이다(Docs/Design/AnimationGraph 23.6절): 재생할 에셋, 진행과
// 빠르기, 준 값, 후처리, 이벤트, 단축키.
namespace animation_graph_preview_play_tests_file {

using namespace rocks;
using namespace rocks::editor;
using namespace rocks::editor::animation_graph_editor_test_support;

namespace {

using inspector_rows_test_support::HasText;
using inspector_rows_test_support::Part;
using Command = AnimationPreviewCommand;
using Message = AnimationGraphPreviewMessage;

constexpr double StepSeconds = AnimationPreviewClock::StepSeconds;

Vec2 CenterOf(const ui::Element& element) noexcept {
    const ui::Geometry& geometry = element.GetGeometry();
    return geometry.render.Apply(geometry.size * 0.5f);
}

// 창의 명령 목록이 단축키를 듣는 화면이다.
struct KeyBench : GraphPreviewBench {
    ~KeyBench() noexcept {
        (void)screen.app.SetCommands({}, {});
    }

    bool OpenWithKeys() noexcept {
        return OpenPlaying() && screen.app.SetCommands({}, content.commands).IsOk();
    }

    bool ClickOn(const ui::Element& element) noexcept {
        return screen.Click(CenterOf(element)) && Frame();
    }

    // Space를 눌렀다 놓으면 재생과 일시정지가 바뀌는지다.
    bool SpaceToggles() noexcept {
        const bool wasPlaying = Preview().IsPlaying();
        CHECK(screen.Key(input::Key::Space) && screen.Key(input::Key::Space, false) && Frame());
        return Preview().IsPlaying() != wasPlaying;
    }
};

} // namespace

// 앞의 미리 보기가 나오는 중이면 기다린다. 그동안은 기준 자세다.
TEST(EditorAnimation_GraphPreviewWaitsForAPlayableGraph) {
    GraphPreviewBench bench;
    REQUIRE(bench.OpenPreview() && bench.LoadMesh() && bench.AddClip(WalkId) != Guid{});
    bench.previews.isUpdating = true;
    REQUIRE(bench.Save() && bench.Settle() && bench.Step());
    CHECK(bench.Preview().PlayedAsset().IsNull() && bench.Preview().Message() == Message::None);
    bench.previews.isUpdating = false;
    REQUIRE(bench.Settle() && bench.Step());
    CHECK(bench.Applying().HasPreview() &&
          bench.Preview().PlayedAsset() == bench.Applying().ShownAsset());
}

TEST(EditorAnimation_GraphPreviewPlaysStepsAndRestarts) {
    GraphPreviewBench bench;
    REQUIRE(bench.OpenPlayable() && bench.LoadMesh());
    CHECK(!bench.content.commands->IsEnabled(GraphPreviewBench::CommandId(Command::Restart)));
    REQUIRE(bench.LoadGraph());
    // 창을 열면 재생 중이다.
    CHECK(bench.Preview().IsPlaying() && IsNear(bench.Played(), PlayFrame));

    REQUIRE(bench.Run(Command::PlayPause));
    CHECK(!bench.Preview().IsPlaying() && IsNear(bench.Played(), 0.0));
    REQUIRE(bench.Run(Command::StepForward));
    CHECK(IsNear(bench.Played(), StepSeconds) && IsNear(bench.Played(), 0.0));

    // 멈춘 채 다시 시작하면 처음 자세로 멈춰 있다.
    REQUIRE(bench.Run(Command::Restart) && bench.Step());
    CHECK(!bench.Preview().IsPlaying() && IsNear(bench.Arm(), ArmStart));

    REQUIRE(bench.Run(Command::PlayPause));
    CHECK(bench.Preview().IsPlaying() && IsNear(bench.Played(), PlayFrame));
    // 재생하다가 한 프레임을 누르면 멈춘다.
    REQUIRE(bench.Run(Command::StepForward) && bench.Step());
    CHECK(!bench.Preview().IsPlaying() && IsNear(bench.Played(), 0.0));
}

TEST(EditorAnimation_GraphPreviewSpeedScalesTheTime) {
    GraphPreviewBench bench;
    REQUIRE(bench.OpenPlaying());
    REQUIRE(bench.Run(AnimationPreviewSpeedCommand(AnimationPreviewSpeedChoice::Half)));
    CHECK(IsNear(bench.Played(), PlayFrame * 0.5));
    REQUIRE(bench.Preview().SetCustomSpeed(3.0));
    CHECK(IsNear(bench.Played(), PlayFrame * 3.0));
    CHECK(bench.content.commands->IsChecked(GraphPreviewBench::CommandId(
        AnimationPreviewSpeedCommand(AnimationPreviewSpeedChoice::Custom))));

    // 다른 것을 골라도 넣은 수는 남는다. 쓸 수 없는 수는 거절하고 그대로다.
    REQUIRE(bench.Run(AnimationPreviewSpeedCommand(AnimationPreviewSpeedChoice::Normal)));
    CHECK(bench.Preview().SetCustomSpeed(0.0).Error() == ErrorCode::InvalidArgument);
    CHECK(IsNear(bench.Played(), PlayFrame) && bench.Preview().Speed().Custom() == 3.0);
}

// 준 값은 멈춘 채로도 다음 한 프레임에 쓰이고, 거두면 그래프의 기본값이다.
TEST(EditorAnimation_GraphPreviewValuesReachTheCharacter) {
    GraphPreviewBench bench;
    REQUIRE(bench.OpenPlaying());
    CHECK(bench.Used("Speed") == Optional<float>(1.0f));
    REQUIRE(bench.Run(Command::PlayPause) && bench.Give("Speed", 2.0f) && bench.Step());
    CHECK(bench.Used("Speed") == Optional<float>(2.0f));
    REQUIRE(bench.Run(Command::StepForward));
    CHECK(IsNear(bench.Played(), StepSeconds * 2.0));

    const auto speed = bench.assets.env.names.TryIntern("Speed");
    REQUIRE(speed);
    bench.Preview().Values().Reset(speed.Value(), AnimationValueType::Float);
    REQUIRE(bench.Run(Command::StepForward));
    CHECK(IsNear(bench.Played(), StepSeconds) && bench.Used("Speed") == Optional<float>(1.0f));

    // 읽기 전용 에셋이어도 값을 줄 수 있다. 에셋은 그대로다.
    bench.editing.FindDocument(bench.graphAsset)->SetReadOnly(true);
    const usize undos = bench.UndoCount();
    REQUIRE(bench.Give("Speed", 3.0f) && bench.Step());
    CHECK(bench.Used("Speed") == Optional<float>(3.0f) && bench.UndoCount() == undos);
}

// 새 판을 로드해도, 메시를 다시 로드해도, 재생하는 에셋이 바뀌어도 준 값이 남는다.
TEST(EditorAnimation_GraphPreviewKeepsValuesAcrossReloads) {
    GraphPreviewBench bench;
    // 미리 보기 에셋을 쓰지 못하면 원래 에셋을 재생한다. 창을 열 때부터 쓴다.
    bench.previews.previewError = ErrorCode::IoError;
    REQUIRE(bench.OpenPreview() && bench.LoadMesh());
    bench.clip = bench.AddClip(WalkId);
    REQUIRE(bench.clip != Guid{} && bench.Save() && bench.Settle() && bench.Step());
    REQUIRE(!bench.Applying().HasPreview() && bench.Preview().PlayedAsset() == bench.graphAsset);
    REQUIRE(bench.LoadGraph() && bench.Give("Speed", 2.0f) && bench.Step());
    CHECK(bench.Used("Speed") == Optional<float>(2.0f));
    REQUIRE(bench.LoadGraph());
    CHECK(bench.Used("Speed") == Optional<float>(2.0f));
    REQUIRE(bench.LoadMesh() && bench.LoadGraph());
    CHECK(bench.Used("Speed") == Optional<float>(2.0f));

    bench.previews.previewError = ErrorCode::None;
    REQUIRE(bench.SetClip(bench.clip, FixedId(RunId)) && bench.Settle() && bench.Step());
    REQUIRE(bench.Applying().HasPreview() && !(bench.Preview().PlayedAsset() == bench.graphAsset));
    REQUIRE(bench.LoadGraph());
    CHECK(bench.Used("Speed") == Optional<float>(2.0f));
    CHECK(bench.Preview().Message() == Message::None);
}

// 파라미터의 이름을 바꾸면 값이 새 이름을 따라가고, 실행 취소하면 지금 값으로 돌아온다.
TEST(EditorAnimation_GraphPreviewValuesFollowRenames) {
    GraphPreviewBench bench;
    REQUIRE(bench.OpenPreview());
    const uint64 key = bench.AddParameter("Speed");
    REQUIRE(key != NoAnimationGraphMemberKey && bench.Give("Speed", 2.0f));
    bench.Members().CommitName(key, "Pace");
    REQUIRE(bench.Settle() && bench.HasParameters("Pace"));
    CHECK(bench.HasGiven("Pace", 2.0f));
    REQUIRE(bench.Give("Pace", 3.0f) && bench.Undo() && bench.HasParameters("Speed"));
    CHECK(bench.HasGiven("Speed", 3.0f));
}

// 메시에 이 그래프가 후처리로 적혀 있으면 후처리로 재생한다. 로드하기 전에는 알 수 없다.
TEST(EditorAnimation_GraphPreviewPlaysAsPostProcess) {
    GraphPreviewBench bench;
    REQUIRE(bench.OpenPlayable());
    const Guid toggle = GraphPreviewBench::CommandId(Command::PostProcess);
    const ui::CommandList& commands = *bench.content.commands;
    CHECK(!bench.Preview().IsPostProcess() && commands.IsEnabled(toggle));
    REQUIRE(bench.LoadMesh(bench.graphAsset));
    CHECK(bench.Preview().IsPostProcess() && !commands.IsEnabled(toggle) &&
          commands.IsChecked(toggle));
    CHECK(bench.Preview().PlayedAsset() == bench.Applying().ShownAsset());
    REQUIRE(bench.LoadGraph({.passesInput = true}));
    CHECK(bench.Preview().Message() == Message::None);
    CHECK(bench.With([](SkeletalMeshComponent& mesh) noexcept {
        return mesh.IsPostProcessPlaying() && !mesh.IsAnimationGraphPlaying();
    }));
    REQUIRE(bench.Give("Speed", 3.0f) && bench.Step());
    CHECK(bench.Used("Speed") == Optional<float>(3.0f));

    // 입력 pose가 없는 그래프는 후처리가 될 수 없다.
    REQUIRE(bench.LoadGraph());
    CHECK(bench.Preview().Message() == Message::NotPostProcess);

    // 메시의 후처리를 다른 것으로 바꾸면 보통 그래프로 재생하고 값은 남는다.
    REQUIRE(bench.LoadMesh() && bench.LoadGraph());
    CHECK(!bench.Preview().IsPostProcess() && commands.IsEnabled(toggle));
    CHECK(bench.Preview().Message() == Message::None);
    CHECK(bench.Used("Speed") == Optional<float>(3.0f));
}

TEST(EditorAnimation_GraphPreviewTurnsPostProcessOff) {
    GraphPreviewBench bench;
    REQUIRE(bench.OpenPlaying());
    const auto isEnabled = [](SkeletalMeshComponent& mesh) noexcept {
        return mesh.IsPostProcessEnabled();
    };
    CHECK(bench.With(isEnabled));
    REQUIRE(bench.Run(Command::PostProcess) && bench.Step());
    CHECK(!bench.With(isEnabled) && !bench.Preview().IsPostProcessShown());
    REQUIRE(bench.Run(Command::PostProcess) && bench.Step());
    CHECK(bench.With(isEnabled));
}

TEST(EditorAnimation_GraphPreviewShowsClipEvents) {
    // step은 0.3초에 있다.
    constexpr int32 FramesBeforeStep = 9;
    GraphPreviewBench bench;
    REQUIRE(bench.OpenPlaying({.hasEvents = true}));
    for (int32 frame = 0; frame < FramesBeforeStep; ++frame) {
        REQUIRE(bench.Step());
    }

    // 장면을 그리지 않는 시험이라 viewport는 알림 글을 담기만 하고 보이지 않는다.
    const AnimationPreviewEvents& events = bench.Preview().Panel()->Events();
    CHECK(events.IsEmpty() && !HasText(&bench.Viewport(), "step"));
    REQUIRE(bench.Step());
    CHECK(!events.IsEmpty() && HasText(&bench.Viewport(), "step"));

    // 멈춘 동안에는 글도 멈춘다.
    constexpr double Long = AnimationPreviewEvents::ShownSeconds * 2.0;
    REQUIRE(bench.Run(Command::PlayPause) && bench.Step(Long));
    CHECK(!events.IsEmpty());
    REQUIRE(bench.Run(Command::Restart) && bench.Step());
    CHECK(events.IsEmpty());
}

// Space는 어디를 누른 뒤에도 재생을 바꾸고, 글을 쓰는 칸에서는 빈칸이다.
TEST(EditorAnimation_GraphPreviewSpacePlaysAndPauses) {
    KeyBench bench;
    // 좁으면 재생 단추의 끝이 넘침 메뉴로 들어간다.
    bench.screen.size = {1200, 800};
    REQUIRE(bench.OpenWithKeys());
    REQUIRE(bench.ClickOn(bench.Viewport()));
    CHECK(bench.SpaceToggles() && bench.SpaceToggles());

    // 캔버스의 왼쪽 위 구석에는 노드가 없다.
    constexpr Vec2 Corner{4, 4};
    REQUIRE(bench.screen.Click(bench.Canvas().GetGeometry().render.Apply(Corner)) && bench.Frame());
    CHECK(bench.SpaceToggles() && bench.SpaceToggles());

    // 누른 단추가 초점을 가지면 Space가 그 단추를 다시 누른다.
    constexpr uint32 StepButton = 2;
    const ui::ToolBarButton* const step =
        Part<ui::ToolBarButton>(bench.Preview().Transport()->Element(), StepButton);
    REQUIRE(step != nullptr && step->Block() != nullptr);
    REQUIRE(step->Block()->command ==
            Optional<Guid>(GraphPreviewBench::CommandId(Command::StepForward)));
    REQUIRE(bench.Preview().IsPlaying() && bench.ClickOn(*step));
    REQUIRE(!bench.Preview().IsPlaying());
    CHECK(bench.SpaceToggles() && bench.Preview().IsPlaying());

    REQUIRE(bench.screen.app.SetFocus(0, *bench.Members().Search()) && bench.Frame());
    CHECK(!bench.SpaceToggles());
}

} // namespace animation_graph_preview_play_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
