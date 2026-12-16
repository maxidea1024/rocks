#include <Core/Memory/SystemAllocator.h>
#include <Gameplay/GameInstance.generated.h>
#include <Gameplay/GameInstance.h>
#include <Gameplay/GameInstanceClient.h>
#include <Gameplay/LocalPlayer.generated.h>
#include <Object/NativeClass.h>
#include <TestSupport/Test.h>
#include <UiWorld/GameViewportDpiScale.h>
#include <UiWorld/GameViewportUiSubsystem.h>
#include <UiWorld/PlayerScreenUi.h>

#include <UiWidget/Core/UserWidget.generated.h>
#include <UiWidget/Core/WidgetTree.generated.h>

// 게임 viewport UI 시험이다(Docs/Design/UiToolkit 51.5절 UG1): 플레이어 layer·Widget 표·소유
// 플레이어 규칙·World 제거·입력 모드(viewport 상태 기계)를 엔진·GameInstance·LocalPlayer와 함께
// 본다.

// 시험 실행기(Programs/FoundationTests/Private/Main.cpp)가 정의한다.
namespace rocks::test {
ModuleLoader& ProcessModules() noexcept;
} // namespace rocks::test

using namespace rocks;

namespace rocks::ui_world_game_viewport_tests_file {
namespace {

constexpr uint32 ViewportWidth = 200;
constexpr uint32 ViewportHeight = 100;
// 시험 대상 Element의 한 변(UI 좌표)이다. 왼쪽 위 모서리에 놓는다.
constexpr float TargetSize = 20.0f;
// 대상 안과 밖의 포인터 위치다.
constexpr float InsideTarget = 5.0f;
constexpr float OutsideTarget = 150.0f;
// Tryout 흐름 시험의 누른 자리다(가운데·OutsideTarget과 다른 값).
constexpr float TryoutPressX = 120.0f;
constexpr float TryoutPressY = 60.0f;

// 창 기능 호출을 기록한다.
class RecordingViewportHost final : public GameViewportHost {
public:
    Result<void> SetCursorVisible(bool visible) noexcept override {
        cursorVisible = visible;
        return Result<void>::Success();
    }

    Result<void> SetMouseLocked(bool locked) noexcept override {
        mouseLocked = locked;
        return Result<void>::Success();
    }

    Result<void> LockPointer(float x, float y) noexcept override {
        pointerLocked = true;
        lockAt = Vec2(x, y);
        return Result<void>::Success();
    }

    void UnlockPointer() noexcept override {
        pointerLocked = false;
    }

    bool cursorVisible = true;
    bool mouseLocked = false;
    bool pointerLocked = false;
    Vec2 lockAt{};
};

// 해체 통지 hook이 다시 붙이려는 시도다(수명 시험 하나 동안만 쓴다).
struct ViewportReentryAttempt {
    GameViewportUiSubsystem* subsystem = nullptr;
    ObjectHandle widget;
    ErrorCode result = ErrorCode::None;
    uint32 attempts = 0;
};

ViewportReentryAttempt viewportReentry;

// World 없이 남는 slot이다(자동 제거 끔).
GameViewportWidgetSlot WorldlessSlot() noexcept {
    GameViewportWidgetSlot slot;
    slot.autoRemoveOnWorldDestroyed = false;
    return slot;
}

// 해체 통지(OnDestruct)에서 viewportReentry의 Widget을 다시 붙이려는 화면이다.
class ReentryProbe final : public ui::UserWidget {
    ROCKS_NATIVE_TYPE(ReentryProbe, rocks::ui::UserWidget, 0xa5a7f5e6119f241cull,
                      0x9760027fce82a4bcull)

public:
    explicit ReentryProbe(Allocator& allocator) noexcept : ui::UserWidget(allocator) {
    }

    void OnDestruct() noexcept override {
        if (viewportReentry.subsystem != nullptr) {
            ++viewportReentry.attempts;
            auto added =
                viewportReentry.subsystem->AddWidget(viewportReentry.widget, WorldlessSlot());
            viewportReentry.result = added ? ErrorCode::None : added.Error();
        }

        ui::UserWidget::OnDestruct();
    }
};

Result<void> RegisterViewportTestTypes(TypeRegistry& types) noexcept {
    auto registered = RegisterNativeClass<ReentryProbe>(types);
    return registered ? Result<void>::Success() : Result<void>::Failure(registered.Error());
}

// focus를 받고 Enter와 누름을 처리하는 UI 대상이다.
class InputTarget final : public ui::Element {
    ROCKS_UI_ELEMENT(InputTarget, ui::Element)

public:
    explicit InputTarget(Allocator& allocator) noexcept : ui::Element(allocator) {
    }

    Vec2 ComputeDesiredSize(float) const noexcept override {
        return {TargetSize, TargetSize};
    }

    bool SupportsKeyboardFocus() const noexcept override {
        return true;
    }

    ui::KeyReply OnKeyEvent(const ui::KeyEvent& key) noexcept override {
        if (key.input.type == input::InputEventType::KeyDown &&
            key.input.key == input::Key::Enter) {
            return ui::KeyReply::Handled();
        }

        return ui::Element::OnKeyEvent(key);
    }

    ui::PointerReply OnPointerEvent(const ui::PointerEvent& event) noexcept override {
        ui::PointerReply reply;
        reply.handled = event.type == ui::PointerEventType::Down;
        return reply;
    }
};

const EngineSubsystemType viewportEngineSubsystems[] = {
    MakeSubsystemType<EngineSubsystem, GameViewportUiSubsystem>("GameViewportUi")};
const LocalPlayerSubsystemType viewportPlayerSubsystems[] = {
    MakeSubsystemType<LocalPlayerSubsystem, PlayerScreenUi>("PlayerScreenUi")};

struct ViewportFixture {
    explicit ViewportFixture(bool withEngineSubsystem = true) noexcept : viewport(allocator, host) {
        game.localPlayerSubsystems = viewportPlayerSubsystems;
        game.defaultMap.name = "Hud";
        config.modules = &test::ProcessModules();
        if (withEngineSubsystem) {
            config.subsystems = viewportEngineSubsystems;
        }

        config.fixedFrameDeltaSeconds = 1.0 / 60.0;
        config.registerTypes = &RegisterViewportTestTypes;
    }

