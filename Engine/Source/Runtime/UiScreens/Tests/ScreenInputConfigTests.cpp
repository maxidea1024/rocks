#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <UiScreens/Screen.generated.h>
#include <UiFramework/Layout/Overlay.h>
#include <UiScreens/ScreenInputRouter.h>

// 화면 입력 설정 적용 시험이다(Docs/Design/UiToolkit 21.3·51.6절 — UE
// UCommonUIActionRouterBase::ApplyUIInputConfig, CommonUIActionRouterBase.cpp 1866–1985행): 설정이
// 바뀔 때만 적용, true를 부른 적 없이 무시 해제 없음, Menu 진입 때 키 풀기 한 번, viewport 쪽
// 설정은 바뀔 때마다 한 번.

namespace rocks::ui {

namespace {

struct RecordingInputHost final : ScreenInputHost {
    void SetIgnoreMoveInput(bool ignore) noexcept override {
        ++moveCalls;
        ignoreMove = ignore;
    }

    void SetIgnoreLookInput(bool ignore) noexcept override {
        ++lookCalls;
        ignoreLook = ignore;
    }

    void ApplyViewportInput(const ScreenInputConfig& config, bool touchDevice) noexcept override {
        ++viewportCalls;
        applied = config;
        touch = touchDevice;
    }

    void FlushPressedKeys() noexcept override {
        ++flushes;
    }

    uint32 moveCalls = 0;
    uint32 lookCalls = 0;
    uint32 viewportCalls = 0;
    uint32 flushes = 0;
    bool ignoreMove = false;
    bool ignoreLook = false;
    bool touch = true;
    ScreenInputConfig applied;
};

// 초점을 받아 패드 키 취소(Application::CancelGamepadKeys) 횟수를 센다.
class InputConfigCancelProbe final : public Element {
    ROCKS_UI_ELEMENT(InputConfigCancelProbe, Element)

public:
    explicit InputConfigCancelProbe(Allocator& allocator) noexcept : Element(allocator) {
    }

    bool SupportsKeyboardFocus() const noexcept override {
        return true;
    }

    void OnKeyCancelled(uint32 userId, input::Key key) noexcept override {
        Element::OnKeyCancelled(userId, key);
        ++cancels;
    }

    uint32 cancels = 0;
};

} // namespace

TEST(UiScreens_InputConfigDefaultsFollowUe) {
    // UE FUIInputConfig 기본 생성자(UIActionRouterTypes.cpp 684–688행, UIActionBindingHandle.h
    // 123·126·145행): Menu·capture 없음·잠금 없음·capture 중 숨김·무시 없음.
    const ScreenInputConfig defaults;
    CHECK(defaults.mode == ScreenInputMode::Menu);
    CHECK(defaults.captureMode == MouseCaptureMode::NoCapture);
    CHECK(defaults.lockMode == MouseLockMode::DoNotLock);
    CHECK(defaults.hideCursorDuringCapture);
    CHECK(!defaults.ignoreMove && !defaults.ignoreLook);
    // 세 인자 생성자(690–704행): 영구 capture면 capture 때 잠금, 아니면 잠금 없음.
    const auto permanent = ScreenInputConfig::WithCapture(
        ScreenInputMode::Game, MouseCaptureMode::CapturePermanently, false);
    CHECK(permanent.mode == ScreenInputMode::Game);
    CHECK(permanent.lockMode == MouseLockMode::LockOnCapture);
    CHECK(!permanent.hideCursorDuringCapture);
    const auto including = ScreenInputConfig::WithCapture(
        ScreenInputMode::Game, MouseCaptureMode::CapturePermanentlyIncludingInitialMouseDown, true);
    CHECK(including.lockMode == MouseLockMode::LockOnCapture);
    const auto duringDown = ScreenInputConfig::WithCapture(
        ScreenInputMode::GameAndMenu, MouseCaptureMode::CaptureDuringMouseDown, true);
    CHECK(duringDown.lockMode == MouseLockMode::DoNotLock);
    CHECK(!IsPermanentCapture(MouseCaptureMode::CaptureDuringMouseDown));
    CHECK(!IsPermanentCapture(MouseCaptureMode::CaptureDuringRightMouseDown));
    CHECK(!IsPermanentCapture(MouseCaptureMode::NoCapture));
}

TEST(UiScreens_InputConfigAppliesOnlyChangesInUeOrder) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    ModuleRegistration modules(types, allocator);
    REQUIRE(RegisterScreenTypes(modules));
    ObjectRegistry objects(allocator, types, {0x534352, 2});
    const auto access = objects.OwnerAccess();
    ObjectAccessScope scope(access);
    Application app(allocator);
    auto stack = SharedPtr<ScreenStack>::TryMake(allocator, objects, 3u);
    auto root = SharedPtr<Overlay>::TryMake(allocator, allocator);
    auto focused = SharedPtr<InputConfigCancelProbe>::TryMake(allocator, allocator);
    REQUIRE(stack && root && focused);
    REQUIRE(root.Value()->TryAddChild(stack.Value()));
    REQUIRE(root.Value()->TryAddChild(focused.Value()));
    app.SetRoot(root.Value());
    ScreenInputRouter router(allocator, app, *stack.Value());
    // 호스트가 없으면 적용하지 않는다.
    CHECK(!router.ApplyInputConfig());

