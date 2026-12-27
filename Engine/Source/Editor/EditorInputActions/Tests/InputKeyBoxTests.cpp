#include "../../../Developer/ToolElements/Tests/ToolElementsTestShaper.h"
#include "../Private/InputKeyBox.h"
#include "../Private/InputKeyIcons.h"
#include "../Private/InputKeyListenButton.h"
#include "../Private/InputKeyPicker.h"
#include "../Private/InputKeyPickerRow.h"
#include "FakeGamepadLink.h"

#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <UiCore/ManualClock.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Controls/ComboButton.h>
#include <UiFramework/Controls/EditableText.h>
#include <UiFramework/Controls/EditableTextBox.h>
#include <UiFramework/Controls/SearchBox.h>
#include <UiFramework/Layout/AnchorCanvas.h>
#include <UiFramework/Layout/Overlay.h>
#include <UiFramework/Lists/TreeView.h>

// 키 고르기 칸의 화면 시험이다(Docs/Design/InputActions 9.5절 — IA6c3): 보이는 이름, 듣기의 시작과
// 끝, 패드, 받은 입력이 다른 요소로 가지 않음, 목록의 분류·검색·Enter, 콜백 안에서 칸을 떼기.
using namespace rocks;
using editor::InputKeyBox;
using editor::InputKeyListenButton;
using editor::InputKeyPicker;
using input::InputEvent;
using input::InputKey;
using input_edit_test::FakeGamepadLink;
using ui::PointerEventType;

namespace input_key_box_tests_file {

namespace {

constexpr Vec2 KeyBoxWindow{500, 700};
constexpr float KeyBoxFontSize = 10.0f;
constexpr uint32 KeyBoxUser = 0;
constexpr double KeyBoxFrameSeconds = 0.02;

struct KeyBoxBench {
    SystemAllocator allocator;
    ui::ManualClock clock;
    ui::Application app{allocator};
    SharedPtr<ui::Overlay> root;
    SharedPtr<ui::AnchorCanvas> canvas;
    SharedPtr<InputKeyBox> box;
    SharedPtr<ui::Button> other;
    SharedPtr<FakeGamepadLink> pads;
    Optional<InputKey> chosen;
    uint32 choices = 0;
    uint32 otherClicks = 0;
    bool removeOnChoice = false;
    bool ready = false;

    KeyBoxBench() noexcept {
        ready = Build();
        CHECK(ready);
    }

    ~KeyBoxBench() noexcept {
        app.SetRoot({});
        app.Shutdown();
    }

    bool Build() noexcept {
        app.SetClock(clock.Function());
        auto shaper = SharedPtr<ui::test::ToolElementsTestShaper>::TryMake(allocator, allocator);
        root = SharedPtr<ui::Overlay>::TryMake(allocator, allocator).Value();
        canvas = SharedPtr<ui::AnchorCanvas>::TryMake(allocator, allocator).Value();
        box = SharedPtr<InputKeyBox>::TryMake(allocator, allocator).Value();
        other = SharedPtr<ui::Button>::TryMake(allocator, allocator).Value();
        pads = SharedPtr<FakeGamepadLink>::TryMake(allocator, allocator).Value();
        pads->pads[0].connected = true;
        other->SetOnClicked(Delegate<void()>::CreateLambda([this]() noexcept { ++otherClicks; }));
        const bool built =
            shaper &&
            box->Initialize({.shaper = shaper.Value(),
                             .fontSize = KeyBoxFontSize,
                             .gamepads = pads,
                             .onChosen = Delegate<void(InputKey)>::CreateLambda(
                                 [this](InputKey key) noexcept { Take(key); })}) &&
            root->TryAddChild(canvas) &&
            canvas->TryAddSlot(box, {.offset = {10, 10, 200, 24}, .alignment = {}}) &&
            canvas->TryAddSlot(other, {.offset = {300, 10, 100, 24}, .alignment = {}});
        app.SetRoot(root);
        return built && Frame();
    }