    Result<void> Start() noexcept {
        auto madeClient = UniquePtr<GameInstanceClient>::TryMake(allocator, allocator, game);
        if (!madeClient) {
            return Result<void>::Failure(madeClient.Error());
        }

        client = Move(madeClient.Value());
        config.client = client.Get();
        auto madeEngine = UniquePtr<Engine>::TryMake(allocator, allocator);
        if (!madeEngine) {
            return Result<void>::Failure(madeEngine.Error());
        }

        engine = Move(madeEngine.Value());
        if (auto started = engine->Initialize(config); !started) {
            return started;
        }

        if (auto created = viewport.Create(); !created) {
            return created;
        }

        return viewport.Resize(ViewportWidth, ViewportHeight, 1.0f);
    }

    ~ViewportFixture() {
        if (auto* subsystem = Subsystem(); subsystem != nullptr && detachOnExit) {
            subsystem->Detach();
        }

        ShutdownNow();
        client.Reset();
    }

    // 엔진을 끄고 놓는다(Subsystem Deinitialize가 이때 돈다).
    void ShutdownNow() noexcept {
        if (engine) {
            CHECK(engine->Shutdown().IsOk());
        }

        engine.Reset();
    }

    GameViewportUiSubsystem* Subsystem() const noexcept {
        return engine ? engine->GetSubsystem<GameViewportUiSubsystem>() : nullptr;
    }

    ObjectHandle Player(uint32 index) noexcept {
        auto player = client->WithInstance(
            [index](GameInstance& instance) noexcept { return instance.LocalPlayerAt(index); });
        return player ? player.Value() : ObjectHandle{};
    }

    Result<ObjectHandle> AddPlayer(int32 controllerId) noexcept {
        return client->WithInstance([controllerId](GameInstance& instance) noexcept {
            return instance.CreateLocalPlayer(controllerId);
        });
    }

    Result<void> RemovePlayer(ObjectHandle player) noexcept {
        return client->WithInstance([player](GameInstance& instance) noexcept {
            return instance.RemoveLocalPlayer(player);
        });
    }

    template <class Mode>
    Result<void> SetMode(ObjectHandle player, const Mode& mode) noexcept {
        return client->WithInstance([&](GameInstance& instance) noexcept {
            return instance.WithLocalPlayer(player, [&](LocalPlayer& local) noexcept {
                return local.GetSubsystem<PlayerScreenUi>()->SetInputMode(mode);
            });
        });
    }

    // 엔진 Registry에 빈 UserWidget을 만든다.
    Result<RootRef<ui::UserWidget>> NewScreen() noexcept {
        ObjectRegistry& objects = engine->Objects();
        ObjectAccessScope scope(objects.OwnerAccess());
        return objects.NewObject<ui::UserWidget>(objects.OwnerAccess(),
                                                 GeneratedType<ui::UserWidget>::Id());
    }

    ObjectHandle OwningPlayerOf(ObjectHandle widget) noexcept {
        ObjectRegistry& objects = engine->Objects();
        ObjectAccessScope scope(objects.OwnerAccess());
        auto screen = objects.Resolve<ui::UserWidget>(objects.OwnerAccess(), widget);
        return screen ? screen.Value().Get().Value()->OwningPlayer() : ObjectHandle{};
    }

    Result<void> RemoveFromParent(ObjectHandle widget) noexcept {
        ObjectRegistry& objects = engine->Objects();
        ObjectAccessScope scope(objects.OwnerAccess());
        auto screen = objects.ResolveForWrite<ui::UserWidget>(objects.OwnerAccess(), widget);
        return screen ? screen.Value().Get().Value()->RemoveFromParent(objects)
                      : Result<void>::Failure(screen.Error());
    }

    // 엔진 Registry에 해체 통지 probe를 만든다.
    Result<RootRef<ReentryProbe>> NewProbe() noexcept {
        ObjectRegistry& objects = engine->Objects();
        ObjectAccessScope scope(objects.OwnerAccess());
        return objects.NewObject<ReentryProbe>(objects.OwnerAccess(),
                                               ObjectTypeIdOf<ReentryProbe>());
    }

    ui::ViewportWidgetOwner* ViewportOwnerOf(ObjectHandle widget) noexcept {
        ObjectRegistry& objects = engine->Objects();
        ObjectAccessScope scope(objects.OwnerAccess());
        auto screen = objects.Resolve<ui::UserWidget>(objects.OwnerAccess(), widget);
        return screen ? screen.Value().Get().Value()->ViewportOwner() : nullptr;
    }

    // 플레이어 layer 왼쪽 위(corner가 참이면 오른쪽 아래)에 UI 대상을 놓고 배치한다.
    Result<SharedPtr<InputTarget>> PlaceTarget(ObjectHandle player, bool corner = false) noexcept {
        auto target = SharedPtr<InputTarget>::TryMake(allocator, allocator);
        if (!target) {
            return target;
        }

        ui::CanvasSlot slot;
        slot.offset = Vec4(0.0f, 0.0f, TargetSize, TargetSize);
        if (corner) {
            slot.anchorMin = Vec2(1.0f, 1.0f);
            slot.anchorMax = Vec2(1.0f, 1.0f);
            slot.alignment = Vec2(1.0f, 1.0f);
        }

        if (auto added = viewport.PlayerLayer(player)->TryAddSlot(target.Value(), slot); !added) {
            return Result<SharedPtr<InputTarget>>::Failure(added.Error());
        }

        // 실제 프레임처럼 그리기 캐시까지 갱신한다. 입력은 마지막 그리기의 hit grid로 찾는다(UE
        // Slate hittest grid와 같다) — 배치만 하면 앞서 그린 grid가 남는다.
        const Vec2 size(static_cast<float>(ViewportWidth), static_cast<float>(ViewportHeight));
        if (auto painted = viewport.App().UpdatePaintCache(ui::Geometry::Root(size, {}), 1.0f);
            !painted) {
            return Result<SharedPtr<InputTarget>>::Failure(painted.Error());
        }

        return target;
    }

