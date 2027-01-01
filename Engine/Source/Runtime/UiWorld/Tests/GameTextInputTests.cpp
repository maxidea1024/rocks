#include "GameTextInputBench.h"

#include <TestSupport/NFailAllocator.h>
#include <UiWorld/ViewportWorldInput.h>

// 게임 화면의 텍스트 입력 문맥 시험이다(Docs/Design/UiToolkit 53.18절). IME 기록 마커가 플레이어,
// 초점, 입력 모드와 상관없이 편집 칸의 문맥으로 가고 게임으로 새지 않는지 본다. OS IME 대신
// 마커마다 정한 글자를 확정하는 서비스를 쓴다.

namespace rocks::ui_world_game_text_input_tests_file {

using namespace text_input_bench;

namespace {

// focus를 쥐고 받은 키 사건을 모두 처리했다고 답하는 월드 위젯 창구다.
class GreedyWorldInput final : public ViewportWorldInput {
public:
    Result<bool> RoutePointer(uint32, uint32, const ui::PointerEvent&) noexcept override {
        return Result<bool>::Success(false);
    }

    bool HasPointerCapture(uint32, uint32, ui::PointerSource, uint32) noexcept override {
        return false;
    }

    void LeavePointer(uint32, ui::PointerSource, uint32) noexcept override {
    }

    void LeavePointers(uint32) noexcept override {
    }

    Result<bool> RouteKey(uint32, uint32, const input::InputEvent&) noexcept override {
        ++keys;
        return Result<bool>::Success(true);
    }

    Result<void> NoteGamepad(uint32, uint32, const input::InputEvent&) noexcept override {
        return Result<void>::Success();
    }

    bool HasFocus(uint32) const noexcept override {
        return true;
    }

    void ClearFocus(uint32, uint32) noexcept override {
    }

    void ReleasePlayers() noexcept override {
    }

    void OnViewportDestroyed() noexcept override {
    }