    void Take(InputKey key) noexcept {
        chosen = key;
        ++choices;
        if (removeOnChoice) {
            CHECK(canvas->RemoveChild(*box));
            box.Reset();
        }
    }

    bool Frame() noexcept {
        clock.Advance(KeyBoxFrameSeconds);
        app.BeginFrame();
        return app.UpdatePaintCache(ui::Geometry::Root(KeyBoxWindow, {}), 1).IsOk();
    }

    bool Pointer(PointerEventType type, Vec2 at, input::MouseButton button) noexcept {
        ui::PointerEvent event{.type = type, .position = at};
        event.userId = KeyBoxUser;
        event.button = button;
        auto routed = app.RoutePointer(event);
        return routed && routed.Value();
    }

    void Click(Vec2 at) noexcept {
        (void)Pointer(PointerEventType::Down, at, input::MouseButton::Left);
        (void)Pointer(PointerEventType::Up, at, input::MouseButton::Left);
        CHECK(Frame());
    }

    bool Touch(PointerEventType type, Vec2 at) noexcept {
        ui::PointerEvent event{.type = type, .position = at};
        event.userId = KeyBoxUser;
        event.source = ui::PointerSource::Touch;
        auto routed = app.RoutePointer(event);
        return routed && routed.Value();
    }

    bool Key(const InputEvent& event) noexcept {
        auto routed = app.RouteKey(KeyBoxUser, event);
        return routed && routed.Value();
    }

    void Press(input::Key key) noexcept {
        (void)Key(InputEvent::KeyDown(key));
        (void)Key(InputEvent::KeyUp(key));
        CHECK(Frame());
    }

    static Vec2 Center(const ui::Element& element) noexcept {
        return element.GetGeometry().render.Apply(element.GetGeometry().size * 0.5f);
    }

    InputKeyListenButton& Listen() noexcept {
        return *box->ListenButton();
    }

    void StartListening() noexcept {
        Click(Center(Listen()));
        CHECK(Listen().IsListening());
    }

    InputKeyPicker* Open() noexcept {
        Click(Center(*box->Combo()));
        CHECK(Frame());
        return box->Picker();
    }