    SystemAllocator allocator;
    RecordingViewportHost host;
    GameInstanceConfig game;
    EngineConfig config;
    UniquePtr<GameInstanceClient> client;
    UniquePtr<Engine> engine;
    GameViewportUi viewport;
    // 거짓이면 소멸 때 Detach하지 않는다(Subsystem Deinitialize가 떼는지 본다).
    bool detachOnExit = true;
};

input::InputEvent MouseEventAt(input::InputEventType type, Vec2 position,
                               input::MouseButton button = input::MouseButton::Left) noexcept {
    input::InputEvent event;
    event.type = type;
    event.hasPointerPosition = true;
    event.mouseButton = button;
    event.x = position.x;
    event.y = position.y;
    return event;
}

input::InputEvent MouseEvent(input::InputEventType type, float position,
                             input::MouseButton button = input::MouseButton::Left) noexcept {
    return MouseEventAt(type, Vec2(position, position), button);
}

input::InputEvent WindowEvent(input::InputEventType type) noexcept {
    input::InputEvent event;
    event.type = type;
    return event;
}

// 시험 HUD World 설정이다.
WorldCreateDesc HudWorldDesc() noexcept {
    WorldCreateDesc desc;
    desc.name = "HudWorld";
    return desc;
}

InputRoute RouteOf(GameViewportUi& viewport, ObjectHandle player,
                   const input::InputEvent& event) noexcept {
    auto route = viewport.RouteInput(player, event);
    CHECK(route);
    // 실패하면 CHECK가 시험을 실패로 적고, 단언이 기대하지 않는 값을 돌려준다.
    return route ? route.Value() : InputRoute::Consumed;
}

} // namespace
} // namespace rocks::ui_world_game_viewport_tests_file

using namespace rocks::ui_world_game_viewport_tests_file;

// 플레이어마다 layer가 생기고, 플레이어 제거는 그 플레이어의 Widget만 떼고 표에서도 지운다.
// Attach 순서(플레이어가 먼저 있어도 됨)·두 번째 Attach·Detach 뒤 다시 Attach를 본다.
TEST(UiWorld_GameViewportPlayersGetLayersAndLeaveCleanly) {
    ViewportFixture fixture;
    REQUIRE(fixture.Start());
    auto* subsystem = fixture.Subsystem();
    REQUIRE(subsystem != nullptr);
    const ObjectHandle first = fixture.Player(0);
    REQUIRE(!first.IsNull());

    // 첫 LocalPlayer는 Attach 전에 생겼다.
    REQUIRE(subsystem->Attach(fixture.viewport));
    CHECK(fixture.viewport.PlayerLayerCount() == 1);
    CHECK(fixture.viewport.PlayerLayer(first) == fixture.viewport.PlayerLayerAt(0));
    CHECK(subsystem->Attach(fixture.viewport).Error() == ErrorCode::AlreadyExists);
    auto second = fixture.AddPlayer(1);
    REQUIRE(second);
    CHECK(fixture.viewport.PlayerLayerCount() == 2);

    auto world = fixture.engine->CreateWorld(HudWorldDesc());
    REQUIRE(world);
    GameViewportWidgetSlot slot;
    slot.world = world.Value();
    {
        auto mine = fixture.NewScreen();
        auto theirs = fixture.NewScreen();
        auto shared = fixture.NewScreen();
        REQUIRE(mine && theirs && shared);
        REQUIRE(subsystem->AddWidgetForPlayer(mine.Value().Handle(), first, slot));
        REQUIRE(subsystem->AddWidgetForPlayer(theirs.Value().Handle(), second.Value(), slot));
        REQUIRE(subsystem->AddWidget(shared.Value().Handle(), slot));
        CHECK(subsystem->WidgetCount() == 3);
        CHECK(fixture.viewport.FullScreenLayer()->ChildCount() == 1);

        // 두 번째 플레이어를 빼면 그 Widget만 떨어지고 layer도 사라진다.
        REQUIRE(fixture.RemovePlayer(second.Value()));
        CHECK(!subsystem->IsWidgetAdded(theirs.Value().Handle()));
        CHECK(subsystem->IsWidgetAdded(mine.Value().Handle()));
        CHECK(subsystem->WidgetCount() == 2);
        CHECK(fixture.viewport.PlayerLayerCount() == 1);

        // Detach는 모두 떼고 layer를 지운다. 다시 Attach하면 빈 layer부터다.
        subsystem->Detach();
        CHECK(subsystem->WidgetCount() == 0);
        CHECK(fixture.viewport.PlayerLayerCount() == 0);
        CHECK(fixture.viewport.FullScreenLayer()->ChildCount() == 0);
        REQUIRE(subsystem->Attach(fixture.viewport));
        CHECK(fixture.viewport.PlayerLayerCount() == 1);
        CHECK(fixture.viewport.PlayerLayerAt(0)->ChildCount() == 0);
    }

    REQUIRE(fixture.engine->DestroyWorld(world.Value()));
}