    RecordingInputHost host;
    router.SetInputHost(&host);
    auto menu = stack.Value()->AddScreen(ClassRef<Screen>::Of<Screen>());
    REQUIRE(menu);
    // 기본 화면 설정(Menu, capture 없음, 무시 없음)의 첫 적용이다. 무시는 부른 적이 없으니 해제도
    // 부르지 않고, GameAndMenu에서 Menu로 들어가니 키 풀기가 한 번이다.
    CHECK(router.ApplyInputConfig());
    CHECK(host.moveCalls == 0 && host.lookCalls == 0);
    CHECK(host.flushes == 1);
    CHECK(host.viewportCalls == 1);
    CHECK(host.applied == ScreenInputConfig{});
    CHECK(!host.touch);
    // 같은 설정은 다시 적용하지 않는다(입력 처리 중에도).
    CHECK(!router.ApplyInputConfig());
    (void)router.Route(input::InputEvent::KeyDown(input::Key::A));
    CHECK(host.viewportCalls == 1 && host.flushes == 1);

    // 이동·시선을 무시하는 메뉴다: 무시를 켜고, 이미 Menu라 키 풀기는 없다.
    auto screen = objects.ResolveForWrite<Screen>(access, menu.Value());
    REQUIRE(screen);
    ScreenInputConfig ignoring;
    ignoring.ignoreMove = true;
    ignoring.ignoreLook = true;
    screen.Value().Get().Value()->SetInputConfig(ignoring);
    CHECK(router.ApplyInputConfig());
    CHECK(host.moveCalls == 1 && host.ignoreMove);
    CHECK(host.lookCalls == 1 && host.ignoreLook);
    CHECK(host.flushes == 1);
    CHECK(host.viewportCalls == 2);

    // 영구 capture 게임 화면으로 바꾼다: 무시를 풀고 viewport 쪽 설정을 넘긴다.
    const auto game = ScreenInputConfig::WithCapture(ScreenInputMode::Game,
                                                     MouseCaptureMode::CapturePermanently, true);
    screen.Value().Get().Value()->SetInputConfig(game);
    CHECK(router.ApplyInputConfig());
    CHECK(host.moveCalls == 2 && !host.ignoreMove);
    CHECK(host.lookCalls == 2 && !host.ignoreLook);
    CHECK(host.flushes == 1);
    CHECK(host.viewportCalls == 3 && host.applied == game);

    // 호스트를 바꾸면 이전 설정 없음부터다 — 무시하지 않는 설정이면 무시 해제를 부르지 않는다.
    // 이전 모드는 GameAndMenu로 본다(UE GetActiveInputMode 기본 ECommonInputMode::All —
    // CommonUIActionRouterBase.h 94행): Game을 처음 적용하면 모드가 바뀐 것이므로 눌린 UI 패드
    // 키를 취소한다(Menu가 아니라 키 풀기는 없다).
    REQUIRE(app.SetFocus(3, focused.Value()));
    const uint32 cancelsBefore = focused.Value()->cancels;
    RecordingInputHost fresh;
    router.SetInputHost(&fresh);
    CHECK(router.ApplyInputConfig());
    CHECK(fresh.moveCalls == 0 && fresh.lookCalls == 0);
    CHECK(fresh.flushes == 0);
    CHECK(fresh.viewportCalls == 1 && fresh.applied == game);
    CHECK(focused.Value()->cancels == cancelsBefore + 1);
    // GameAndMenu를 처음 적용하면 모드가 그대로이므로 취소하지 않는다.
    ScreenInputConfig gameAndMenu;
    gameAndMenu.mode = ScreenInputMode::GameAndMenu;
    screen.Value().Get().Value()->SetInputConfig(gameAndMenu);
    RecordingInputHost third;
    router.SetInputHost(&third);
    CHECK(router.ApplyInputConfig());
    CHECK(focused.Value()->cancels == cancelsBefore + 1);
    CHECK(third.flushes == 0);
    // 화면이 없으면 Game 모드의 기본값이다(ScreenContainer::InputConfig — 차단만 풀린다) —
    // GameAndMenu에서 바뀌므로 다시 적용하고 패드 키를 취소한다.
    REQUIRE(stack.Value()->RemoveScreen(menu.Value()));
    CHECK(router.ApplyInputConfig());
    CHECK(focused.Value()->cancels == cancelsBefore + 2);
    CHECK(third.applied.mode == ScreenInputMode::Game);
    CHECK(third.applied.captureMode == MouseCaptureMode::NoCapture);
    CHECK(!router.ApplyInputConfig());
    // 앱이 살아 있을 때 놓아야 해체 통지가 전달된다.
    stack.Value().Reset();
    focused.Value().Reset();
    root.Value().Reset();
    app.Shutdown();
}

} // namespace rocks::ui