    bool Chose(InputKey key) noexcept {
        const bool same = choices == 1 && chosen.HasValue() && chosen.Value() == key;
        chosen.Reset();
        choices = 0;
        return same;
    }
};

} // namespace

TEST(InputKeyBox_InitializeChecksItsArguments) {
    SystemAllocator allocator;
    auto shaper = SharedPtr<ui::test::ToolElementsTestShaper>::TryMake(allocator, allocator);
    auto box = SharedPtr<InputKeyBox>::TryMake(allocator, allocator);
    REQUIRE(shaper && box);
    CHECK(box.Value()->ShowKey("W").Error() == ErrorCode::NotReady);
    CHECK(box.Value()->ShowMultipleValues().Error() == ErrorCode::NotReady);
    CHECK(box.Value()->Initialize({}).Error() == ErrorCode::InvalidArgument);
    CHECK(box.Value()->Initialize({.shaper = shaper.Value(), .fontSize = KeyBoxFontSize}).Error() ==
          ErrorCode::InvalidArgument);
    const auto ignore = [](InputKey) noexcept {};
    CHECK(box.Value()
              ->Initialize({.shaper = shaper.Value(),
                            .onChosen = Delegate<void(InputKey)>::CreateLambda(ignore)})
              .Error() == ErrorCode::InvalidArgument);
    REQUIRE(box.Value()->Initialize({.shaper = shaper.Value(),
                                     .fontSize = KeyBoxFontSize,
                                     .onChosen = Delegate<void(InputKey)>::CreateLambda(ignore)}));
    CHECK(box.Value()
              ->Initialize({.shaper = shaper.Value(),
                            .fontSize = KeyBoxFontSize,
                            .onChosen = Delegate<void(InputKey)>::CreateLambda(ignore)})
              .Error() == ErrorCode::AlreadyExists);
}

TEST(InputKeyBox_ShowsKnownUnknownAndMixedNames) {
    KeyBoxBench bench;
    REQUIRE(bench.ready);
    CHECK(bench.box->Label()->GetText() == "None");
    REQUIRE(bench.box->ShowKey("SpaceBar"));
    CHECK(bench.box->Label()->GetText() == "Space Bar");
    REQUIRE(bench.box->ShowKey("Vive_Left_Trigger"));
    CHECK(bench.box->Label()->GetText() == "Vive_Left_Trigger");
    REQUIRE(bench.box->ShowMultipleValues());
    CHECK(bench.box->Label()->GetText() == "Multiple Values");
    // 여러 값 다음에 같은 이름을 넣어도 다시 보인다.
    REQUIRE(bench.box->ShowKey("Vive_Left_Trigger"));
    CHECK(bench.box->Label()->GetText() == "Vive_Left_Trigger");
    REQUIRE(bench.box->ShowKey(""));
    CHECK(bench.box->Label()->GetText() == "None" && bench.choices == 0);
}

TEST(InputKeyBox_EveryCategoryButUnboundHasItsIcon) {
    for (uint32 index = 0; index < editor::InputKeyCategoryCount; ++index) {
        const auto category = static_cast<editor::InputKeyCategory>(index);
        const ui::VectorImageKey icon = editor::InputKeyCategoryIcon(category);
        CHECK(icon.IsNull() == (category == editor::InputKeyCategory::Unbound));
        for (uint32 other = 0; other < index; ++other) {
            CHECK(!(icon ==
                    editor::InputKeyCategoryIcon(static_cast<editor::InputKeyCategory>(other))));
        }
    }
}

TEST(InputKeyBox_ListensForOneKey) {
    KeyBoxBench bench;
    REQUIRE(bench.ready);
    bench.StartListening();
    CHECK(bench.pads->open && bench.app.GetFocus(KeyBoxUser).Get() == &bench.Listen());
    // Enter는 단추를 다시 누르지 않고 키가 된다. 되풀이는 삼키고 기다린다.
    CHECK(bench.Key(InputEvent::KeyDown(input::Key::Enter, true)));
    CHECK(bench.Listen().IsListening() && bench.choices == 0);
    bench.Press(input::Key::Enter);
    CHECK(bench.Chose(InputKey::FromKey(input::Key::Enter)));
    CHECK(!bench.Listen().IsListening() && !bench.pads->open);
    // 하나만 받는다.
    (void)bench.Key(InputEvent::KeyDown(input::Key::W));
    CHECK(bench.choices == 0);
    (void)bench.Key(InputEvent::KeyUp(input::Key::W));

    // 키보드로 시작해도 그 Enter는 받지 않는다. Escape도 키다.
    bench.Press(input::Key::Enter);
    REQUIRE(bench.Listen().IsListening() && bench.choices == 0);
    bench.Press(input::Key::Escape);
    CHECK(bench.Chose(InputKey::FromKey(input::Key::Escape)));
}

TEST(InputKeyBox_IgnoresAnotherUser) {
    KeyBoxBench bench;
    REQUIRE(bench.ready);
    bench.StartListening();
    (void)bench.app.RouteKey(KeyBoxUser + 1, InputEvent::KeyDown(input::Key::W));
    CHECK(bench.Listen().IsListening() && bench.choices == 0);
}

// 이미 그 키이면 알리지 않는다. 모르는 이름이나 여러 값이면 늘 알린다.
TEST(InputKeyBox_SkipsTheKeyItShows) {
    KeyBoxBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.box->ShowKey("W"));
    bench.StartListening();
    bench.Press(input::Key::W);
    CHECK(bench.choices == 0 && !bench.Listen().IsListening());
    REQUIRE(bench.box->ShowMultipleValues());
    bench.StartListening();
    bench.Press(input::Key::W);
    CHECK(bench.Chose(InputKey::FromKey(input::Key::W)));
}