// 소유 플레이어 규칙과 직접 RemoveFromParent 뒤의 표, 자동 제거 slot의 world 검사를 본다.
TEST(UiWorld_GameViewportOwnerRulesAndDirectRemoval) {
    ViewportFixture fixture;
    REQUIRE(fixture.Start());
    auto* subsystem = fixture.Subsystem();
    REQUIRE(subsystem->Attach(fixture.viewport));
    const ObjectHandle first = fixture.Player(0);
    auto second = fixture.AddPlayer(1);
    REQUIRE(second);
    auto world = fixture.engine->CreateWorld(HudWorldDesc());
    REQUIRE(world);
    GameViewportWidgetSlot slot;
    slot.world = world.Value();
    {
        auto hud = fixture.NewScreen();
        REQUIRE(hud);
        const ObjectHandle handle = hud.Value().Handle();

        // 자동 제거인데 world가 없으면 거절한다.
        CHECK(subsystem->AddWidget(handle, {}).Error() == ErrorCode::InvalidArgument);

        // 붙이면 소유 플레이어가 정해지고, 다른 플레이어로는 붙일 수 없다.
        REQUIRE(subsystem->AddWidgetForPlayer(handle, first, slot));
        CHECK(fixture.OwningPlayerOf(handle) == first);
        CHECK(subsystem->AddWidget(handle, slot).Error() == ErrorCode::AlreadyExists);

        // 직접 떼도 표가 맞고, 그 뒤 World 제거는 아무것도 하지 않으며 다시 붙일 수 있다.
        REQUIRE(fixture.RemoveFromParent(handle));
        CHECK(!subsystem->IsWidgetAdded(handle));
        CHECK(subsystem->RemoveWidget(handle).Error() == ErrorCode::NotFound);
        CHECK(subsystem->AddWidgetForPlayer(handle, second.Value(), slot).Error() ==
              ErrorCode::InvalidArgument);
        CHECK(!subsystem->IsWidgetAdded(handle));
        REQUIRE(subsystem->AddWidgetForPlayer(handle, first, slot));
        REQUIRE(subsystem->RemoveWidget(handle));
        CHECK(subsystem->WidgetCount() == 0);
    }

    REQUIRE(fixture.engine->DestroyWorld(world.Value()));
}

// World 제거는 자동 제거 slot만 떼고 끈 slot은 남긴다(표의 World 포인터는 지운다). 여러 Widget을
// 떼는 동안 통지가 표를 지워도 모두 떨어진다.
TEST(UiWorld_GameViewportWorldDestroyedRemovesAutoSlots) {
    ViewportFixture fixture;
    REQUIRE(fixture.Start());
    auto* subsystem = fixture.Subsystem();
    REQUIRE(subsystem->Attach(fixture.viewport));
    auto world = fixture.engine->CreateWorld(HudWorldDesc());
    REQUIRE(world);
    {
        auto first = fixture.NewScreen();
        auto second = fixture.NewScreen();
        auto third = fixture.NewScreen();
        auto kept = fixture.NewScreen();
        REQUIRE(first && second && third && kept);
        GameViewportWidgetSlot automatic;
        automatic.world = world.Value();
        GameViewportWidgetSlot manual = automatic;
        manual.autoRemoveOnWorldDestroyed = false;
        REQUIRE(subsystem->AddWidget(first.Value().Handle(), automatic));
        REQUIRE(subsystem->AddWidget(second.Value().Handle(), automatic));
        REQUIRE(
            subsystem->AddWidgetForPlayer(third.Value().Handle(), fixture.Player(0), automatic));
        REQUIRE(subsystem->AddWidget(kept.Value().Handle(), manual));
        REQUIRE(fixture.engine->DestroyWorld(world.Value()));
        CHECK(subsystem->WidgetCount() == 1);
        CHECK(subsystem->IsWidgetAdded(kept.Value().Handle()));
        CHECK(fixture.viewport.FullScreenLayer()->ChildCount() == 1);
        CHECK(fixture.viewport.PlayerLayerAt(0)->ChildCount() == 0);
        REQUIRE(subsystem->RemoveWidget(kept.Value().Handle()));
    }
}

// GameViewportUiSubsystem 없이 PlayerScreenUi만 있으면 첫 LocalPlayer 생성이 NotFound로 실패해
// 엔진 시작이 실패한다.
TEST(UiWorld_GameViewportPlayerUiNeedsEngineSubsystem) {
    ViewportFixture fixture(false);
    auto started = fixture.Start();
    REQUIRE(!started);
    CHECK(started.Error() == ErrorCode::NotFound);
}