    uint32 keys = 0;
};

} // namespace

// 게임 화면의 편집 칸도 창의 서비스를 찾아 초점을 받으면 켜고 잃으면 끈다.
TEST(UiWorld_GameTextInputFollowsEditorFocus) {
    TextInputBench bench;
    REQUIRE(bench.Start());
    CHECK(bench.service->activations == 0);
    REQUIRE(bench.FocusEditor());
    CHECK(bench.service->activations == 1 && bench.service->deactivations == 0);
    // GameOnly는 UI 초점을 놓는다.
    REQUIRE(bench.SetMode(bench.player, InputModeGameOnly{}));
    CHECK(bench.service->active == nullptr && bench.service->deactivations == 1);
}

// 확정은 뒤따르는 키보다 먼저 들어가고, 마커는 게임에 가지 않는다. Left가 먼저 처리되면 빈 칸에서
// 아무 일도 없고, 그 뒤 확정이 caret을 글자 뒤에 둔다.
TEST(UiWorld_GameTextInputKeepsOrderWithKeys) {
    TextInputBench bench;
    REQUIRE(bench.Start());
    REQUIRE(bench.FocusEditor());
    const input::InputEvent events[] = {input::InputEvent::TextInputMethod(1),
                                        input::InputEvent::KeyDown(input::Key::Left)};
    REQUIRE(bench.Filter(events));
    CHECK(bench.editor->GetText() == "k");
    uint32 begin = 0;
    uint32 length = 0;
    bench.editor->GetSelection(begin, length);
    CHECK(begin == 0 && length == 0);
    CHECK(bench.service->processed == 1);
    CHECK(bench.toGame.Size() == 0);
}

// 초점이 없거나 capture 중이거나 월드 위젯이 focus를 쥐었거나 입력을 무시하는 중에도 마커는
// 서비스에 한 번만 간다. RouteInput을 바로 부르는 호스트도 같다.
TEST(UiWorld_GameTextInputIgnoresRoutingState) {
    TextInputBench bench;
    REQUIRE(bench.Start());
    GreedyWorldInput world;
    REQUIRE(bench.viewport.SetWorldInput(&world));
    const input::InputEvent first = input::InputEvent::TextInputMethod(1);
    REQUIRE(bench.Filter(Span<const input::InputEvent>(&first, 1)));
    CHECK(bench.service->processed == 1 && bench.service->lastRecord == 1);

    REQUIRE(bench.SetMode(bench.player, InputModeGameOnly{}));
    CHECK(bench.viewport.IsCaptured());
    const input::InputEvent second = input::InputEvent::TextInputMethod(2);
    REQUIRE(bench.Filter(Span<const input::InputEvent>(&second, 1)));
    CHECK(bench.service->processed == 2 && bench.service->lastRecord == 2);
    CHECK(bench.toGame.Size() == 0);

    ViewportInputState ignoring = bench.viewport.InputState();
    ignoring.ignoreInput = true;
    bench.viewport.SetInputState(ignoring, true);
    auto routed = bench.viewport.RouteInput(bench.player, input::InputEvent::TextInputMethod(3));
    REQUIRE(routed);
    CHECK(routed.Value() == InputRoute::ToUi);
    // 플레이어를 모르는 호출도 기록을 잃지 않는다.
    routed = bench.viewport.RouteInput(ObjectHandle{}, input::InputEvent::TextInputMethod(4));
    REQUIRE(routed);
    CHECK(routed.Value() == InputRoute::ToUi);
    CHECK(bench.service->processed == 4 && bench.service->lastRecord == 4);
    CHECK(world.keys == 0);

    // 초점을 쥔 편집 칸은 입력을 무시하는 동안에도 이미 받은 기록을 넣는다.
    REQUIRE(bench.FocusEditor());
    bench.viewport.SetInputState(ignoring, true);
    const input::InputEvent fifth = input::InputEvent::TextInputMethod(5);
    REQUIRE(bench.Filter(Span<const input::InputEvent>(&fifth, 1)));
    CHECK(bench.service->processed == 5 && bench.editor->GetText() == "k");
    REQUIRE(bench.viewport.SetWorldInput(nullptr));
}

// 확정을 받은 처리기가 플레이어를 지우면 뒤 사건은 다시 모은 플레이어로 간다. 모으지 않으면 키가
// 지운 플레이어의 것으로 남아 UI를 거치지 않고 게임으로 간다.
TEST(UiWorld_GameTextInputCommitMayRemoveThePlayer) {
    TextInputBench bench;
    REQUIRE(bench.Start());
    auto second = bench.client->WithInstance(
        [](GameInstance& instance) noexcept { return instance.CreateLocalPlayer(1); });
    REQUIRE(second);
    REQUIRE(bench.SetMode(second.Value(), InputModeGameAndUi{}));
    bench.secondEditor = bench.AddEditor("ab");
    REQUIRE(bench.secondEditor);
    bench.secondEditor->MoveCaret(2, false);
    REQUIRE(bench.Focus(second.Value(), bench.secondEditor));
    // IME는 마지막에 초점을 받은 칸이 쓴다.
    REQUIRE(bench.FocusEditor());
    bool removed = false;
    bench.editor->SetOnTextChanged(
        Delegate<void(StringView)>::CreateLambda([&bench, &removed](StringView) noexcept {
            const ObjectHandle player = bench.player;
            removed = bench.client
                          ->WithInstance([player](GameInstance& instance) noexcept {
                              return instance.RemoveLocalPlayer(player);
                          })
                          .IsOk();
        }));
    const input::InputEvent events[] = {input::InputEvent::TextInputMethod(1),
                                        input::InputEvent::KeyDown(input::Key::Left)};
    REQUIRE(bench.Filter(events));
    CHECK(removed);
    CHECK(bench.Player(0) == second.Value());
    // 키보드는 이제 남은 플레이어의 것이라 그 편집 칸의 caret이 움직인다.
    CHECK(bench.toGame.Size() == 0);
    uint32 begin = 0;
    uint32 length = 0;
    bench.secondEditor->GetSelection(begin, length);
    CHECK(begin == 1 && length == 0);
    bench.editor->SetOnTextChanged({});
}

// 자리를 잡지 못해 버린 프레임에서도 확정은 들어간다. 가장 나중 번호 하나가 앞 기록까지 맡는다.
// 뒤늦게 큐에 들어간 앞 번호의 마커가 마지막에 있어도 같다.
TEST(UiWorld_GameTextInputSurvivesDroppedFrame) {
    TextInputBench bench;
    REQUIRE(bench.Start());
    REQUIRE(bench.FocusEditor());
    test::NFailAllocator failing(bench.allocator);
    Array<input::InputEvent> toGame(failing);
    const input::InputEvent events[] = {
        input::InputEvent::TextInputMethod(3), input::InputEvent::KeyDown(input::Key::A),
        input::InputEvent::TextInputMethod(7), input::InputEvent::TextInputMethod(6)};
    failing.FailFromAttempt(1);
    auto filtered = bench.filter.Filter(*bench.client, bench.viewport, events, toGame);
    failing.DisableFailure();
    CHECK(!filtered && filtered.Error() == ErrorCode::OutOfMemory);
    CHECK(toGame.Size() == 0);
    CHECK(bench.service->processed == 1 && bench.service->lastRecord == 7);
    CHECK(bench.editor->GetText() == "k");
}

// 플레이어를 모으지 못해 버린 프레임도 같다. 시작하지 않은 client에는 GameInstance가 없다.
TEST(UiWorld_GameTextInputSurvivesUnreadablePlayers) {
    TextInputBench bench;
    REQUIRE(bench.Start());
    REQUIRE(bench.FocusEditor());
    GameInstanceClient idle(bench.allocator, bench.game);
    const input::InputEvent events[] = {input::InputEvent::TextInputMethod(2),
                                        input::InputEvent::KeyDown(input::Key::A)};
    auto filtered = bench.filter.Filter(idle, bench.viewport, events, bench.toGame);
    CHECK(!filtered && filtered.Error() == ErrorCode::StaleHandle);
    CHECK(bench.toGame.Size() == 0);
    CHECK(bench.service->processed == 1 && bench.service->lastRecord == 2);
    CHECK(bench.editor->GetText() == "k");
}

} // namespace rocks::ui_world_game_text_input_tests_file