// 다른 요소 위의 누름도 키가 되고, 그 요소는 누름과 뗌을 모두 받지 않는다.
TEST(InputKeyBox_TakesMouseButtonsAndTheWheel) {
    KeyBoxBench bench;
    REQUIRE(bench.ready);
    const Vec2 away = KeyBoxBench::Center(*bench.other);
    for (const input::MouseButton button : {input::MouseButton::Left, input::MouseButton::Right}) {
        bench.StartListening();
        CHECK(bench.Pointer(PointerEventType::Down, away, button));
        CHECK(bench.Chose(InputKey::FromMouseButton(button)));
        CHECK(bench.Pointer(PointerEventType::Up, away, button));
        CHECK(bench.otherClicks == 0 && !bench.other->IsPressed());
    }

    // 뗌을 삼킨 뒤에는 보통대로다.
    bench.Click(away);
    CHECK(bench.otherClicks == 1);

    // 단추 위의 오른쪽 버튼은 키다.
    bench.StartListening();
    const Vec2 over = KeyBoxBench::Center(bench.Listen());
    CHECK(bench.Pointer(PointerEventType::Down, over, input::MouseButton::Right));
    CHECK(bench.Chose(InputKey::FromMouseButton(input::MouseButton::Right)));
    CHECK(bench.Pointer(PointerEventType::Up, over, input::MouseButton::Right));

    bench.StartListening();
    ui::PointerEvent wheel{.type = PointerEventType::Wheel, .position = away};
    wheel.wheel = -1.0f;
    CHECK(bench.app.RoutePointer(wheel));
    CHECK(bench.Chose(InputKey::FromMouseAxis(input::MouseAxisKey::MouseWheel)));
}

// 뗌이 오지 않아도(창 밖에서 놓음) 다음 누름은 막지 않는다.
TEST(InputKeyBox_LostReleaseDoesNotSwallowTheNextPress) {
    KeyBoxBench bench;
    REQUIRE(bench.ready);
    const Vec2 away = KeyBoxBench::Center(*bench.other);
    bench.StartListening();
    CHECK(bench.Pointer(PointerEventType::Down, away, input::MouseButton::Left));
    CHECK(bench.choices == 1 && bench.otherClicks == 0);
    bench.Click(away);
    CHECK(bench.otherClicks == 1);
}

TEST(InputKeyBox_PressingAgainStopsListening) {
    KeyBoxBench bench;
    REQUIRE(bench.ready);
    bench.StartListening();
    bench.Click(KeyBoxBench::Center(bench.Listen()));
    CHECK(!bench.Listen().IsListening() && bench.choices == 0 && !bench.pads->open);
    // 그만둔 누름의 뗌이 다시 시작하지 않는다. 다음 누름은 시작한다.
    bench.StartListening();
    bench.Listen().StopListening();
    CHECK(!bench.Listen().IsListening() && !bench.pads->open);
}

TEST(InputKeyBox_LosingFocusStopsListening) {
    KeyBoxBench bench;
    REQUIRE(bench.ready);
    bench.StartListening();
    REQUIRE(bench.app.SetFocus(KeyBoxUser, *bench.other));
    CHECK(!bench.Listen().IsListening() && !bench.pads->open);
    bench.StartListening();
    // 창이 입력을 잃었다.
    bench.app.ResetInput();
    CHECK(!bench.Listen().IsListening() && !bench.pads->open && bench.choices == 0);
}

TEST(InputKeyBox_TouchStopsListeningAndGoesThrough) {
    KeyBoxBench bench;
    REQUIRE(bench.ready);
    bench.StartListening();
    ui::PointerEvent touch{.type = PointerEventType::Down,
                           .position = KeyBoxBench::Center(*bench.other)};
    touch.source = ui::PointerSource::Touch;
    CHECK(bench.app.RoutePointer(touch));
    CHECK(!bench.Listen().IsListening() && bench.choices == 0 && bench.other->IsPressed());
    touch.type = PointerEventType::Up;
    CHECK(bench.app.RoutePointer(touch));
    CHECK(bench.otherClicks == 1);
}