// 세 입력 모드의 RouteInput 결과와 capture 상태 기계(가짜 host 호출 기록)를 본다.
TEST(UiWorld_GameViewportInputModesRouteAndCapture) {
    ViewportFixture fixture;
    REQUIRE(fixture.Start());
    auto* subsystem = fixture.Subsystem();
    REQUIRE(subsystem->Attach(fixture.viewport));
    auto& viewport = fixture.viewport;
    auto& host = fixture.host;
    const ObjectHandle player = fixture.Player(0);
    auto target = fixture.PlaceTarget(player);
    REQUIRE(target);
    const auto enter = input::InputEvent::KeyDown(input::Key::Enter);
    const auto unhandledKey = input::InputEvent::KeyDown(input::Key::A);
    const auto pressInside = MouseEvent(input::InputEventType::MouseDown, InsideTarget);
    const auto pressOutside = MouseEvent(input::InputEventType::MouseDown, OutsideTarget);
    const auto releaseOutside = MouseEvent(input::InputEventType::MouseUp, OutsideTarget);
    auto user = viewport.PlayerUser(player);
    REQUIRE(user);

    // 첫 상태는 UE 엔진 기본(첫 누름 포함 영구 capture·capture 때 잠금)이다.
    CHECK(viewport.InputState().captureMode ==
          MouseCaptureMode::CapturePermanentlyIncludingInitialMouseDown);

    // GameAndUi: UI가 처리한 누름은 UI, 처리하지 않은 누름은 게임이고 누르는 동안 capture한다.
    REQUIRE(fixture.SetMode(player, InputModeGameAndUi{}));
    CHECK(RouteOf(viewport, player, pressInside) == InputRoute::ToUi);
    CHECK(!viewport.IsCaptured());
    REQUIRE(viewport.App().SetFocus(user.Value(), target.Value()));
    CHECK(RouteOf(viewport, player, enter) == InputRoute::ToUi);
    CHECK(RouteOf(viewport, player, unhandledKey) == InputRoute::ToGame);
    CHECK(RouteOf(viewport, player, pressOutside) == InputRoute::ToGame);
    CHECK(viewport.IsCaptured() && !host.cursorVisible && !host.mouseLocked);
    // capture 중 포인터는 UI 대상 위에서도 게임이다.
    CHECK(RouteOf(viewport, player, MouseEvent(input::InputEventType::MouseMove, InsideTarget)) ==
          InputRoute::ToGame);
    CHECK(RouteOf(viewport, player, releaseOutside) == InputRoute::ToGame);
    CHECK(!viewport.IsCaptured() && host.cursorVisible);

    // UiOnly: 게임 입력 없음, capture 없음, LockAlways 잠금. focus 대상이 없으면 focus를 유지한다.
    REQUIRE(fixture.SetMode(player, InputModeUiOnly{.lockMode = MouseLockMode::LockAlways}));
    CHECK(host.mouseLocked);
    CHECK(RouteOf(viewport, player, enter) == InputRoute::ToUi);
    CHECK(RouteOf(viewport, player, unhandledKey) == InputRoute::ToUi);
    CHECK(RouteOf(viewport, player, pressOutside) == InputRoute::ToUi);
    CHECK(!viewport.IsCaptured());

    // GameOnly: UI focus를 비우고 바로 영구 capture·상대 이동이다. 키는 게임으로 간다.
    REQUIRE(fixture.SetMode(player, InputModeGameOnly{}));
    CHECK(viewport.IsCaptured() && host.pointerLocked && host.mouseLocked && !host.cursorVisible);
    CHECK(!viewport.App().GetFocus(user.Value()));
    CHECK(RouteOf(viewport, player, enter) == InputRoute::ToGame);
    CHECK(RouteOf(viewport, player, pressInside) == InputRoute::ToGame);

    // GameOnly capture 중 UiOnly로 바꾸면 capture가 풀리고 포인터는 UI다.
    REQUIRE(fixture.SetMode(player, InputModeUiOnly{}));
    CHECK(!viewport.IsCaptured() && !host.pointerLocked && host.cursorVisible);
    CHECK(RouteOf(viewport, player, pressInside) == InputRoute::ToUi);

    // 창 focus를 잃으면 영구 capture도 풀린다. capture 없이 되찾으면(captureAllowed 끔 — 에디터의
    // 키보드 focus) 다시 누를 때 첫 누름 소비(consumeCaptureMouseDown)다.
    REQUIRE(fixture.SetMode(player, InputModeGameOnly{}));
    viewport.SetWindowFocused(false, true);
    CHECK(!viewport.IsCaptured());
    viewport.SetWindowFocused(true, false);
    CHECK(!viewport.IsCaptured());
    CHECK(RouteOf(viewport, player, pressOutside) == InputRoute::Consumed);
    CHECK(viewport.IsCaptured());
    REQUIRE(fixture.SetMode(player, InputModeGameOnly{.consumeCaptureMouseDown = false}));
    viewport.SetWindowFocused(false, true);
    viewport.SetWindowFocused(true, false);
    CHECK(RouteOf(viewport, player, pressOutside) == InputRoute::ToGame);
    CHECK(viewport.IsCaptured());
    // 대상을 떼야 Detach가 layer를 지울 수 있다.
    CHECK(viewport.PlayerLayer(player)->RemoveChild(*target.Value()));
}

