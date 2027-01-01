#include "GameTextInputBench.h"

#include <UiFramework/Layout/AnchorCanvas.h>

// 게임을 덮는 입력 층의 시험이다(Docs/Design/GameConsole.ko.md 4.2절). 층이 열린 동안 사건이 게임에
// 가지 않고, 열 때 게임이 누르던 것이 놓이고, 포커스와 텍스트 입력이 층에 머무는지 본다.

namespace rocks::ui_world_game_overlay_input_tests_file {

using namespace text_input_bench;

namespace {

constexpr float InputHeight = 20.0f;
// 층의 편집 칸 안과 밖의 자리다.
constexpr Vec2 InsideInput{10.0f, 10.0f};
constexpr Vec2 BlankArea{100.0f, 80.0f};
constexpr char32_t TypedCharacter = U'z';

Vec4 FullArea() noexcept {
    return Vec4(0.0f, 0.0f, static_cast<float>(ViewportWidth), static_cast<float>(ViewportHeight));
}

// 화면 전체를 덮는 canvas와 그 위쪽의 편집 칸으로 된 층이다.
struct OverlayBench : TextInputBench {
    ~OverlayBench() {
        viewport.EndOverlayInput();
        if (layer && viewport.OverlayLayer()) {
            (void)viewport.OverlayLayer()->RemoveChild(*layer);
        }
    }

    bool StartOverlay() noexcept {
        if (!Start()) {
            return false;
        }

        auto canvas = SharedPtr<ui::AnchorCanvas>::TryMake(allocator, allocator);
        auto made = SharedPtr<ui::EditableText>::TryMake(allocator, allocator, shaper,
                                                         ui::Platform{}, false);
        if (!canvas || !made || !made.Value()->Initialize("", EditorFontSize)) {
            return false;
        }

        layer = canvas.Value();
        input = made.Value();
        ui::CanvasSlot slot;
        slot.offset = Vec4(0.0f, 0.0f, static_cast<float>(ViewportWidth), InputHeight);
        ui::CanvasSlot full;
        full.offset = FullArea();
        return layer->TryAddSlot(input, slot) && viewport.OverlayLayer()->TryAddSlot(layer, full) &&
               Layout();
    }

    bool Layout() noexcept {
        const Vec2 size(static_cast<float>(ViewportWidth), static_cast<float>(ViewportHeight));
        return viewport.App().UpdatePaintCache(ui::Geometry::Root(size, {}), 1.0f).IsOk();
    }

    Result<void> Open() noexcept {
        return viewport.BeginOverlayInput(layer, input);
    }

    bool Send(const input::InputEvent& event) noexcept {
        return Filter(Span<const input::InputEvent>(&event, 1));
    }

    // 사건 하나를 보내고 게임에 간 수를 돌려준다.
    usize SentToGame(const input::InputEvent& event) noexcept {
        CHECK(Send(event));
        return toGame.Size();
    }

    // 게임의 편집 칸을 치운다. 그 뒤로는 어디를 눌러도 게임이 받는다.
    void RemoveEditor() noexcept {
        (void)viewport.FullScreenLayer()->RemoveChild(*editor);
        CHECK(Layout());
    }