// 듣는 단추 자체를 터치해도 그만둔다. 그 터치의 뗌이 다시 시작하지 않는다.
TEST(InputKeyBox_TouchingTheListenButtonToggles) {
    KeyBoxBench bench;
    REQUIRE(bench.ready);
    const Vec2 over = KeyBoxBench::Center(bench.Listen());
    for (const bool listening : {true, false, true}) {
        CHECK(bench.Touch(PointerEventType::Down, over));
        CHECK(bench.Touch(PointerEventType::Up, over));
        CHECK(bench.Frame());
        CHECK(bench.Listen().IsListening() == listening && bench.pads->open == listening);
    }

    CHECK(bench.choices == 0);
}

// 칸이 읽기 전용이 되면 조상만 꺼진다. 듣던 것을 그만두고 다음 입력을 쓰지 않는다.
TEST(InputKeyBox_DisabledBoxStopsListening) {
    for (const bool framed : {false, true}) {
        KeyBoxBench bench;
        REQUIRE(bench.ready);
        bench.StartListening();
        bench.box->SetEnabled(false);
        if (framed) {
            CHECK(bench.Frame());
            CHECK(!bench.Listen().IsListening() && !bench.pads->open);
        }

        (void)bench.Key(InputEvent::KeyDown(input::Key::W));
        CHECK(bench.choices == 0 && !bench.Listen().IsListening() && !bench.pads->open);
        CHECK(bench.Frame());
        // 다시 켜도 스스로 듣지 않는다.
        bench.box->SetEnabled(true);
        CHECK(bench.Frame());
        bench.Press(input::Key::W);
        CHECK(bench.choices == 0);
    }

    // 패드만 누른 때도 같다.
    KeyBoxBench bench;
    REQUIRE(bench.ready);
    bench.StartListening();
    CHECK(bench.Frame());
    bench.box->SetEnabled(false);
    bench.pads->pads[0].buttons = 1u << static_cast<uint32>(input::GamepadButton::West);
    CHECK(bench.Frame());
    CHECK(bench.choices == 0 && !bench.pads->open);
}

TEST(InputKeyBox_DisabledBoxIgnoresItsOpenMenu) {
    KeyBoxBench bench;
    REQUIRE(bench.ready);
    InputKeyPicker* const picker = bench.Open();
    REQUIRE(picker != nullptr);
    REQUIRE(picker->SetSearchText("escape"));
    bench.box->SetEnabled(false);
    bench.Press(input::Key::Enter);
    CHECK(bench.choices == 0);
}

// 받은 키를 누르고 있어도 되풀이와 뗌이 다른 요소로 가지 않는다. 다음 누름은 그대로 간다.
TEST(InputKeyBox_HeldKeyStaysSwallowed) {
    KeyBoxBench bench;
    REQUIRE(bench.ready);
    bench.StartListening();
    CHECK(bench.Key(InputEvent::KeyDown(input::Key::Tab)));
    CHECK(bench.Chose(InputKey::FromKey(input::Key::Tab)));
    CHECK(bench.Key(InputEvent::KeyDown(input::Key::Tab, true)));
    CHECK(bench.Key(InputEvent::KeyDown(input::Key::Tab, true)));
    CHECK(bench.app.GetFocus(KeyBoxUser).Get() == &bench.Listen());
    CHECK(bench.Key(InputEvent::KeyUp(input::Key::Tab)));
    bench.Press(input::Key::Tab);
    CHECK(bench.app.GetFocus(KeyBoxUser).Get() != &bench.Listen() && bench.choices == 0);

    // 뗌이 오지 않았어도 다음 누름은 막지 않는다.
    bench.StartListening();
    CHECK(bench.Key(InputEvent::KeyDown(input::Key::Tab)));
    CHECK(bench.Chose(InputKey::FromKey(input::Key::Tab)));
    bench.Press(input::Key::Tab);
    CHECK(bench.app.GetFocus(KeyBoxUser).Get() != &bench.Listen() && bench.choices == 0);
}