// capture 상태 기계 세부(개정 10): 위치를 모르면 가운데 기준점, 커서를 숨기는 GameAndUi capture의
// 상대 이동, 단추 묶음 놓음, 오른쪽 누름 모드, focus 되찾음 capture, 창 사건, 전체 화면 잠금.
TEST(UiWorld_GameViewportCaptureFollowsSceneViewportRules) {
    ViewportFixture fixture;
    REQUIRE(fixture.Start());
    auto* subsystem = fixture.Subsystem();
    REQUIRE(subsystem->Attach(fixture.viewport));
    auto& viewport = fixture.viewport;
    auto& host = fixture.host;
    const ObjectHandle player = fixture.Player(0);
    const Vec2 center(static_cast<float>(ViewportWidth) * 0.5f,
                      static_cast<float>(ViewportHeight) * 0.5f);
    const auto press = [](input::MouseButton button) noexcept {
        return MouseEvent(input::InputEventType::MouseDown, OutsideTarget, button);
    };
    const auto release = [](input::MouseButton button) noexcept {
        return MouseEvent(input::InputEventType::MouseUp, OutsideTarget, button);
    };

    // 포인터를 아직 모르면 GameOnly의 상대 이동 기준점은 viewport 가운데다.
    REQUIRE(fixture.SetMode(player, InputModeGameOnly{}));
    CHECK(viewport.IsCaptured() && host.pointerLocked);
    CHECK(host.lockAt == center);

    // GameAndUi capture는 커서를 숨기면 상대 이동이고 기준점은 누른 자리다.
    REQUIRE(fixture.SetMode(player, InputModeGameAndUi{}));
    CHECK(!viewport.IsCaptured() && !host.pointerLocked);
    CHECK(RouteOf(viewport, player, press(input::MouseButton::Left)) == InputRoute::ToGame);
    CHECK(viewport.IsCaptured() && host.pointerLocked && !host.cursorVisible);
    CHECK(host.lockAt == Vec2(OutsideTarget, OutsideTarget));

    // 왼쪽 → 오른쪽 누름 → 왼쪽 놓음은 capture가 남고, 오른쪽까지 놓아야 풀린다.
    CHECK(RouteOf(viewport, player, press(input::MouseButton::Right)) == InputRoute::ToGame);
    CHECK(RouteOf(viewport, player, release(input::MouseButton::Left)) == InputRoute::ToGame);
    CHECK(viewport.IsCaptured());
    CHECK(RouteOf(viewport, player, release(input::MouseButton::Right)) == InputRoute::ToGame);
    CHECK(!viewport.IsCaptured() && !host.pointerLocked && host.cursorVisible);

    // 커서를 숨기지 않는 GameAndUi capture는 절대 이동이다.
    REQUIRE(fixture.SetMode(player, InputModeGameAndUi{.hideCursorDuringCapture = false}));
    CHECK(RouteOf(viewport, player, press(input::MouseButton::Left)) == InputRoute::ToGame);
    CHECK(viewport.IsCaptured() && !host.pointerLocked && host.cursorVisible);
    CHECK(RouteOf(viewport, player, release(input::MouseButton::Left)) == InputRoute::ToGame);
    CHECK(!viewport.IsCaptured());

    // 창 안 viewport 호스트는 패널 안에서 눌린 단추의 놓음을 패널 밖이어도 넘긴다(개정 11). 그
    // 놓음이 누른 단추 묶음을 비워 뒤의 누름 capture가 놓음에서 풀린다.
    {
        auto target = fixture.PlaceTarget(player);
        REQUIRE(target);
        CHECK(RouteOf(viewport, player,
                      MouseEvent(input::InputEventType::MouseDown, InsideTarget,
                                 input::MouseButton::Right)) == InputRoute::ToUi);
        (void)RouteOf(viewport, player,
                      MouseEventAt(input::InputEventType::MouseUp,
                                   Vec2(static_cast<float>(ViewportWidth) * 2.0f, OutsideTarget),
                                   input::MouseButton::Right));
        CHECK(RouteOf(viewport, player, press(input::MouseButton::Left)) == InputRoute::ToGame);
        CHECK(viewport.IsCaptured());
        CHECK(RouteOf(viewport, player, release(input::MouseButton::Left)) == InputRoute::ToGame);
        CHECK(!viewport.IsCaptured());
        CHECK(viewport.PlayerLayer(player)->RemoveChild(*target.Value()));
    }

    // 오른쪽 누름 동안: 왼쪽 누름은 capture하지 않고, 오른쪽 놓음만 푼다.
    ViewportInputState rightOnly = viewport.InputState();
    rightOnly.captureMode = MouseCaptureMode::CaptureDuringRightMouseDown;
    viewport.SetInputState(rightOnly);
    CHECK(RouteOf(viewport, player, press(input::MouseButton::Left)) == InputRoute::ToGame);
    CHECK(!viewport.IsCaptured());
    CHECK(RouteOf(viewport, player, release(input::MouseButton::Left)) == InputRoute::ToGame);
    CHECK(RouteOf(viewport, player, press(input::MouseButton::Right)) == InputRoute::ToGame);
    CHECK(viewport.IsCaptured());
    CHECK(RouteOf(viewport, player, press(input::MouseButton::Left)) == InputRoute::ToGame);
    CHECK(RouteOf(viewport, player, release(input::MouseButton::Right)) == InputRoute::ToGame);
    CHECK(RouteOf(viewport, player, release(input::MouseButton::Left)) == InputRoute::ToGame);
    CHECK(viewport.IsCaptured());
    CHECK(RouteOf(viewport, player, press(input::MouseButton::Right)) == InputRoute::ToGame);
    CHECK(RouteOf(viewport, player, release(input::MouseButton::Right)) == InputRoute::ToGame);
    CHECK(!viewport.IsCaptured());

    // 영구 모드는 focus를 되찾으면 가운데에서 바로 capture한다. FocusLost 사건도 창 focus를 끈다.
    REQUIRE(fixture.SetMode(player, InputModeGameOnly{}));
    CHECK(RouteOf(viewport, player, WindowEvent(input::InputEventType::FocusLost)) ==
          InputRoute::ToGame);
    CHECK(!viewport.IsCaptured() && !host.pointerLocked);
    viewport.SetWindowFocused(true, true);
    CHECK(viewport.IsCaptured() && host.pointerLocked);
    CHECK(host.lockAt == center);
    // PointerCaptureLost도 capture를 푼다(창 focus는 그대로라 되찾음 capture는 없다).
    CHECK(RouteOf(viewport, player, WindowEvent(input::InputEventType::PointerCaptureLost)) ==
          InputRoute::ToGame);
    CHECK(!viewport.IsCaptured());
    viewport.SetWindowFocused(true, true);
    CHECK(!viewport.IsCaptured());
    // 입력 무시면 되찾아도 capture하지 않는다.
    REQUIRE(fixture.SetMode(player, InputModeUiOnly{}));
    viewport.SetWindowFocused(false, true);
    viewport.SetWindowFocused(true, true);
    CHECK(!viewport.IsCaptured());

    // Tryout 흐름(개정 11): captureAllowed 없이 focus를 되찾은 뒤 그 누름을 보내면 누른 자리에서
    // capture하고 첫 누름을 소비한다.
    REQUIRE(fixture.SetMode(player, InputModeGameOnly{}));
    viewport.SetWindowFocused(false, false);
    viewport.SetWindowFocused(true, false);
    CHECK(!viewport.IsCaptured());
    const Vec2 pressedAt(TryoutPressX, TryoutPressY);
    CHECK(RouteOf(viewport, player, MouseEventAt(input::InputEventType::MouseDown, pressedAt)) ==
          InputRoute::Consumed);
    CHECK(viewport.IsCaptured() && host.pointerLocked);
    CHECK(host.lockAt == pressedAt);

    // LockInFullscreen은 전체 화면일 때만 가둔다.
    ViewportInputState fullscreenLock = viewport.InputState();
    fullscreenLock.lockMode = MouseLockMode::LockInFullscreen;
    viewport.SetInputState(fullscreenLock);
    CHECK(!host.mouseLocked);
    viewport.SetFullscreen(true);
    CHECK(host.mouseLocked);
    viewport.SetFullscreen(false);
    CHECK(!host.mouseLocked);
}