    SharedPtr<ui::AnchorCanvas> layer;
    SharedPtr<ui::EditableText> input;
};

usize CountOf(const Array<input::InputEvent>& events, input::InputEventType type) noexcept {
    usize count = 0;
    for (const input::InputEvent& event : events) {
        count += event.type == type ? 1 : 0;
    }

    return count;
}

input::InputEvent PadState(uint32 buttons, float axis) noexcept {
    input::GamepadSnapshot pad;
    pad.connected = true;
    pad.buttons = buttons;
    pad.axes[0] = axis;
    return input::InputEvent::Gamepad(0, pad);
}

} // namespace

// 열린 동안 키, 글자, 마우스, 손가락은 게임에 가지 않고 패드는 놓은 상태로만 간다. 닫으면 다시
// 게임이다.
TEST(UiWorld_OverlayInputKeepsEventsFromTheGame) {
    OverlayBench bench;
    REQUIRE(bench.StartOverlay());
    bench.RemoveEditor();
    REQUIRE(bench.SetMode(bench.player, InputModeGameOnly{}));
    REQUIRE(bench.viewport.IsCaptured());
    CHECK(bench.SentToGame(input::InputEvent::KeyDown(input::Key::A)) == 1);
    CHECK(bench.SentToGame(input::InputEvent::KeyUp(input::Key::A)) == 1);

    REQUIRE(bench.Open());
    CHECK(bench.viewport.HasOverlayInput());
    CHECK(bench.viewport.BlocksGameInput(bench.player));
    CHECK(!bench.viewport.IsCaptured() && !bench.viewport.IsCursorOverWorld());
    CHECK(bench.host.cursorVisible && !bench.host.mouseLocked && !bench.host.pointerLocked);
    CHECK(bench.SentToGame(input::InputEvent::KeyDown(input::Key::A)) == 0);
    CHECK(bench.SentToGame(input::InputEvent::Text(TypedCharacter)) == 0);
    CHECK(bench.input->GetText() == "z");
    CHECK(bench.SentToGame(input::InputEvent::KeyUp(input::Key::A)) == 0);
    CHECK(bench.SentToGame(input::InputEvent::MouseMove(BlankArea.x, BlankArea.y)) == 0);
    CHECK(bench.SentToGame(input::InputEvent::MouseDown(input::MouseButton::Left, BlankArea.x,
                                                        BlankArea.y)) == 0);
    CHECK(bench.SentToGame(
              input::InputEvent::MouseUp(input::MouseButton::Left, BlankArea.x, BlankArea.y)) == 0);
    CHECK(bench.SentToGame(input::InputEvent::MouseWheel(1.0f)) == 0);
    CHECK(bench.SentToGame(input::InputEvent::TouchBegan(0, BlankArea.x, BlankArea.y)) == 0);
    CHECK(bench.SentToGame(input::InputEvent::TouchEnded(0, BlankArea.x, BlankArea.y)) == 0);
    const uint32 south = 1u << static_cast<uint32>(input::GamepadButton::South);
    CHECK(bench.SentToGame(PadState(south, 0.5f)) == 1);
    CHECK(bench.toGame[0].gamepad.connected && bench.toGame[0].gamepad.buttons == 0);
    CHECK(bench.toGame[0].gamepad.axes[0] == 0.0f);

    // 커서와 capture는 닫을 때의 입력 모드대로다. 층에서 누른 패드 단추는 놓일 때까지 가린다.
    bench.viewport.EndOverlayInput();
    CHECK(!bench.viewport.HasOverlayInput() && bench.viewport.IsCaptured());
    CHECK(!bench.viewport.BlocksGameInput(bench.player));
    CHECK(bench.SentToGame(input::InputEvent::KeyDown(input::Key::A)) == 1);
    CHECK(bench.SentToGame(PadState(south, 0.5f)) == 1);
    CHECK(bench.toGame[0].gamepad.buttons == 0 && bench.toGame[0].gamepad.axes[0] == 0.5f);
    CHECK(bench.SentToGame(PadState(0, 0.0f)) == 1);
    CHECK(bench.SentToGame(PadState(south, 0.0f)) == 1);
    CHECK(bench.toGame[0].gamepad.buttons == south);
}

// 게임이 누르던 키, 마우스 단추, 손가락, 패드는 열자마자 놓이고, 진짜 놓음은 게임에 가지 않는다.
// 누른 채 닫아도 반복은 게임의 새 누름이 되지 않는다.
TEST(UiWorld_OverlayInputReleasesWhatTheGameHolds) {
    OverlayBench bench;
    REQUIRE(bench.StartOverlay());
    bench.RemoveEditor();
    REQUIRE(bench.SetMode(bench.player, InputModeGameOnly{}));
    const uint32 south = 1u << static_cast<uint32>(input::GamepadButton::South);
    const input::InputEvent held[] = {
        input::InputEvent::KeyDown(input::Key::W),
        input::InputEvent::MouseDown(input::MouseButton::Right),
        input::InputEvent::TouchBegan(2, BlankArea.x, BlankArea.y),
        input::InputEvent::TouchMoved(2, BlankArea.x + 5.0f, BlankArea.y), PadState(south, 0.5f)};
    REQUIRE(bench.Filter(held));
    REQUIRE(bench.toGame.Size() == 5);

    REQUIRE(bench.Open());
    // 사건이 없는 프레임에도 놓는다.
    REQUIRE(bench.Filter({}));
    REQUIRE(bench.toGame.Size() == 4);
    CHECK(bench.toGame[0].type == input::InputEventType::KeyUp);
    CHECK(bench.toGame[0].key == input::Key::W);
    CHECK(bench.toGame[1].type == input::InputEventType::MouseUp);
    CHECK(bench.toGame[1].mouseButton == input::MouseButton::Right);
    CHECK(bench.toGame[2].type == input::InputEventType::TouchEnded);
    CHECK(bench.toGame[2].touchIndex == 2 && bench.toGame[2].cancelled);
    CHECK(bench.toGame[2].x == BlankArea.x + 5.0f);
    CHECK(bench.toGame[3].type == input::InputEventType::GamepadState);
    CHECK(bench.toGame[3].gamepad.connected && bench.toGame[3].gamepad.buttons == 0);
    CHECK(bench.toGame[3].gamepad.axes[0] == 0.0f);
    REQUIRE(bench.Filter({}));
    CHECK(bench.toGame.Size() == 0);

    CHECK(bench.SentToGame(input::InputEvent::KeyDown(input::Key::W, true)) == 0);
    bench.viewport.EndOverlayInput();
    CHECK(bench.SentToGame(input::InputEvent::KeyDown(input::Key::W, true)) == 0);
    CHECK(bench.SentToGame(input::InputEvent::KeyUp(input::Key::W)) == 0);
    CHECK(bench.SentToGame(input::InputEvent::MouseUp(input::MouseButton::Right)) == 0);
    CHECK(bench.SentToGame(input::InputEvent::KeyDown(input::Key::W)) == 1);
}

// 사건 묶음 가운데에서 처리기가 층을 열면 그 뒤의 사건부터 막고, 앞에서 누른 키의 놓음은 그보다
// 먼저 간다.
TEST(UiWorld_OverlayInputOpensBetweenEvents) {
    OverlayBench bench;
    REQUIRE(bench.StartOverlay());
    REQUIRE(bench.FocusEditor());
    bool opened = false;
    bench.editor->SetOnTextChanged(Delegate<void(StringView)>::CreateLambda(
        [&bench, &opened](StringView) noexcept { opened = opened || bench.Open().IsOk(); }));
    // 편집 칸은 함수 키를 처리하지 않으므로 게임이 받는다.
    const input::InputEvent events[] = {input::InputEvent::KeyDown(input::Key::F5),
                                        input::InputEvent::Text(TypedCharacter),
                                        input::InputEvent::KeyDown(input::Key::F6)};
    REQUIRE(bench.Filter(events));
    bench.editor->SetOnTextChanged({});
    CHECK(opened);
    REQUIRE(bench.toGame.Size() == 2);
    CHECK(bench.toGame[0].type == input::InputEventType::KeyDown);
    CHECK(bench.toGame[1].type == input::InputEventType::KeyUp);
    CHECK(bench.toGame[1].key == input::Key::F5);
}

// 플레이어가 없어도(월드 전환 중) 층이 입력을 받고 게임에는 가지 않는다.
TEST(UiWorld_OverlayInputWorksWithoutPlayers) {
    OverlayBench bench;
    REQUIRE(bench.StartOverlay());
    const ObjectHandle player = bench.player;
    REQUIRE(bench.client->WithInstance(
        [player](GameInstance& instance) noexcept { return instance.RemoveLocalPlayer(player); }));
    CHECK(bench.SentToGame(input::InputEvent::KeyDown(input::Key::A)) == 1);
    REQUIRE(bench.Open());
    REQUIRE(bench.Send(input::InputEvent::Text(TypedCharacter)));
    CHECK(CountOf(bench.toGame, input::InputEventType::Text) == 0);
    CHECK(CountOf(bench.toGame, input::InputEventType::KeyUp) == 1);
    CHECK(bench.input->GetText() == "z");
    // 짝이 없는 패드도 놓은 상태로만 간다.
    const uint32 south = 1u << static_cast<uint32>(input::GamepadButton::South);
    CHECK(bench.SentToGame(PadState(south, 1.0f)) == 1);
    CHECK(bench.toGame[0].gamepad.buttons == 0 && bench.toGame[0].gamepad.axes[0] == 0.0f);
    bench.viewport.EndOverlayInput();
    CHECK(bench.SentToGame(input::InputEvent::KeyDown(input::Key::B)) == 1);
}

// 게임이 그 사이 편집 칸에 focus를 주거나 입력 모드를 바꿔도 층이 키와 IME를 지킨다. 닫으면 게임의
// 최신 값이 적용되고 그 편집 칸이 IME를 받는다.
TEST(UiWorld_OverlayInputKeepsFocusAndTextInput) {
    OverlayBench bench;
    REQUIRE(bench.StartOverlay());
    REQUIRE(bench.FocusEditor());
    // 게임의 편집 칸이 만들던 글자는 열 때 확정된다.
    bench.editor->BeginComposition();
    bench.editor->SetText(0, 0, Span<const char16_t>(&CommittedCharacter, 1));
    REQUIRE(bench.editor->IsComposing());
    REQUIRE(bench.Open());
    CHECK(!bench.editor->IsComposing() && bench.editor->GetText() == "k");
    CHECK(bench.service->active == bench.input.Get());

    auto user = bench.viewport.PlayerUser(bench.player);
    REQUIRE(user);
    REQUIRE(bench.viewport.App().SetFocus(user.Value(), SharedPtr<ui::Element>{}));
    REQUIRE(bench.viewport.App().SetFocus(user.Value(), bench.editor));
    CHECK(bench.service->active == bench.input.Get());
    REQUIRE(bench.Send(input::InputEvent::TextInputMethod(1)));
    CHECK(bench.input->GetText() == "k" && bench.editor->GetText() == "k");
    REQUIRE(bench.Send(input::InputEvent::Text(TypedCharacter)));
    CHECK(bench.input->GetText() == "kz");

    bench.viewport.EndOverlayInput();
    CHECK(bench.service->active == bench.editor.Get());
    CHECK(bench.viewport.App().GetFocus(user.Value()) == bench.editor);

    // 열린 동안 GameOnly로 바꾸면 capture는 닫은 뒤에 걸린다.
    REQUIRE(bench.Open());
    REQUIRE(bench.SetMode(bench.player, InputModeGameOnly{}));
    REQUIRE(bench.Filter({}));
    CHECK(!bench.viewport.IsCaptured() && bench.host.cursorVisible && !bench.host.mouseLocked);
    bench.viewport.EndOverlayInput();
    CHECK(bench.viewport.IsCaptured() && bench.host.mouseLocked);
    CHECK(!bench.viewport.App().GetFocus(user.Value()));
}

// 빈 자리를 눌러도 글자는 정한 편집 칸에 들어간다. 층이 연 팝업 안의 focus는 되돌리지 않는다.
TEST(UiWorld_OverlayInputReturnsFocusExceptFromPopups) {
    OverlayBench bench;
    REQUIRE(bench.StartOverlay());
    REQUIRE(bench.Open());
    REQUIRE(bench.Send(
        input::InputEvent::MouseDown(input::MouseButton::Left, BlankArea.x, BlankArea.y)));
    REQUIRE(
        bench.Send(input::InputEvent::MouseUp(input::MouseButton::Left, BlankArea.x, BlankArea.y)));
    CHECK(bench.service->active == bench.input.Get());

    REQUIRE(bench.Send(
        input::InputEvent::MouseDown(input::MouseButton::Right, InsideInput.x, InsideInput.y)));
    REQUIRE(bench.Send(
        input::InputEvent::MouseUp(input::MouseButton::Right, InsideInput.x, InsideInput.y)));
    REQUIRE(bench.input->IsContextMenuOpen());
    REQUIRE(bench.Layout());
    REQUIRE(bench.Send(input::InputEvent::MouseMove(BlankArea.x, BlankArea.y)));
    CHECK(bench.input->IsContextMenuOpen());
    REQUIRE(bench.Send(input::InputEvent::KeyDown(input::Key::Escape)));
    CHECK(!bench.input->IsContextMenuOpen());
    REQUIRE(bench.Send(input::InputEvent::Text(TypedCharacter)));
    CHECK(bench.input->GetText() == "z");
}

// 창 focus를 잃으면 게임도 알고, 되찾으면 키가 오기 전에 편집 칸이 다시 IME를 받는다. 영구
// capture는 닫은 뒤에만 걸린다.
TEST(UiWorld_OverlayInputSurvivesWindowFocusLoss) {
    OverlayBench bench;
    REQUIRE(bench.StartOverlay());
    REQUIRE(bench.SetMode(bench.player, InputModeGameOnly{}));
    REQUIRE(bench.Open());
    REQUIRE(bench.Send(input::InputEvent::FocusLost()));
    CHECK(CountOf(bench.toGame, input::InputEventType::FocusLost) == 1);
    CHECK(bench.service->active == nullptr && bench.viewport.HasOverlayInput());
    bench.viewport.SetWindowFocused(true, true);
    CHECK(bench.service->active == bench.input.Get() && !bench.viewport.IsCaptured());
    REQUIRE(bench.Send(input::InputEvent::Text(TypedCharacter)));
    CHECK(bench.input->GetText() == "z" && bench.toGame.Size() == 0);

    // 창 focus 없이 닫으면 capture는 창을 되찾을 때 걸린다.
    REQUIRE(bench.Send(input::InputEvent::FocusLost()));
    bench.viewport.EndOverlayInput();
    CHECK(!bench.viewport.IsCaptured());
    bench.viewport.SetWindowFocused(true, true);
    CHECK(bench.viewport.IsCaptured());
}

// 게임의 편집 칸에 문맥 메뉴가 열려 있으면 포커스는 메뉴에 있다. 그대로 열고 닫아도 만들던 글자가
// 확정되고 텍스트 입력이 그 칸으로 돌아온다.
TEST(UiWorld_OverlayInputReturnsTextInputAfterAContextMenu) {
    OverlayBench bench;
    REQUIRE(bench.StartOverlay());
    REQUIRE(bench.FocusEditor());
    REQUIRE(bench.Send(
        input::InputEvent::MouseDown(input::MouseButton::Right, InsideInput.x, InsideInput.y)));
    REQUIRE(bench.Send(
        input::InputEvent::MouseUp(input::MouseButton::Right, InsideInput.x, InsideInput.y)));
    REQUIRE(bench.editor->IsContextMenuOpen());
    REQUIRE(bench.service->active == bench.editor.Get());

    REQUIRE(bench.Open());
    CHECK(!bench.editor->IsContextMenuOpen());
    CHECK(bench.service->active == bench.input.Get());
    // 열린 동안 게임이 칸의 입력 방법을 바꿔도 층의 텍스트 입력을 빼앗지 않는다.
    bench.editor->SetReadOnly(true);
    bench.editor->SetReadOnly(false);
    CHECK(bench.service->active == bench.input.Get());
    bench.viewport.EndOverlayInput();
    CHECK(bench.service->active == bench.editor.Get());
}

// 열기 전에 누른 수정키를 층에서 놓아도 플레이어의 UI에 눌린 채로 남지 않는다.
TEST(UiWorld_OverlayInputForgetsHeldModifiers) {
    OverlayBench bench;
    REQUIRE(bench.StartOverlay());
    REQUIRE(bench.FocusEditor());
    auto user = bench.viewport.PlayerUser(bench.player);
    REQUIRE(user);
    REQUIRE(bench.Send(input::InputEvent::KeyDown(input::Key::LeftShift)));
    REQUIRE(bench.viewport.App().IsShiftDown(user.Value()));
    REQUIRE(bench.Open());
    REQUIRE(bench.Send(input::InputEvent::KeyUp(input::Key::LeftShift)));
    bench.viewport.EndOverlayInput();
    CHECK(!bench.viewport.App().IsShiftDown(user.Value()));
}

// 게임 UI를 숨겨도 덮는 canvas는 보이고 입력을 받는다.
TEST(UiWorld_OverlayInputStaysVisibleWhenGameUiIsHidden) {
    OverlayBench bench;
    REQUIRE(bench.StartOverlay());
    REQUIRE(bench.viewport.SetPlayerUiHidden(bench.player, true));
    CHECK(bench.viewport.FullScreenLayer()->GetVisibility() == ui::Visibility::Hidden);
    CHECK(bench.viewport.OverlayLayer()->GetVisibility() == ui::Visibility::SelfHitTestInvisible);
    REQUIRE(bench.Layout());
    REQUIRE(bench.Open());
    REQUIRE(bench.Send(input::InputEvent::Text(TypedCharacter)));
    CHECK(bench.input->GetText() == "z");
}

// 잘못된 인자와 두 번 열기는 아무것도 바꾸지 않는다. focus를 받을 수 없으면 연 것을 되돌린다.
TEST(UiWorld_OverlayInputRejectsInvalidRequests) {
    OverlayBench bench;
    GameViewportUi empty(bench.allocator, bench.host);
    REQUIRE(bench.StartOverlay());
    CHECK(empty.OverlayLayer().Get() == nullptr);
    CHECK(empty.BeginOverlayInput(bench.layer, bench.input).Error() == ErrorCode::NotReady);
    empty.EndOverlayInput();

    REQUIRE(bench.FocusEditor());
    CHECK(bench.viewport.BeginOverlayInput({}, bench.input).Error() == ErrorCode::InvalidArgument);
    CHECK(bench.viewport.BeginOverlayInput(bench.layer, {}).Error() == ErrorCode::InvalidArgument);
    // focus가 층 밖이다.
    CHECK(bench.viewport.BeginOverlayInput(bench.layer, bench.editor).Error() ==
          ErrorCode::InvalidArgument);
    bench.input->SetEnabled(false);
    CHECK(!bench.Open());
    CHECK(!bench.viewport.HasOverlayInput() && !bench.viewport.TakeOverlayInputBegan());
    CHECK(bench.service->active == bench.editor.Get());
    bench.input->SetEnabled(true);

    REQUIRE(bench.Open());
    CHECK(bench.Open().Error() == ErrorCode::Busy);
    CHECK(bench.viewport.HasOverlayInput());
    CHECK(bench.viewport.TakeOverlayInputBegan() && !bench.viewport.TakeOverlayInputBegan());
}

// 닫지 않고 층을 떼면 스스로 닫혀 게임이 다시 입력을 받는다.
TEST(UiWorld_OverlayInputEndsWhenItsElementIsGone) {
    OverlayBench bench;
    REQUIRE(bench.StartOverlay());
    REQUIRE(bench.SetMode(bench.player, InputModeGameOnly{}));
    REQUIRE(bench.Open());
    REQUIRE(bench.viewport.OverlayLayer()->RemoveChild(*bench.layer));
    CHECK(bench.viewport.HasOverlayInput());
    bench.viewport.BeginFrame();
    CHECK(!bench.viewport.HasOverlayInput() && bench.viewport.IsCaptured());
    CHECK(bench.SentToGame(input::InputEvent::KeyDown(input::Key::A)) == 1);
}

// 층의 처리기가 키를 받는 중에 닫아도 된다. 그 키의 놓음은 게임에 가지 않는다.
TEST(UiWorld_OverlayInputMayEndInsideItsHandler) {
    OverlayBench bench;
    REQUIRE(bench.StartOverlay());
    REQUIRE(bench.Open());
    bench.input->SetOnTextChanged(Delegate<void(StringView)>::CreateLambda(
        [&bench](StringView) noexcept { bench.viewport.EndOverlayInput(); }));
    const input::InputEvent events[] = {input::InputEvent::KeyDown(input::Key::Z),
                                        input::InputEvent::Text(TypedCharacter),
                                        input::InputEvent::KeyUp(input::Key::Z)};
    REQUIRE(bench.Filter(events));
    bench.input->SetOnTextChanged({});
    CHECK(!bench.viewport.HasOverlayInput());
    CHECK(bench.toGame.Size() == 0);
}

} // namespace rocks::ui_world_game_overlay_input_tests_file