// 접점은 한 번에 한 곳만 연다. 늦은 쪽은 패드 없이 듣고 먼저 연 쪽을 닫지 않는다.
TEST(InputKeyBox_BusyGamepadsAreLeftAlone) {
    KeyBoxBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.pads->Open());
    bench.StartListening();
    CHECK(bench.Frame());
    bench.Press(input::Key::W);
    CHECK(bench.Chose(InputKey::FromKey(input::Key::W)) && bench.pads->open);
    bench.pads->Close();
}

TEST(InputKeyBox_HearsGamepadsWhileListening) {
    KeyBoxBench bench;
    REQUIRE(bench.ready);
    CHECK(bench.pads->opens == 0);
    bench.StartListening();
    CHECK(bench.Frame() && bench.choices == 0);
    bench.pads->pads[0].buttons = 1u << static_cast<uint32>(input::GamepadButton::West);
    CHECK(bench.Frame());
    CHECK(bench.Chose(InputKey::FromGamepadButton(input::GamepadButton::West)));
    CHECK(!bench.Listen().IsListening() && !bench.pads->open);

    bench.pads->pads[0].buttons = 0;
    bench.StartListening();
    CHECK(bench.Frame());
    bench.pads->pads[0].axes[static_cast<uint32>(input::GamepadAxis::RightTrigger)] = 0.9f;
    CHECK(bench.Frame());
    CHECK(bench.Chose(InputKey::FromGamepadAxis(input::GamepadAxisKey::RightTrigger)));
    CHECK(bench.pads->opens == 2);
}

TEST(InputKeyBox_ListensWithoutGamepadsWhenTheyAreMissing) {
    KeyBoxBench bench;
    REQUIRE(bench.ready);
    bench.pads->openError = ErrorCode::Unsupported;
    bench.StartListening();
    CHECK(bench.Frame() && !bench.pads->open);
    bench.Press(input::Key::Tab);
    CHECK(bench.Chose(InputKey::FromKey(input::Key::Tab)));
}

// 듣는 채로 떼거나 콜백 안에서 떼도 전처리기와 패드가 남지 않는다.
TEST(InputKeyBox_CanBeRemovedWhileListeningOrChoosing) {
    {
        KeyBoxBench bench;
        REQUIRE(bench.ready);
        bench.StartListening();
        CHECK(bench.canvas->RemoveChild(*bench.box));
        bench.box.Reset();
        CHECK(bench.Frame() && !bench.pads->open);
        (void)bench.Key(InputEvent::KeyDown(input::Key::W));
        CHECK(bench.choices == 0);
    }

    for (const bool mouse : {false, true}) {
        KeyBoxBench bench;
        REQUIRE(bench.ready);
        bench.removeOnChoice = true;
        bench.StartListening();
        const Vec2 away = KeyBoxBench::Center(*bench.other);
        if (mouse) {
            CHECK(bench.Pointer(PointerEventType::Down, away, input::MouseButton::Middle));
        } else {
            CHECK(bench.Key(InputEvent::KeyDown(input::Key::W)));
        }

        CHECK(bench.choices == 1 && !bench.box && !bench.pads->open);
        CHECK(bench.Frame());
        bench.Click(away);
        CHECK(bench.otherClicks == 1);
    }

    KeyBoxBench bench;
    REQUIRE(bench.ready);
    bench.removeOnChoice = true;
    REQUIRE(bench.Open() != nullptr);
    REQUIRE(bench.box->Picker()->SetSearchText("escape"));
    bench.Press(input::Key::Enter);
    CHECK(bench.choices == 1 && !bench.box && bench.Frame());
}