// 수명(개정 10): 해체 통지 hook이 Detach 중 다시 붙이면 Busy이고 끝난 뒤 표와 owner가 빈다. 붙은 채
// 지운 GameViewportUi는 스스로 떨어진다.
TEST(UiWorld_GameViewportDetachBlocksReentryAndViewportSelfDetaches) {
    ViewportFixture fixture;
    REQUIRE(fixture.Start());
    auto* subsystem = fixture.Subsystem();
    REQUIRE(subsystem->Attach(fixture.viewport));
    {
        auto probe = fixture.NewProbe();
        auto other = fixture.NewScreen();
        REQUIRE(probe && other);
        const ObjectHandle probeHandle = probe.Value().Handle();
        const ObjectHandle otherHandle = other.Value().Handle();
        REQUIRE(subsystem->AddWidget(probeHandle, WorldlessSlot()));
        CHECK(fixture.ViewportOwnerOf(probeHandle) == subsystem);

        viewportReentry = ViewportReentryAttempt{subsystem, otherHandle};
        subsystem->Detach();
        const ViewportReentryAttempt attempt = viewportReentry;
        viewportReentry = {};
        CHECK(attempt.attempts == 1);
        CHECK(attempt.result == ErrorCode::Busy);
        CHECK(subsystem->WidgetCount() == 0);
        CHECK(!subsystem->IsWidgetAdded(otherHandle));
        CHECK(fixture.ViewportOwnerOf(probeHandle) == nullptr);
        CHECK(fixture.ViewportOwnerOf(otherHandle) == nullptr);

        // 떼기가 끝난 뒤에는 다시 붙일 수 있다.
        auto extra =
            UniquePtr<GameViewportUi>::TryMake(fixture.allocator, fixture.allocator, fixture.host);
        REQUIRE(extra);
        REQUIRE(extra.Value()->Create());
        REQUIRE(extra.Value()->Resize(ViewportWidth, ViewportHeight, 1.0f));
        REQUIRE(subsystem->Attach(*extra.Value()));
        REQUIRE(subsystem->AddWidget(otherHandle, WorldlessSlot()));
        CHECK(subsystem->Viewport() == extra.Value().Get());

        // 붙은 채 지우면 Error를 남기고 스스로 Detach한다.
        extra.Value().Reset();
        CHECK(subsystem->Viewport() == nullptr);
        CHECK(subsystem->WidgetCount() == 0);
        CHECK(fixture.ViewportOwnerOf(otherHandle) == nullptr);
    }
}

// fixture가 Detach 없이 끝나도 Subsystem Deinitialize가 Widget과 layer를 모두 뗀다.
TEST(UiWorld_GameViewportDeinitializeDetachesWithoutExplicitDetach) {
    ViewportFixture fixture;
    fixture.detachOnExit = false;
    REQUIRE(fixture.Start());
    auto* subsystem = fixture.Subsystem();
    REQUIRE(subsystem->Attach(fixture.viewport));
    {
        auto hud = fixture.NewScreen();
        auto shared = fixture.NewScreen();
        REQUIRE(hud && shared);
        REQUIRE(subsystem->AddWidgetForPlayer(hud.Value().Handle(), fixture.Player(0),
                                              WorldlessSlot()));
        REQUIRE(subsystem->AddWidget(shared.Value().Handle(), WorldlessSlot()));
    }

    CHECK(fixture.viewport.PlayerLayerCount() == 1);
    fixture.ShutdownNow();
    CHECK(fixture.viewport.PlayerLayerCount() == 0);
    CHECK(fixture.viewport.FullScreenLayer()->ChildCount() == 0);
}

// 그리기(개정 10): Record는 viewport 크기의 창 대상 하나를 쌓고, 두 플레이어 layer는 창 전체
// 사각형이다(오른쪽 아래 모서리의 대상이 각 layer에서 포인터를 받는다).
TEST(UiWorld_GameViewportRecordsWindowAndLayersCoverViewport) {
    ViewportFixture fixture;
    REQUIRE(fixture.Start());
    auto* subsystem = fixture.Subsystem();
    REQUIRE(subsystem->Attach(fixture.viewport));
    auto& viewport = fixture.viewport;
    const ObjectHandle first = fixture.Player(0);
    auto second = fixture.AddPlayer(1);
    REQUIRE(second);

    // 먼저 그린 뒤에 놓은 대상도 다음 그리기부터 맞는다(PlaceTarget이 그린다).
    ui::UiDrawBuffer buffer(fixture.allocator);
    const ui::UiWindowSurfaceId window{.handle = {.index = 2, .generation = 1}};
    REQUIRE(viewport.Record(window, buffer));
    REQUIRE(buffer.Targets().Size() == 1);
    CHECK(buffer.Targets()[0].window == window);
    CHECK(buffer.Targets()[0].width == ViewportWidth);
    CHECK(buffer.Targets()[0].height == ViewportHeight);

    REQUIRE(fixture.SetMode(first, InputModeGameAndUi{}));
    const Vec2 corner(static_cast<float>(ViewportWidth) - InsideTarget,
                      static_cast<float>(ViewportHeight) - InsideTarget);
    const auto pressCorner = MouseEventAt(input::InputEventType::MouseDown, corner);
    {
        auto target = fixture.PlaceTarget(first, true);
        REQUIRE(target);
        CHECK(RouteOf(viewport, first, pressCorner) == InputRoute::ToUi);
        CHECK(viewport.PlayerLayer(first)->RemoveChild(*target.Value()));
    }

    {
        auto target = fixture.PlaceTarget(second.Value(), true);
        REQUIRE(target);
        CHECK(RouteOf(viewport, second.Value(), pressCorner) == InputRoute::ToUi);
        CHECK(viewport.PlayerLayer(second.Value())->RemoveChild(*target.Value()));
    }
}

