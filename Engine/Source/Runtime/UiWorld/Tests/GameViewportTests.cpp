#include <Core/Memory/SystemAllocator.h>
#include <Gameplay/GameInstance.generated.h>
#include <Gameplay/GameInstance.h>
#include <Gameplay/GameInstanceClient.h>
#include <Gameplay/LocalPlayer.generated.h>
#include <TestSupport/Test.h>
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

    Result<void> LockPointer(float, float) noexcept override {
        pointerLocked = true;
        return Result<void>::Success();
    }

    void UnlockPointer() noexcept override {
        pointerLocked = false;
    }

    bool cursorVisible = true;
    bool mouseLocked = false;
    bool pointerLocked = false;
};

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
        if (auto* subsystem = Subsystem()) {
            subsystem->Detach();
        }

        if (engine) {
            CHECK(engine->Shutdown().IsOk());
        }

        engine.Reset();
        client.Reset();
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

    // 플레이어 layer 왼쪽 위에 UI 대상을 놓고 배치한다.
    Result<SharedPtr<InputTarget>> PlaceTarget(ObjectHandle player) noexcept {
        auto target = SharedPtr<InputTarget>::TryMake(allocator, allocator);
        if (!target) {
            return target;
        }

        ui::CanvasSlot slot;
        slot.offset = Vec4(0.0f, 0.0f, TargetSize, TargetSize);
        if (auto added = viewport.PlayerLayer(player)->TryAddSlot(target.Value(), slot); !added) {
            return Result<SharedPtr<InputTarget>>::Failure(added.Error());
        }

        const Vec2 size(static_cast<float>(ViewportWidth), static_cast<float>(ViewportHeight));
        if (auto laid = viewport.App().PrepareLayout(ui::Geometry::Root(size, {}), 1.0f); !laid) {
            return Result<SharedPtr<InputTarget>>::Failure(laid.Error());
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
};

input::InputEvent MouseEvent(input::InputEventType type, float position,
                             input::MouseButton button = input::MouseButton::Left) noexcept {
    input::InputEvent event;
    event.type = type;
    event.hasPointerPosition = true;
    event.mouseButton = button;
    event.x = position;
    event.y = position;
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

    // 창 focus를 잃으면 영구 capture도 풀린다. 다시 누르면 첫 누름 소비(consumeCaptureMouseDown)다.
    REQUIRE(fixture.SetMode(player, InputModeGameOnly{}));
    viewport.SetWindowFocused(false);
    CHECK(!viewport.IsCaptured());
    viewport.SetWindowFocused(true);
    CHECK(RouteOf(viewport, player, pressOutside) == InputRoute::Consumed);
    CHECK(viewport.IsCaptured());
    REQUIRE(fixture.SetMode(player, InputModeGameOnly{.consumeCaptureMouseDown = false}));
    viewport.SetWindowFocused(false);
    viewport.SetWindowFocused(true);
    CHECK(RouteOf(viewport, player, pressOutside) == InputRoute::ToGame);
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
    fixture.viewport.BeginFrame();
    {
        ObjectAccessScope scope(objects.OwnerAccess());
        REQUIRE(objects.Collect(objects.OwnerAccess()));
        CHECK(!objects.Resolve<ui::UserWidget>(objects.OwnerAccess(), handle));
    }

    REQUIRE(fixture.engine->DestroyWorld(world.Value()));
}