TEST(InputKeyBox_MenuShowsCategoriesAndTheCurrentKey) {
    KeyBoxBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.box->ShowKey("LeftMouseButton"));
    InputKeyPicker* const picker = bench.Open();
    REQUIRE(picker != nullptr);
    for (const StringView name : {"Gamepad", "Keyboard", "Mouse", "Touch", "Gesture", "None"}) {
        CHECK(picker->FindRow(name) != nullptr);
    }

    // 지금 키의 분류만 펼쳐져 있다.
    CHECK(picker->FindRow("Left Mouse Button") != nullptr);
    CHECK(picker->FindRow("Space Bar") == nullptr);
    CHECK(picker->SelectedKey().HasValue() &&
          picker->SelectedKey().Value() == InputKey::FromMouseButton(input::MouseButton::Left));

    // 분류를 누르면 접히고 다시 누르면 펴진다. 메뉴는 열린 채다.
    bench.Click(KeyBoxBench::Center(*picker->FindRow("Mouse")));
    CHECK(picker->FindRow("Left Mouse Button") == nullptr && bench.box->Combo()->IsOpen());
    bench.Click(KeyBoxBench::Center(*picker->FindRow("Mouse")));
    REQUIRE(picker->FindRow("Right Mouse Button") != nullptr);

    bench.Click(KeyBoxBench::Center(*picker->FindRow("Right Mouse Button")));
    CHECK(bench.Chose(InputKey::FromMouseButton(input::MouseButton::Right)));
    CHECK(!bench.box->Combo()->IsOpen() && bench.box->Picker() == nullptr);
}

TEST(InputKeyBox_MenuCanClearTheKey) {
    KeyBoxBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.box->ShowKey("NotAKey"));
    InputKeyPicker* const picker = bench.Open();
    REQUIRE(picker != nullptr && picker->FindRow("None") != nullptr);
    CHECK(!picker->SelectedKey().HasValue());
    bench.Click(KeyBoxBench::Center(*picker->FindRow("None")));
    REQUIRE(bench.choices == 1 && bench.chosen.HasValue());
    CHECK(!bench.chosen.Value().IsValid());
}

TEST(InputKeyBox_SearchSelectsTheFirstMatch) {
    KeyBoxBench bench;
    REQUIRE(bench.ready);
    InputKeyPicker* const picker = bench.Open();
    REQUIRE(picker != nullptr);
    // 메뉴를 열면 찾기 칸이 초점을 가진다.
    const SharedPtr<ui::Element> focus = bench.app.GetFocus(KeyBoxUser);
    bool inSearch = false;
    for (const ui::Element* at = focus.Get(); at != nullptr; at = at->Parent()) {
        inSearch = inSearch || at == picker->Search();
    }

    CHECK(inSearch);
    REQUIRE(picker->SetSearchText("left shift"));
    CHECK(bench.Frame() && picker->FindRow("Left Shift") != nullptr);
    CHECK(picker->FindRow("Right Shift") == nullptr && picker->FindRow("Mouse") == nullptr);
    CHECK(picker->SelectedKey().HasValue() &&
          picker->SelectedKey().Value() == InputKey::FromKey(input::Key::LeftShift));

    // 위·아래는 찾은 키 사이만 옮기고 끝에서 멈춘다.
    REQUIRE(picker->SetSearchText("mouse button"));
    CHECK(bench.Frame());
    const Optional<InputKey> first = picker->SelectedKey();
    bench.Press(input::Key::Up);
    CHECK(picker->SelectedKey() == first);
    bench.Press(input::Key::Down);
    CHECK(picker->SelectedKey().HasValue() && !(picker->SelectedKey() == first));
    for (uint32 step = 0; step < input::MouseButtonCount * 2; ++step) {
        bench.Press(input::Key::Down);
    }

    const Optional<InputKey> last = picker->SelectedKey();
    REQUIRE(last.HasValue());
    bench.Press(input::Key::Enter);
    CHECK(bench.Chose(last.Value()) && !bench.box->Combo()->IsOpen());
}