// focus 규칙: UiOnly{focus}로 Widget에 focus를 준 뒤 GameOnly면 키가 게임이고, UiOnly{없음}은 기존
// focus를 유지한다. 두 플레이어가 서로 다른 모드를 부르면 viewport 상태는 마지막이 이기고 focus는
// 각 플레이어 것이다.
TEST(UiWorld_GameViewportFocusIsPerPlayerAndLastModeWins) {
    ViewportFixture fixture;
    REQUIRE(fixture.Start());
    auto* subsystem = fixture.Subsystem();
    REQUIRE(subsystem->Attach(fixture.viewport));
    auto& viewport = fixture.viewport;
    const ObjectHandle first = fixture.Player(0);
    auto second = fixture.AddPlayer(1);
    REQUIRE(second);
    auto world = fixture.engine->CreateWorld(HudWorldDesc());
    REQUIRE(world);
    GameViewportWidgetSlot slot;
    slot.world = world.Value();
    const auto escape = input::InputEvent::KeyDown(input::Key::Escape);
    {
        auto menu = fixture.NewScreen();
        REQUIRE(menu);
        const ObjectHandle handle = menu.Value().Handle();
        {
            ObjectRegistry& objects = fixture.engine->Objects();
            ObjectAccessScope scope(objects.OwnerAccess());
            auto screen = objects.ResolveForWrite<ui::UserWidget>(objects.OwnerAccess(), handle);
            REQUIRE(screen);
            screen.Value().Get().Value()->SetFocusable(true);
        }

        REQUIRE(subsystem->AddWidgetForPlayer(handle, first, slot));
        auto firstUser = viewport.PlayerUser(first);
        auto secondUser = viewport.PlayerUser(second.Value());
        REQUIRE(firstUser && secondUser);

        REQUIRE(fixture.SetMode(first, InputModeUiOnly{.focus = handle}));
        CHECK(viewport.App().GetFocus(firstUser.Value()));
        CHECK(!viewport.App().GetFocus(secondUser.Value()));
        // 다른 플레이어의 GameAndUi가 viewport 상태를 덮지만 첫 플레이어 focus는 그대로다.
        REQUIRE(fixture.SetMode(second.Value(), InputModeGameAndUi{}));
        CHECK(!viewport.InputState().ignoreInput);
        CHECK(viewport.InputState().captureMode == MouseCaptureMode::CaptureDuringMouseDown);
        CHECK(viewport.App().GetFocus(firstUser.Value()));

        // focus 없는 UiOnly는 기존 focus를 유지한다(키는 UI).
        REQUIRE(fixture.SetMode(first, InputModeUiOnly{}));
        CHECK(viewport.App().GetFocus(firstUser.Value()));
        CHECK(RouteOf(viewport, first, escape) == InputRoute::ToUi);

        // GameOnly는 그 플레이어의 UI focus를 비운다 — 키는 게임이다.
        REQUIRE(fixture.SetMode(first, InputModeGameOnly{}));
        CHECK(!viewport.App().GetFocus(firstUser.Value()));
        CHECK(RouteOf(viewport, first, escape) == InputRoute::ToGame);
        REQUIRE(subsystem->RemoveWidget(handle));
    }

    REQUIRE(fixture.engine->DestroyWorld(world.Value()));
}

// 뗀 UserWidget은 해체 통지(OnDestruct) 뒤 수집에서 거두어진다(UV7 GC 결과).
TEST(UiWorld_GameViewportRemovedWidgetIsCollected) {
    ViewportFixture fixture;
    REQUIRE(fixture.Start());
    auto* subsystem = fixture.Subsystem();
    REQUIRE(subsystem->Attach(fixture.viewport));
    auto world = fixture.engine->CreateWorld(HudWorldDesc());
    REQUIRE(world);
    GameViewportWidgetSlot slot;
    slot.world = world.Value();
    ObjectHandle handle;
    {
        auto hud = fixture.NewScreen();
        REQUIRE(hud);
        handle = hud.Value().Handle();
        REQUIRE(subsystem->AddWidget(handle, slot));
    }

    ObjectRegistry& objects = fixture.engine->Objects();
    {
        ObjectAccessScope scope(objects.OwnerAccess());
        REQUIRE(objects.Collect(objects.OwnerAccess()));
        // Element 트리가 붙잡는 동안은 살아 있다.
        CHECK(objects.Resolve<ui::UserWidget>(objects.OwnerAccess(), handle));
    }

    REQUIRE(subsystem->RemoveWidget(handle));
    {
        ObjectAccessScope scope(objects.OwnerAccess());
        REQUIRE(objects.Collect(objects.OwnerAccess()));
        CHECK(!objects.Resolve<ui::UserWidget>(objects.OwnerAccess(), handle));
    }

    REQUIRE(fixture.engine->DestroyWorld(world.Value()));
}

// 창 안 viewport(51.5절): RecordToTexture는 viewport 크기·투명 바탕의 보관 pass 하나를 쌓는다.
// 만들기 전은 NotReady, 빈 대상은 InvalidArgument다.
TEST(UiWorld_GameViewportRecordsIntoTextureForEmbeddedViewport) {
    SystemAllocator allocator;
    RecordingViewportHost host;
    ui::UiDrawBuffer buffer(allocator);
    const ui::UiTextureId target{.index = 3, .generation = 1};
    {
        GameViewportUi unready(allocator, host);
        auto recorded = unready.RecordToTexture(target, buffer);
        REQUIRE(!recorded);
        CHECK(recorded.Error() == ErrorCode::NotReady);
    }

    ViewportFixture fixture;
    REQUIRE(fixture.Start());
    auto empty = fixture.viewport.RecordToTexture({}, buffer);
    REQUIRE(!empty);
    CHECK(empty.Error() == ErrorCode::InvalidArgument);
    CHECK(buffer.PendingPassCount() == 0);

    REQUIRE(fixture.viewport.RecordToTexture(target, buffer));
    REQUIRE(buffer.PendingPassCount() == 1);
    const ui::UiSurfacePass& pass = buffer.Passes()[0];
    CHECK(pass.kind == ui::UiSurfacePassKind::Retained);
    CHECK(pass.target == target);
    CHECK(pass.width == ViewportWidth && pass.height == ViewportHeight);
    CHECK(pass.clear.a == 0.0f);
    CHECK(buffer.Targets().Size() == 0);
}

// UI 배율은 UE 기본 DPI 규칙이다(짧은 변, 곡선 키 사이 선형, 양 끝 밖은 끝값 — 51.5절).
TEST(UiWorld_GameViewportDpiScale) {
    struct Case {
        uint32 width;
        uint32 height;
        float scale;
    };

    constexpr float Tolerance = 1e-4f;
    const Case cases[] = {{854, 480, 0.444f},   {1280, 720, 0.666f}, {1920, 1080, 1.0f},
                          {3840, 2160, 2.0f},   {8640, 15360, 8.0f}, {640, 400, 0.444f},
                          {10000, 12000, 8.0f}, {1080, 1920, 1.0f},  {0, 0, 0.444f}};
    for (const Case& item : cases) {
        const float scale = GameViewportDpiScale(item.width, item.height);
        const float difference = scale > item.scale ? scale - item.scale : item.scale - scale;
        CHECK(difference <= Tolerance);
    }
}