// 찾는 글이 없으면 찾기 칸의 위·아래가 분류도 지나고, 분류에서 Enter는 접거나 편다.
TEST(InputKeyBox_SearchKeysOpenACategory) {
    KeyBoxBench bench;
    REQUIRE(bench.ready);
    InputKeyPicker* const picker = bench.Open();
    REQUIRE(picker != nullptr && picker->SelectedKey().HasValue());
    // 고른 "None"은 맨 끝이다. 아래로는 더 가지 않는다.
    bench.Press(input::Key::Down);
    CHECK(picker->SelectedKey().HasValue());
    bench.Press(input::Key::Up);
    CHECK(!picker->SelectedKey().HasValue());
    const Optional<uint64> category = picker->List()->SelectedKey();
    REQUIRE(category.HasValue() && !picker->List()->IsExpanded(category.Value()));
    bench.Press(input::Key::Enter);
    CHECK(picker->List()->IsExpanded(category.Value()) && bench.choices == 0);
    bench.Press(input::Key::Down);
    REQUIRE(picker->SelectedKey().HasValue());
    CHECK(picker->SelectedKey().Value().IsGesture());
    bench.Press(input::Key::Up);
    bench.Press(input::Key::Enter);
    CHECK(!picker->List()->IsExpanded(category.Value()) && bench.box->Combo()->IsOpen());
}

// 찾는 동안 고른 줄이 없어져도 아래는 분류가 아니라 키를 고른다.
TEST(InputKeyBox_SearchDownSkipsTheFirstCategory) {
    KeyBoxBench bench;
    REQUIRE(bench.ready);
    InputKeyPicker* const picker = bench.Open();
    REQUIRE(picker != nullptr);
    REQUIRE(picker->SetSearchText("mouse button"));
    picker->List()->ClearSelection();
    bench.Press(input::Key::Down);
    REQUIRE(picker->SelectedKey().HasValue());
    CHECK(picker->SelectedKey().Value() == InputKey::FromMouseButton(input::MouseButton::Left));

    // 모두 접혀 고를 키가 없으면 분류에 머물지 않는다.
    picker->List()->ClearSelection();
    picker->List()->CollapseAll();
    CHECK(bench.Frame());
    bench.Press(input::Key::Down);
    CHECK(!picker->List()->SelectedKey().HasValue());
    bench.Press(input::Key::Enter);
    CHECK(bench.choices == 0 && bench.box->Combo()->IsOpen());
}

// 목록이 초점을 가지면 목록의 키로 옮기고 Enter가 고른다.
TEST(InputKeyBox_ListChoosesWithEnter) {
    KeyBoxBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.box->ShowKey("LeftMouseButton"));
    InputKeyPicker* const picker = bench.Open();
    REQUIRE(picker != nullptr);
    REQUIRE(bench.app.SetFocus(KeyBoxUser, *picker->List()));
    bench.Press(input::Key::Enter);
    // 보이던 키라 알리지 않고 닫는다.
    CHECK(bench.choices == 0 && !bench.box->Combo()->IsOpen());
}

TEST(InputKeyBox_SearchWithoutMatchesChoosesNothing) {
    KeyBoxBench bench;
    REQUIRE(bench.ready);
    InputKeyPicker* const picker = bench.Open();
    REQUIRE(picker != nullptr);
    REQUIRE(picker->SetSearchText("no such key"));
    CHECK(bench.Frame() && !picker->SelectedKey().HasValue());
    bench.Press(input::Key::Down);
    bench.Press(input::Key::Enter);
    CHECK(bench.choices == 0);
    REQUIRE(bench.box->Picker() == picker && picker->SetSearchText(""));
    CHECK(bench.Frame() && picker->FindRow("Keyboard") != nullptr);
}

} // namespace input_key_box_tests_file
