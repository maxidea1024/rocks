#include "../../InputActions/Tests/InputAssetScene.h"
#include "FixedTextShaper.h"

#include <Config/ConfigContext.h>
#include <Config/Tests/ConfigTestSupport.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Localization/Loc.h>
#include <Gameplay/GameInstance.generated.h>
#include <Gameplay/GameInstance.h>
#include <Gameplay/GameInstanceClient.h>
#include <Gameplay/LocalPlayer.generated.h>
#include <Object/NativeClass.h>
#include <Gameplay/PlayerController.generated.h>
#include <Gameplay/PlayerController.h>
#include <TestSupport/Test.h>
#include <UiScreens/Screen.generated.h>
#include <UiScreens/ScreenActionMetadata.generated.h>
#include <UiScreens/ScreenActionMetadata.h>
#include <UiScreens/ScreenInputDevice.generated.h>
#include <UiScreens/ScreenInputRouter.h>
#include <UiScreens/ScreenStackWidget.generated.h>
#include <UiWidget/Text/TextLabelWidget.generated.h>
#include <UiWidget/Text/TextLabelWidget.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>
#include <UiWorld/BoundActionBarWidget.generated.h>
#include <UiWorld/BoundActionBarWidget.h>
#include <UiWorld/BoundActionButtonWidget.generated.h>
#include <UiWorld/BoundActionButtonWidget.h>
#include <UiWidget/Animation/WidgetAnimation.generated.h>
#include <UiWorld/DebugTextLayer.h>
#include <UiWorld/GameInputFilter.h>
#include <UiWorld/GameUiClock.h>
#include <UiWorld/GameViewportDpiScale.h>
#include <UiWorld/GameViewModelCollection.h>
#include <UiWorld/GameViewportUiSubsystem.h>
#include <UiWorld/InputIconSettings.generated.h>
#include <UiWorld/InputIconSettings.h>
#include <UiWorld/PlayerScreenInfo.h>
#include <UiWorld/PlayerScreenUi.h>

#include <UiWidget/Core/UserWidget.generated.h>
#include <UiWidget/Core/WidgetTree.generated.h>
#include <UiWidget/ViewModel/ViewModelCollection.generated.h>

// 게임 viewport UI 시험이다(Docs/Design/UiToolkit 51.5절 UG1·51.6절 UG2a): 플레이어 layer·Widget
// 테이블·소유 플레이어 규칙·World 제거·입력 모드(viewport 상태 기계), 화면 입력(UI 먼저·메뉴 차단·
// 화면 설정 적용·PC 쪽 Sync·컨테이너 여럿·두 플레이어)을 엔진·GameInstance·LocalPlayer와 함께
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

    Result<void> FocusViewport() noexcept override {
        ++focusRequests;
        return Result<void>::Success();
    }

    Result<void> SetCursorPosition(float x, float y) noexcept override {
        ++cursorMoves;
        cursorAt = Vec2(x, y);
        return Result<void>::Success();
    }

    bool cursorVisible = true;
    bool mouseLocked = false;
    bool pointerLocked = false;
    Vec2 lockAt{};
    uint32 focusRequests = 0;
    uint32 cursorMoves = 0;
    Vec2 cursorAt{};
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
        if (reply.handled) {
            ++presses;
        }

        return reply;
    }

    uint32 presses = 0;
};

// UI 처리기가 다른 플레이어를 지우는 시도다(거르기 시험 하나 동안만 쓴다). 게임처럼 그 플레이어의
// UI(layer의 Element)를 먼저 떼고 지운다.
struct HandlerPlayerRemoval {
    GameInstanceClient* client = nullptr;
    ObjectHandle player;
    SharedPtr<ui::AnchorCanvas> layer;
    ui::Element* detachFirst = nullptr;
    ui::Element* detachSecond = nullptr;
    // 거짓이면 지운 뒤 누름을 처리했다고 답하지 않는다(51.6절 개정 22 — 그래도 UI 몫이다).
    bool reportHandled = true;
    ErrorCode result = ErrorCode::None;
    uint32 calls = 0;
};

HandlerPlayerRemoval handlerRemoval;

// 누름을 받으면 handlerRemoval의 플레이어를 지우는 UI 대상이다(UI 처리기의 GameInstance 빌림).
class PlayerRemovingTarget final : public ui::Element {
    ROCKS_UI_ELEMENT(PlayerRemovingTarget, ui::Element)

public:
    explicit PlayerRemovingTarget(Allocator& allocator) noexcept : ui::Element(allocator) {
    }

    Vec2 ComputeDesiredSize(float) const noexcept override {
        return {TargetSize, TargetSize};
    }

    ui::PointerReply OnPointerEvent(const ui::PointerEvent& event) noexcept override {
        ui::PointerReply reply;
        const bool down = event.type == ui::PointerEventType::Down;
        reply.handled = down && handlerRemoval.reportHandled;
        if (down && handlerRemoval.client != nullptr) {
            ui::Element* const detaches[] = {handlerRemoval.detachFirst,
                                             handlerRemoval.detachSecond};
            for (ui::Element* detach : detaches) {
                if (handlerRemoval.layer && detach != nullptr &&
                    !handlerRemoval.layer->RemoveChild(*detach)) {
                    handlerRemoval.result = ErrorCode::NotFound;
                    return reply;
                }
            }

            ++handlerRemoval.calls;
            const ObjectHandle player = handlerRemoval.player;
            auto removed =
                handlerRemoval.client->WithInstance([player](GameInstance& instance) noexcept {
                    return instance.RemoveLocalPlayer(player);
                });
            handlerRemoval.result = removed ? ErrorCode::None : removed.Error();
        }

        return reply;
    }
};

// 플레이어 layer에 붙인 화면 스택이다(Widget root와 layer에 넣은 Element).
struct PlacedScreenStack {
    RootRef<ui::ScreenStackWidget> widget;
    SharedPtr<ui::Element> element;
};

// 시험 PC의 가짜 handle이다(PlayerScreenUi는 handle로 교체만 본다).
constexpr ObjectHandle FirstControllerHandle{0x5043, 1, 1};
constexpr ObjectHandle SecondControllerHandle{0x5043, 2, 1};
// 스택 컨테이너 Element가 없을 때의 사용자 번호다.
constexpr uint32 NoStackUser = ~uint32{0};

const EngineSubsystemType viewportEngineSubsystems[] = {
    MakeSubsystemType<EngineSubsystem, GameViewportUiSubsystem>("GameViewportUi")};
const LocalPlayerSubsystemType viewportPlayerSubsystems[] = {
    MakeSubsystemType<LocalPlayerSubsystem, PlayerScreenUi>("PlayerScreenUi")};
const GameInstanceSubsystemType viewportGameSubsystems[] = {
    MakeSubsystemType<GameInstanceSubsystem, GameViewModelCollection>("GameViewModelCollection"),
    MakeSubsystemType<GameInstanceSubsystem, GameUiClock>("GameUiClock")};

struct ViewportFixture {
    explicit ViewportFixture(bool withEngineSubsystem = true) noexcept : viewport(allocator, host) {
        game.localPlayerSubsystems = viewportPlayerSubsystems;
        game.subsystems = viewportGameSubsystems;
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

    // widget의 전역 ViewModel 모음 handle이다.
    ObjectHandle ViewModelCollectionOf(ObjectHandle widget) noexcept {
        ObjectRegistry& objects = engine->Objects();
        ObjectAccessScope scope(objects.OwnerAccess());
        auto screen = objects.Resolve<ui::UserWidget>(objects.OwnerAccess(), widget);
        return screen ? screen.Value().Get().Value()->ViewModelCollectionHandle() : ObjectHandle{};
    }

    // GameInstance의 GameViewModelCollection 모음 handle이다.
    ObjectHandle GameCollection() noexcept {
        auto found = client->WithInstance([](GameInstance& instance) noexcept {
            auto* models = instance.GetSubsystem<GameViewModelCollection>();
            return models != nullptr ? models->Collection() : ObjectHandle{};
        });
        return found ? found.Value() : ObjectHandle{};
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

    // 그 플레이어 PC의 이동 무시다(PC를 풀지 못하면 거짓 — CHECK가 실패를 적는다).
    bool ControllerIgnoresMove(ObjectHandle player) noexcept {
        bool ignored = false;
        bool read = false;
        (void)client->WithInstance([&](GameInstance& instance) noexcept {
            ObjectHandle controller;
            (void)instance.WithLocalPlayer(player, [&](LocalPlayer& local) noexcept {
                controller = local.PlayerControllerHandle();
            });
            World* world = instance.CurrentWorld();
            if (world != nullptr && !controller.IsNull()) {
                read = static_cast<bool>(
                    world->With<PlayerController>(controller, [&](PlayerController& pc) noexcept {
                        ignored = pc.IsMoveInputIgnored();
                    }));
            }
        });
        CHECK(read);
        return ignored;
    }

    // PlaceTarget과 같되 다른 플레이어를 지우는 대상이다.
    Result<SharedPtr<PlayerRemovingTarget>> PlaceRemovingTarget(ObjectHandle player) noexcept {
        auto target = SharedPtr<PlayerRemovingTarget>::TryMake(allocator, allocator);
        if (!target) {
            return target;
        }

        ui::CanvasSlot slot;
        slot.offset = Vec4(0.0f, 0.0f, TargetSize, TargetSize);
        if (auto added = viewport.PlayerLayer(player)->TryAddSlot(target.Value(), slot); !added) {
            return Result<SharedPtr<PlayerRemovingTarget>>::Failure(added.Error());
        }

        const Vec2 size(static_cast<float>(ViewportWidth), static_cast<float>(ViewportHeight));
        if (auto painted = viewport.App().UpdatePaintCache(ui::Geometry::Root(size, {}), 1.0f);
            !painted) {
            return Result<SharedPtr<PlayerRemovingTarget>>::Failure(painted.Error());
        }

        return target;
    }

    // 그 플레이어의 PlayerScreenUi다(플레이어가 있는 동안 유효하다).
    PlayerScreenUi* ScreenUi(ObjectHandle player) noexcept {
        PlayerScreenUi* screens = nullptr;
        (void)client->WithInstance([&](GameInstance& instance) noexcept {
            return instance.WithLocalPlayer(player, [&](LocalPlayer& local) noexcept {
                screens = local.GetSubsystem<PlayerScreenUi>();
            });
        });
        return screens;
    }

    // 엔진 Registry에 화면 스택을 만들어 그 플레이어 화면 입력에 layer로 등록하고, Element를
    // 플레이어 layer 전체에 붙여 배치한다(나중에 붙인 것이 위다).
    Result<PlacedScreenStack> PlaceStack(ObjectHandle player, int32 layer) noexcept {
        PlacedScreenStack placed;
        {
            ObjectRegistry& objects = engine->Objects();
            const auto access = objects.OwnerAccess();
            ObjectAccessScope scope(access);
            auto made = objects.NewObject<ui::ScreenStackWidget>(
                access, GeneratedType<ui::ScreenStackWidget>::Id());
            if (!made) {
                return Result<PlacedScreenStack>::Failure(made.Error());
            }

            placed.widget = Move(made.Value());
        }

        if (auto added = ScreenUi(player)->AddScreens(placed.widget.Handle(), layer); !added) {
            return Result<PlacedScreenStack>::Failure(added.Error());
        }

        if (auto attached = AttachStackElement(player, placed); !attached) {
            return Result<PlacedScreenStack>::Failure(attached.Error());
        }

        return Result<PlacedScreenStack>::Success(Move(placed));
    }

    // 스택 Element를 만들어(Unplace 뒤면 새로 만든다) 플레이어 layer 전체에 붙이고 그린다.
    Result<void> AttachStackElement(ObjectHandle player, PlacedScreenStack& stack) noexcept {
        {
            ObjectRegistry& objects = engine->Objects();
            const auto access = objects.OwnerAccess();
            ObjectAccessScope scope(access);
            auto widget =
                objects.ResolveForWrite<ui::ScreenStackWidget>(access, stack.widget.Handle());
            if (!widget) {
                return Result<void>::Failure(widget.Error());
            }

            auto element = widget.Value().Get().Value()->TakeElement(objects);
            if (!element) {
                return Result<void>::Failure(element.Error());
            }

            stack.element = Move(element.Value());
        }

        ui::CanvasSlot slot;
        slot.anchorMin = Vec2(0.0f, 0.0f);
        slot.anchorMax = Vec2(1.0f, 1.0f);
        if (auto added = viewport.PlayerLayer(player)->TryAddSlot(stack.element, slot); !added) {
            return Result<void>::Failure(added.Error());
        }

        const Vec2 size(static_cast<float>(ViewportWidth), static_cast<float>(ViewportHeight));
        auto painted = viewport.App().UpdatePaintCache(ui::Geometry::Root(size, {}), 1.0f);
        return painted ? Result<void>::Success() : Result<void>::Failure(painted.Error());
    }

    // 스택에 화면을 올리고 입력 설정을 준다.
    Result<ObjectHandle> PushScreen(const PlacedScreenStack& stack,
                                    const ui::ScreenInputConfig& config) noexcept {
        ObjectRegistry& objects = engine->Objects();
        const auto access = objects.OwnerAccess();
        ObjectAccessScope scope(access);
        auto widget = objects.ResolveForWrite<ui::ScreenStackWidget>(access, stack.widget.Handle());
        if (!widget) {
            return Result<ObjectHandle>::Failure(widget.Error());
        }

        auto pushed =
            widget.Value().Get().Value()->PushScreen(ClassRef<ui::Screen>::Of<ui::Screen>());
        if (!pushed) {
            return pushed;
        }

        auto screen = objects.ResolveForWrite<ui::Screen>(access, pushed.Value());
        if (!screen) {
            return Result<ObjectHandle>::Failure(screen.Error());
        }

        screen.Value().Get().Value()->SetInputConfig(config);
        return pushed;
    }

    Result<void> SetScreenConfig(ObjectHandle screen,
                                 const ui::ScreenInputConfig& config) noexcept {
        ObjectRegistry& objects = engine->Objects();
        const auto access = objects.OwnerAccess();
        ObjectAccessScope scope(access);
        auto resolved = objects.ResolveForWrite<ui::Screen>(access, screen);
        if (!resolved) {
            return Result<void>::Failure(resolved.Error());
        }

        resolved.Value().Get().Value()->SetInputConfig(config);
        return Result<void>::Success();
    }

    Result<void> PopScreen(const PlacedScreenStack& stack, ObjectHandle screen) noexcept {
        ObjectRegistry& objects = engine->Objects();
        const auto access = objects.OwnerAccess();
        ObjectAccessScope scope(access);
        auto widget = objects.ResolveForWrite<ui::ScreenStackWidget>(access, stack.widget.Handle());
        return widget ? widget.Value().Get().Value()->RemoveScreen(screen)
                      : Result<void>::Failure(widget.Error());
    }

    // 스택 컨테이너가 묶인 UI 사용자 번호다(Element가 없으면 NoStackUser).
    uint32 StackUser(const PlacedScreenStack& stack) noexcept {
        ObjectRegistry& objects = engine->Objects();
        const auto access = objects.OwnerAccess();
        ObjectAccessScope scope(access);
        auto widget = objects.ResolveForWrite<ui::ScreenStackWidget>(access, stack.widget.Handle());
        if (!widget) {
            return NoStackUser;
        }

        auto native = widget.Value().Get().Value()->NativeContainer();
        return native ? native->UserId() : NoStackUser;
    }

    // 스택 Element를 layer에서 떼고(Detach가 layer를 지울 수 있게) 화면을 비운 뒤 Element를 놓는다
    // (UserWidget 트리 제거가 하는 일 — 엔진 종료 때 화면 객체가 남지 않게).
    bool Unplace(ObjectHandle player, const PlacedScreenStack& stack) noexcept {
        return viewport.PlayerLayer(player)->RemoveChild(*stack.element) && ReleaseStack(stack);
    }

    // 스택의 화면을 비우고 Element를 놓는다(layer에서 이미 떨어졌을 때 — 플레이어 제거).
    bool ReleaseStack(const PlacedScreenStack& stack) noexcept {
        ObjectRegistry& objects = engine->Objects();
        const auto access = objects.OwnerAccess();
        ObjectAccessScope scope(access);
        auto widget = objects.ResolveForWrite<ui::ScreenStackWidget>(access, stack.widget.Handle());
        if (!widget || !widget.Value().Get().Value()->ClearScreens()) {
            return false;
        }

        widget.Value().Get().Value()->ReleaseElements();
        return true;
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

// 호스트 입구(PlayerScreenUi::RouteInput — 활성 라우터를 고른 뒤 viewport 라우팅)다.
InputRoute ScreenRouteOf(PlayerScreenUi& screens, const input::InputEvent& event) noexcept {
    auto route = screens.RouteInput(event);
    CHECK(route);
    return route ? route.Value() : InputRoute::Consumed;
}

// 메뉴 설정(UE FUIInputConfig 기본 — Menu·capture 없음)이다.
ui::ScreenInputConfig MenuConfig(bool ignoreGameInput = false) noexcept {
    ui::ScreenInputConfig config;
    config.ignoreMove = ignoreGameInput;
    config.ignoreLook = ignoreGameInput;
    return config;
}

// capture 없는 Game 설정이다(처리하지 않은 입력은 게임).
ui::ScreenInputConfig GameConfig() noexcept {
    ui::ScreenInputConfig config;
    config.mode = ui::ScreenInputMode::Game;
    return config;
}

} // namespace
} // namespace rocks::ui_world_game_viewport_tests_file

using namespace rocks::ui_world_game_viewport_tests_file;

// 플레이어마다 layer가 생기고, 플레이어 제거는 그 플레이어의 Widget만 떼고 테이블에서도 지운다.
// Attach 순서(플레이어가 먼저 있어도 됨)·두 번째 Attach·Detach 뒤 다시 Attach를 본다.
TEST(UiWorld_GameViewportPlayersGetLayersAndLeaveCleanly) {
    ViewportFixture fixture;
    REQUIRE(fixture.Start());
    auto* subsystem = fixture.Subsystem();
    REQUIRE(subsystem != nullptr);
    const ObjectHandle first = fixture.Player(0);
    REQUIRE(!first.IsNull());

    // 게임 화면이 물려주는 전경색은 흰색이다(편집기 창과 달리 테마를 따르지 않는다 — 53.16.2절).
    CHECK((fixture.viewport.App().GetForegroundColor() ==
           ui::ColorRef::Specified(LinearColor{1, 1, 1, 1})));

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

// 소유 플레이어 규칙과 직접 RemoveFromParent 뒤의 테이블, 자동 제거 slot의 world 검사를 본다.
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

        // 직접 떼도 테이블이 맞고, 그 뒤 World 제거는 아무것도 하지 않으며 다시 붙일 수 있다.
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

// GameViewModelCollection은 엔진 Registry에 모음을 만들어 viewport Subsystem에 알리고, 붙는
// 화면에 모음이 없으면 그것을 준다(Docs/Design/UiToolkit 53.5.1절 10항). 이미 모음이 있는 화면은
// 그대로 둔다.
TEST(UiWorld_GameViewportGivesViewModelCollection) {
    ViewportFixture fixture;
    REQUIRE(fixture.Start());
    auto* subsystem = fixture.Subsystem();
    REQUIRE(subsystem->Attach(fixture.viewport));
    const ObjectHandle collection = fixture.GameCollection();
    REQUIRE(!collection.IsNull());
    CHECK(subsystem->ViewModelCollection() == collection);
    auto world = fixture.engine->CreateWorld(HudWorldDesc());
    REQUIRE(world);
    GameViewportWidgetSlot slot;
    slot.world = world.Value();
    {
        auto plain = fixture.NewScreen();
        auto own = fixture.NewScreen();
        REQUIRE(plain && own);
        const ObjectHandle mine = own.Value().Handle();
        {
            ObjectRegistry& objects = fixture.engine->Objects();
            ObjectAccessScope scope(objects.OwnerAccess());
            auto screen = objects.ResolveForWrite<ui::UserWidget>(objects.OwnerAccess(), mine);
            REQUIRE(screen);
            screen.Value().Get().Value()->SetViewModelCollection(plain.Value().Handle());
        }

        REQUIRE(subsystem->AddWidget(plain.Value().Handle(), slot));
        REQUIRE(subsystem->AddWidget(mine, slot));
        CHECK(fixture.ViewModelCollectionOf(plain.Value().Handle()) == collection);
        CHECK(fixture.ViewModelCollectionOf(mine) == plain.Value().Handle());
        subsystem->Detach();
    }

    REQUIRE(fixture.engine->DestroyWorld(world.Value()));
}

// 붙는 화면의 트리에 글꼴 서비스가 없으면 창의 것을 준다(Docs/Design/AudioSystem 3.59.4절). 스스로
// 정한 화면은 그대로 둔다.
TEST(UiWorld_GameViewportGivesTextShaper) {
    ViewportFixture fixture;
    REQUIRE(fixture.Start());
    auto* subsystem = fixture.Subsystem();
    REQUIRE(subsystem->Attach(fixture.viewport));
    auto shared = SharedPtr<ui::FixedTextShaper>::TryMake(fixture.allocator, fixture.allocator);
    auto mine = SharedPtr<ui::FixedTextShaper>::TryMake(fixture.allocator, fixture.allocator);
    REQUIRE(shared && mine);
    subsystem->SetTextShaper(shared.Value());
    auto world = fixture.engine->CreateWorld(HudWorldDesc());
    REQUIRE(world);
    GameViewportWidgetSlot slot;
    slot.world = world.Value();
    {
        auto plain = fixture.NewScreen();
        auto own = fixture.NewScreen();
        REQUIRE(plain && own);
        ObjectRegistry& objects = fixture.engine->Objects();
        const auto access = objects.OwnerAccess();
        const auto treeOf = [&objects, &access](ObjectHandle widget) noexcept {
            auto screen = objects.ResolveForWrite<ui::UserWidget>(access, widget);
            CHECK(screen && screen.Value().Get().Value()->Initialize(objects));
            return screen ? screen.Value().Get().Value()->Tree() : ObjectHandle{};
        };
        const auto shaperOf = [&objects, &access](ObjectHandle tree) noexcept {
            auto widgets = objects.Resolve<ui::WidgetTree>(access, tree);
            return widgets ? widgets.Value().Get().Value()->GetTextShaper().Get() : nullptr;
        };
        ObjectAccessScope scope(access);
        const ObjectHandle ownTree = treeOf(own.Value().Handle());
        {
            auto widgets = objects.ResolveForWrite<ui::WidgetTree>(access, ownTree);
            REQUIRE(widgets);
            widgets.Value().Get().Value()->SetTextShaper(mine.Value());
        }

        REQUIRE(subsystem->AddWidget(plain.Value().Handle(), slot));
        REQUIRE(subsystem->AddWidget(own.Value().Handle(), slot));
        CHECK(shaperOf(treeOf(plain.Value().Handle())) == shared.Value().Get());
        CHECK(shaperOf(ownTree) == mine.Value().Get());
        subsystem->Detach();
    }

    REQUIRE(fixture.engine->DestroyWorld(world.Value()));
}

// GameUiClock은 GameInstance CurrentWorld의 시계를 viewport 창의 Game·GameUndilated UI 시계로
// 건다(Docs/Design/UiToolkit/53-Ut6Completion/53.06-Uh2Design.ko.md 53.6.1절 4항). Game은 pause·
// time scale을 따르고 GameUndilated는 pause만 따른다. GameInstance를 거두면 두 소스가 빠져 재생이
// Failed로 끝난다.
TEST(UiWorld_GameUiClockDrivesViewportAnimations) {
    ViewportFixture fixture;
    REQUIRE(fixture.Start());
    auto* subsystem = fixture.Subsystem();
    GameInstance* instance = subsystem->ClockInstance();
    REQUIRE(instance != nullptr);
    World* world = instance->CurrentWorld();
    REQUIRE(world != nullptr);
    REQUIRE(subsystem->Attach(fixture.viewport));
    GameViewportWidgetSlot slot;
    slot.world = world;
    auto hud = fixture.NewScreen();
    REQUIRE(hud);
    REQUIRE(subsystem->AddWidget(hud.Value().Handle(), slot));

    ObjectRegistry& objects = fixture.engine->Objects();
    const auto access = objects.OwnerAccess();
    Array<RootRef<ui::WidgetAnimation>> clips(fixture.allocator);
    auto play = [&](ui::WidgetAnimationClock clock,
                    ui::WidgetAnimationEnd& ended) noexcept -> SharedPtr<ui::UserWidgetAnimation> {
        ObjectAccessScope scope(access);
        auto made = objects.NewObject<ui::WidgetAnimation>(
            access, GeneratedType<ui::WidgetAnimation>::Id());
        if (!made) {
            return {};
        }

        auto clip = objects.ResolveForWrite<ui::WidgetAnimation>(access, made.Value().Handle());
        TangentCurve curve(fixture.allocator);
        if (!clip || !curve.TryAddKey(0, 0) || !curve.TryAddKey(10, 1)) {
            return {};
        }

        auto* definition = clip.Value().Get().Value();
        if (!definition->SetTrack({}, ui::WidgetAnimationChannel::Opacity, curve) ||
            !definition->SetDuration(10) || !definition->SetClock(clock)) {
            return {};
        }

        auto screen = objects.ResolveForWrite<ui::UserWidget>(access, hud.Value().Handle());
        if (!screen) {
            return {};
        }

        ui::WidgetAnimationPlayback options;
        options.onEnded = Delegate<void(ui::WidgetAnimationEnd)>::CreateLambda(
            [&ended](ui::WidgetAnimationEnd why) noexcept { ended = why; });
        auto player =
            screen.Value().Get().Value()->PlayAnimation(objects, *definition, Move(options));
        if (!player || !clips.TryPushBack(Move(made.Value()))) {
            return {};
        }

        return player.Value();
    };
    ui::WidgetAnimationEnd gameEnd = ui::WidgetAnimationEnd::Finished;
    ui::WidgetAnimationEnd undilatedEnd = ui::WidgetAnimationEnd::Finished;
    auto game = play(ui::WidgetAnimationClock::Game, gameEnd);
    auto undilated = play(ui::WidgetAnimationClock::GameUndilated, undilatedEnd);
    REQUIRE(game && undilated);

    const Vec2 size(static_cast<float>(ViewportWidth), static_cast<float>(ViewportHeight));
    auto uiFrame = [&fixture, size]() noexcept {
        fixture.viewport.App().BeginFrame();
        return fixture.viewport.App().UpdatePaintCache(ui::Geometry::Root(size, {}), 1.0f).IsOk();
    };
    auto near = [](float value, double expected) noexcept {
        return math::Abs(static_cast<double>(value) - expected) < 1e-4;
    };
    GameClock& clock = world->Clock();
    // 세계 시계를 delta만큼 진행하고 게임·unscaled 증가분을 잰다.
    double gameSum = 0, undilatedSum = 0;
    auto advance = [&clock](double delta, double& gameDelta, double& unscaledDelta) noexcept {
        const double game0 = clock.GameTimeSeconds();
        const double unscaled0 = clock.UnscaledTimeSeconds();
        const bool advanced = clock.Advance(delta).IsOk();
        gameDelta = clock.GameTimeSeconds() - game0;
        unscaledDelta = clock.UnscaledTimeSeconds() - unscaled0;
        return advanced;
    };

    double gameDelta = 0, unscaledDelta = 0;
    REQUIRE(advance(0.05, gameDelta, unscaledDelta));
    CHECK(gameDelta > 0);
    REQUIRE(uiFrame());
    gameSum += gameDelta;
    undilatedSum += unscaledDelta;
    CHECK(near(game->CurrentTime(), gameSum));
    CHECK(near(undilated->CurrentTime(), undilatedSum));

    // time scale 0.5: Game만 느려진다.
    REQUIRE(clock.SetTimeScale(0.5));
    REQUIRE(advance(0.05, gameDelta, unscaledDelta));
    CHECK(gameDelta > 0 && gameDelta < unscaledDelta);
    REQUIRE(uiFrame());
    gameSum += gameDelta;
    undilatedSum += unscaledDelta;
    CHECK(near(game->CurrentTime(), gameSum));
    CHECK(near(undilated->CurrentTime(), undilatedSum));

    // 게임 pause: 둘 다 멈춘다(GameUndilated도 pause는 따른다).
    world->SetPaused(true);
    REQUIRE(advance(0.05, gameDelta, unscaledDelta));
    REQUIRE(uiFrame());
    CHECK(near(game->CurrentTime(), gameSum));
    CHECK(near(undilated->CurrentTime(), undilatedSum));
    world->SetPaused(false);
    REQUIRE(clock.SetTimeScale(1));

    // GameInstance를 거두면 소스가 빠져 다음 프레임에 Failed로 끝난다.
    subsystem->SetClockInstance(nullptr);
    REQUIRE(uiFrame());
    CHECK(game->Status() == ui::WidgetAnimationStatus::Ended);
    CHECK(undilated->Status() == ui::WidgetAnimationStatus::Ended);
    CHECK(gameEnd == ui::WidgetAnimationEnd::Failed);
    CHECK(undilatedEnd == ui::WidgetAnimationEnd::Failed);
    subsystem->SetClockInstance(instance);
}

// World 제거는 자동 제거 slot만 떼고 끈 slot은 남긴다(테이블의 World 포인터는 지운다). 여러
// Widget을 떼는 동안 통지가 테이블을 지워도 모두 떨어진다.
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
          ui::MouseCaptureMode::CapturePermanentlyIncludingInitialMouseDown);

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
    REQUIRE(fixture.SetMode(player, InputModeUiOnly{.lockMode = ui::MouseLockMode::LockAlways}));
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

    // 커서를 숨기지 않는 GameAndUi capture는 PC가 커서를 보이면 절대 이동이다(SceneViewport.cpp
    // 753–754행). PC가 없으면 capture는 숨김으로 본다 — 상대 이동이다.
    REQUIRE(fixture.SetMode(player, InputModeGameAndUi{.hideCursorDuringCapture = false}));
    CHECK(RouteOf(viewport, player, press(input::MouseButton::Left)) == InputRoute::ToGame);
    CHECK(viewport.IsCaptured() && host.pointerLocked && !host.cursorVisible);
    CHECK(RouteOf(viewport, player, release(input::MouseButton::Left)) == InputRoute::ToGame);
    CHECK(!viewport.IsCaptured());
    REQUIRE(viewport.SetPlayerCursor(player, true, true));
    CHECK(RouteOf(viewport, player, press(input::MouseButton::Left)) == InputRoute::ToGame);
    CHECK(viewport.IsCaptured() && !host.pointerLocked && host.cursorVisible);
    CHECK(RouteOf(viewport, player, release(input::MouseButton::Left)) == InputRoute::ToGame);
    CHECK(!viewport.IsCaptured());
    // PC가 커서를 숨기면 capture한 viewport의 커서는 숨고(GetCursor None) 상대 이동이며, 놓아도
    // 커서가 보이지 않으니 누르는 동안 모드만 푼다.
    REQUIRE(viewport.SetPlayerCursor(player, true, false));
    CHECK(RouteOf(viewport, player, press(input::MouseButton::Left)) == InputRoute::ToGame);
    CHECK(viewport.IsCaptured() && host.pointerLocked && !host.cursorVisible);
    CHECK(RouteOf(viewport, player, release(input::MouseButton::Left)) == InputRoute::ToGame);
    CHECK(!viewport.IsCaptured() && !host.cursorVisible);
    REQUIRE(viewport.SetPlayerCursor(player, false, false));
    CHECK(host.cursorVisible);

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

    // 오른쪽 누름 동안: 왼쪽 누름은 capture하지 않고, 오른쪽 놓음만 푼다. 모드 규칙만 보도록 PC가
    // 커서를 숨긴다(커서가 보이면 모든 단추를 놓을 때 모드와 상관없이 푼다 — SceneViewport.cpp
    // 822–826행).
    REQUIRE(viewport.SetPlayerCursor(player, true, false));
    ViewportInputState rightOnly = viewport.InputState();
    rightOnly.captureMode = ui::MouseCaptureMode::CaptureDuringRightMouseDown;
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
    // 커서가 보이면(PC 없음 — GetCursor 기본) 같은 순서의 왼쪽 놓음이 모든 단추를 놓아 푼다.
    REQUIRE(viewport.SetPlayerCursor(player, false, false));
    CHECK(RouteOf(viewport, player, press(input::MouseButton::Right)) == InputRoute::ToGame);
    CHECK(RouteOf(viewport, player, press(input::MouseButton::Left)) == InputRoute::ToGame);
    CHECK(RouteOf(viewport, player, release(input::MouseButton::Right)) == InputRoute::ToGame);
    CHECK(viewport.IsCaptured());
    CHECK(RouteOf(viewport, player, release(input::MouseButton::Left)) == InputRoute::ToGame);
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

    // LockInFullscreen은 capture 중이면 창 모드여도 가두고(UE LockDuringCapture), capture가 없으면
    // 전체 화면일 때만 가둔다(ShouldAlwaysLockMouse).
    ViewportInputState fullscreenLock = viewport.InputState();
    fullscreenLock.lockMode = ui::MouseLockMode::LockInFullscreen;
    viewport.SetInputState(fullscreenLock);
    CHECK(viewport.IsCaptured() && host.mouseLocked);
    viewport.ReleaseCapture();
    CHECK(!host.mouseLocked);
    viewport.SetFullscreen(true);
    CHECK(host.mouseLocked);
    viewport.SetFullscreen(false);
    CHECK(!host.mouseLocked);
}

// 수명(개정 10): 해체 통지 hook이 Detach 중 다시 붙이면 Busy이고 끝난 뒤 테이블과 owner가 빈다.
// 붙은 채 지운 GameViewportUi는 스스로 떨어진다.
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
        CHECK(viewport.InputState().captureMode == ui::MouseCaptureMode::CaptureDuringMouseDown);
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

// UG2a 6항: UI가 먼저 받는다 — 메뉴 화면이 위에 있어도 화면 밖 HUD 버튼은 클릭을 받고, 메뉴는
// 처리하지 않은 키·포인터를 게임에 주지 않는다(capture 중 포인터도). Game 화면은 처리하지 않은
// 입력을 게임에 준다.
TEST(UiWorld_PlayerScreensRouteUiFirstAndMenuBlocks) {
    ViewportFixture fixture;
    REQUIRE(fixture.Start());
    auto* subsystem = fixture.Subsystem();
    REQUIRE(subsystem->Attach(fixture.viewport));
    auto& viewport = fixture.viewport;
    const ObjectHandle player = fixture.Player(0);
    PlayerScreenUi* screens = fixture.ScreenUi(player);
    REQUIRE(screens != nullptr);
    auto hud = fixture.PlaceTarget(player);
    REQUIRE(hud);
    auto stack = fixture.PlaceStack(player, 0);
    REQUIRE(stack);
    const auto unhandledKey = input::InputEvent::KeyDown(input::Key::A);
    const auto pressHud = MouseEvent(input::InputEventType::MouseDown, InsideTarget);
    const auto releaseHud = MouseEvent(input::InputEventType::MouseUp, InsideTarget);
    const auto pressOutside = MouseEvent(input::InputEventType::MouseDown, OutsideTarget);
    const auto releaseOutside = MouseEvent(input::InputEventType::MouseUp, OutsideTarget);
    // 첫 고르기 전에는 라우터가 없다 — 컨테이너 Element가 생긴 뒤 첫 고르기에서 만든다.
    CHECK(screens->ActiveRouter() == nullptr);

    auto menu = fixture.PushScreen(stack.Value(), MenuConfig());
    REQUIRE(menu);
    CHECK(ScreenRouteOf(*screens, pressHud) == InputRoute::ToUi);
    CHECK(hud.Value()->presses == 1);
    CHECK(screens->ActiveRouter() != nullptr);
    (void)ScreenRouteOf(*screens, releaseHud);
    CHECK(ScreenRouteOf(*screens, unhandledKey) == InputRoute::ToUi);
    CHECK(ScreenRouteOf(*screens, pressOutside) == InputRoute::ToUi);
    CHECK(!viewport.IsCaptured());
    (void)ScreenRouteOf(*screens, releaseOutside);

    // Game 화면: HUD는 여전히 UI가 받고, 처리하지 않은 입력은 게임이다.
    REQUIRE(fixture.SetScreenConfig(menu.Value(), GameConfig()));
    CHECK(ScreenRouteOf(*screens, unhandledKey) == InputRoute::ToGame);
    CHECK(ScreenRouteOf(*screens, pressHud) == InputRoute::ToUi);
    CHECK(hud.Value()->presses == 2);
    (void)ScreenRouteOf(*screens, releaseHud);
    CHECK(ScreenRouteOf(*screens, pressOutside) == InputRoute::ToGame);
    (void)ScreenRouteOf(*screens, releaseOutside);

    // 누르는 동안 capture하는 Game 화면에서 capture를 건 뒤 메뉴로 바뀌면 capture 중 포인터도
    // 게임에 주지 않는다.
    REQUIRE(fixture.SetScreenConfig(
        menu.Value(),
        ui::ScreenInputConfig::WithCapture(ui::ScreenInputMode::Game,
                                           ui::MouseCaptureMode::CaptureDuringMouseDown, true)));
    CHECK(ScreenRouteOf(*screens, pressOutside) == InputRoute::ToGame);
    CHECK(viewport.IsCaptured());
    REQUIRE(fixture.SetScreenConfig(menu.Value(), MenuConfig()));
    CHECK(ScreenRouteOf(*screens, MouseEvent(input::InputEventType::MouseMove, OutsideTarget)) ==
          InputRoute::ToUi);
    CHECK(!viewport.IsCaptured());
    (void)ScreenRouteOf(*screens, releaseOutside);

    // 메뉴를 닫으면 차단이 풀린다(빈 컨테이너는 Game) — 마지막 라우터가 라우팅을 계속한다.
    ui::ScreenInputRouter* last = screens->ActiveRouter();
    REQUIRE(fixture.PopScreen(stack.Value(), menu.Value()));
    CHECK(ScreenRouteOf(*screens, unhandledKey) == InputRoute::ToGame);
    CHECK(screens->ActiveRouter() == last);
    CHECK(fixture.Unplace(player, stack.Value()));
    CHECK(viewport.PlayerLayer(player)->RemoveChild(*hud.Value()));
}

// UG2a 2·3·4항: 화면 설정이 viewport capture·잠금·커서와 PC 커서에 맞게 적용되고, 다시 보일 때
// 가운데로 옮기며(첫 적용·터치 제외) 영구 capture는 viewport focus를 요청한다.
TEST(UiWorld_PlayerScreensApplyViewportInput) {
    ViewportFixture fixture;
    REQUIRE(fixture.Start());
    auto* subsystem = fixture.Subsystem();
    REQUIRE(subsystem->Attach(fixture.viewport));
    auto& viewport = fixture.viewport;
    auto& host = fixture.host;
    const ObjectHandle player = fixture.Player(0);
    PlayerScreenUi* screens = fixture.ScreenUi(player);
    REQUIRE(screens != nullptr);
    auto stack = fixture.PlaceStack(player, 0);
    REQUIRE(stack);
    PlayerController controller(fixture.allocator);
    const Vec2 center(static_cast<float>(ViewportWidth) * 0.5f,
                      static_cast<float>(ViewportHeight) * 0.5f);
    // PC 커서 기본은 거짓이다(UE bShowMouseCursor).
    screens->Sync(FirstControllerHandle, &controller);
    CHECK(!screens->ShowMouseCursor());

    // 첫 적용(메뉴): PC 커서를 켜고 capture를 푼다. 첫 적용이라 가운데로 옮기지 않는다.
    auto screen = fixture.PushScreen(stack.Value(), MenuConfig());
    REQUIRE(screen);
    screens->Sync(FirstControllerHandle, &controller);
    CHECK(screens->ShowMouseCursor());
    CHECK(viewport.InputState().captureMode == ui::MouseCaptureMode::NoCapture);
    CHECK(!viewport.IsCaptured() && host.cursorVisible && !host.mouseLocked);
    CHECK(host.cursorMoves == 0 && host.focusRequests == 0);

    // 영구 capture(숨김): PC 커서 끔, viewport focus 요청, 바로 상대 이동 capture, capture 때 잠금.
    REQUIRE(fixture.SetScreenConfig(
        screen.Value(),
        ui::ScreenInputConfig::WithCapture(ui::ScreenInputMode::Game,
                                           ui::MouseCaptureMode::CapturePermanently, true)));
    screens->Sync(FirstControllerHandle, &controller);
    CHECK(!screens->ShowMouseCursor());
    CHECK(host.focusRequests == 1);
    CHECK(viewport.IsCaptured() && host.pointerLocked && host.mouseLocked && !host.cursorVisible);

    // 다시 메뉴: 커서가 다시 보이므로 가운데로 옮긴다.
    REQUIRE(fixture.SetScreenConfig(screen.Value(), MenuConfig()));
    screens->Sync(FirstControllerHandle, &controller);
    CHECK(!viewport.IsCaptured() && host.cursorVisible && !host.mouseLocked);
    CHECK(host.cursorMoves == 1 && host.cursorAt == center);

    // 영구 capture인데 잠금 없음이고 PC 커서가 숨으면 capture 때 잠금으로 쓴다(UE 1925–1950행 —
    // 다시 capture할 때도 잠근다).
    ui::ScreenInputConfig unlocked = ui::ScreenInputConfig::WithCapture(
        ui::ScreenInputMode::Game, ui::MouseCaptureMode::CapturePermanently, true);
    unlocked.lockMode = ui::MouseLockMode::DoNotLock;
    REQUIRE(fixture.SetScreenConfig(screen.Value(), unlocked));
    screens->Sync(FirstControllerHandle, &controller);
    CHECK(viewport.InputState().lockMode == ui::MouseLockMode::LockOnCapture);
    CHECK(viewport.IsCaptured() && host.mouseLocked);
    // 커서를 숨기지 않는 영구 capture는 잠금 없음 그대로이고 PC 커서는 보인다.
    unlocked.hideCursorDuringCapture = false;
    REQUIRE(fixture.SetScreenConfig(screen.Value(), unlocked));
    screens->Sync(FirstControllerHandle, &controller);
    CHECK(screens->ShowMouseCursor());
    CHECK(viewport.InputState().lockMode == ui::MouseLockMode::DoNotLock);
    CHECK(viewport.IsCaptured() && !host.mouseLocked);
    CHECK(host.cursorMoves == 2);

    // 터치 장치면 다시 보여도 옮기지 않는다.
    REQUIRE(fixture.SetScreenConfig(
        screen.Value(),
        ui::ScreenInputConfig::WithCapture(ui::ScreenInputMode::Game,
                                           ui::MouseCaptureMode::CapturePermanently, true)));
    screens->Sync(FirstControllerHandle, &controller);
    CHECK(!screens->ShowMouseCursor());
    auto device = screens->ActiveRouter()->ObserveDevice();
    REQUIRE(device);
    device.Value()->SetDevice(ui::ScreenInputDevice::Touch);
    REQUIRE(fixture.SetScreenConfig(screen.Value(), MenuConfig()));
    screens->Sync(FirstControllerHandle, &controller);
    CHECK(screens->ShowMouseCursor());
    CHECK(host.cursorMoves == 2);
    CHECK(fixture.Unplace(player, stack.Value()));
}

// UG2a 7항: PC 쪽 적용은 Sync에서 — 이동·시선 무시는 원하는 값을 맞추고, Flush는 한 프레임 늦게
// 한 번이다. PC가 바뀌면 새 PC에 무시를 다시 걸고 커서를 마지막 설정에서 다시 정한다.
TEST(UiWorld_PlayerScreensSyncControllerInput) {
    ViewportFixture fixture;
    REQUIRE(fixture.Start());
    auto* subsystem = fixture.Subsystem();
    REQUIRE(subsystem->Attach(fixture.viewport));
    const ObjectHandle player = fixture.Player(0);
    PlayerScreenUi* screens = fixture.ScreenUi(player);
    REQUIRE(screens != nullptr);
    auto stack = fixture.PlaceStack(player, 0);
    REQUIRE(stack);
    PlayerController first(fixture.allocator);
    PlayerController second(fixture.allocator);

    // 스페이스에 묶은 Jump다 — Flush가 눌린 바인딩을 끝내는지로 Flush 시점을 본다.
    constexpr Guid jump{0x55473241, 1};
    input::InputContextBundle bundle(fixture.allocator);
    bundle.id = Guid{0x55473241, 2};
    {
        input::InputActionData action(fixture.allocator);
        action.id = jump;
        REQUIRE(bundle.actions.TryPushBack(Move(action)));
        input::InputBinding binding(fixture.allocator);
        binding.action = jump;
        REQUIRE(binding.key.TryAssign("SpaceBar"));
        REQUIRE(bundle.data.bindings.TryPushBack(Move(binding)));
    }

    REQUIRE(first.ActionInput().AddContext(Move(bundle), 0));
    input::InputState keys;
    const input::ActionEvalContext evaluation{1.0 / 60.0, 1.0, false, 0.0f, false, 0};
    const input::InputEvent spaceDown[] = {input::InputEvent::KeyDown(input::Key::Space)};
    const auto jumpEvents = [&]() noexcept { return first.ActionInput().ActionState(jump).events; };
    // 첫 평가가 컨텍스트를 다시 만든다 — 그때 눌린 키는 놓을 때까지 무시하므로 빈 프레임부터다.
    keys.BeginFrame({});
    REQUIRE(first.ActionInput().Evaluate(keys, evaluation));
    keys.BeginFrame(Span<const input::InputEvent>(spaceDown, 1));
    REQUIRE(first.ActionInput().Evaluate(keys, evaluation));
    CHECK(jumpEvents() == (input::ActionEvent::Started | input::ActionEvent::Triggered));

    // 프레임 N: 메뉴(무시 켬)를 열면 무시는 이 Sync에서, Flush는 다음 프레임 Sync에서다.
    auto menu = fixture.PushScreen(stack.Value(), MenuConfig(true));
    REQUIRE(menu);
    screens->Sync(FirstControllerHandle, &first);
    CHECK(first.IsMoveInputIgnored() && first.IsLookInputIgnored());
    keys.BeginFrame({});
    REQUIRE(first.ActionInput().Evaluate(keys, evaluation));
    CHECK(jumpEvents() == input::ActionEvent::Triggered);
    // 프레임 N+1: Flush — 눌린 채인 Jump가 끝난다.
    screens->Sync(FirstControllerHandle, &first);
    keys.BeginFrame({});
    REQUIRE(first.ActionInput().Evaluate(keys, evaluation));
    CHECK(jumpEvents() == input::ActionEvent::Completed);
    // Flush는 한 번이다 — 놓고 다시 누르면 시작한다.
    screens->Sync(FirstControllerHandle, &first);
    const input::InputEvent spaceUp[] = {input::InputEvent::KeyUp(input::Key::Space)};
    keys.BeginFrame(Span<const input::InputEvent>(spaceUp, 1));
    REQUIRE(first.ActionInput().Evaluate(keys, evaluation));
    screens->Sync(FirstControllerHandle, &first);
    keys.BeginFrame(Span<const input::InputEvent>(spaceDown, 1));
    REQUIRE(first.ActionInput().Evaluate(keys, evaluation));
    CHECK(jumpEvents() == (input::ActionEvent::Started | input::ActionEvent::Triggered));

    // 같은 설정을 다시 Sync해도 무시 수는 하나다.
    screens->Sync(FirstControllerHandle, &first);
    first.SetIgnoreMoveInput(false);
    CHECK(!first.IsMoveInputIgnored());
    first.SetIgnoreMoveInput(true);

    // PC 교체: 새 PC에 무시를 다시 걸고 커서를 마지막 설정(메뉴 — 보임)에서 다시 정한다. 숨김은
    // 이 PC의 Sync를 한 번 거쳐 이 PC의 값이 된다(Sync 사이에 정한 값은 다음에 보는 PC의 것이다).
    screens->SetShowMouseCursor(false);
    screens->Sync(FirstControllerHandle, &first);
    CHECK(!screens->ShowMouseCursor());
    screens->Sync(SecondControllerHandle, &second);
    CHECK(second.IsMoveInputIgnored() && second.IsLookInputIgnored());
    CHECK(screens->ShowMouseCursor());

    // 메뉴를 Game으로 바꾸면 지금 PC의 무시를 푼다.
    REQUIRE(fixture.SetScreenConfig(menu.Value(), GameConfig()));
    screens->Sync(SecondControllerHandle, &second);
    CHECK(!second.IsMoveInputIgnored() && !second.IsLookInputIgnored());

    // PC가 없으면 요청한 Flush는 버린다(다음 PC에 늦게 걸리지 않는다) — 눌린 채인 Jump가 그대로다.
    REQUIRE(fixture.SetScreenConfig(menu.Value(), MenuConfig()));
    screens->Sync(ObjectHandle{}, nullptr);
    screens->Sync(FirstControllerHandle, &first);
    screens->Sync(FirstControllerHandle, &first);
    keys.BeginFrame({});
    REQUIRE(first.ActionInput().Evaluate(keys, evaluation));
    CHECK(jumpEvents() == input::ActionEvent::Triggered);
    CHECK(fixture.Unplace(player, stack.Value()));
}

// UG2a 5항: 컨테이너 여럿 — 활성 화면이 있는 가장 위 layer의 라우터가 활성이고, 메뉴를 닫으면 아래
// 컨테이너로 돌아간다. 활성 화면이 없으면 SetInputMode가 덮이지 않는다. 등록 오류.
TEST(UiWorld_PlayerScreensSelectActiveContainer) {
    ViewportFixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle player = fixture.Player(0);
    PlayerScreenUi* screens = fixture.ScreenUi(player);
    REQUIRE(screens != nullptr);
    // 창이 붙지 않았으면 NotReady다.
    CHECK(screens->AddScreens(ObjectHandle{0x5043, 3, 1}, 0).Error() == ErrorCode::NotReady);
    auto* subsystem = fixture.Subsystem();
    REQUIRE(subsystem->Attach(fixture.viewport));
    auto& viewport = fixture.viewport;
    const auto unhandledKey = input::InputEvent::KeyDown(input::Key::A);

    auto game = fixture.PlaceStack(player, 0);
    auto menus = fixture.PlaceStack(player, 1);
    REQUIRE(game && menus);
    // 오류: 빈 handle·화면 컨테이너가 아닌 Widget은 InvalidArgument, 다시 등록은 AlreadyExists,
    // 없는 등록 지우기는 NotFound.
    CHECK(screens->AddScreens(ObjectHandle{}, 0).Error() == ErrorCode::InvalidArgument);
    auto plain = fixture.NewScreen();
    REQUIRE(plain);
    CHECK(screens->AddScreens(plain.Value().Handle(), 0).Error() == ErrorCode::InvalidArgument);
    CHECK(screens->AddScreens(game.Value().widget.Handle(), 0).Error() == ErrorCode::AlreadyExists);
    CHECK(screens->RemoveScreens(plain.Value().Handle()).Error() == ErrorCode::NotFound);

    auto hud = fixture.PushScreen(game.Value(), GameConfig());
    REQUIRE(hud);
    CHECK(ScreenRouteOf(*screens, unhandledKey) == InputRoute::ToGame);
    ui::ScreenInputRouter* gameRouter = screens->ActiveRouter();
    REQUIRE(gameRouter != nullptr);

    // 위 layer에 메뉴가 열리면 그 라우터가 활성이다.
    auto menu = fixture.PushScreen(menus.Value(), MenuConfig());
    REQUIRE(menu);
    CHECK(ScreenRouteOf(*screens, unhandledKey) == InputRoute::ToUi);
    ui::ScreenInputRouter* menuRouter = screens->ActiveRouter();
    CHECK(menuRouter != nullptr && menuRouter != gameRouter);
    // 메뉴를 닫으면 아래 Game 컨테이너로 돌아간다.
    REQUIRE(fixture.PopScreen(menus.Value(), menu.Value()));
    CHECK(ScreenRouteOf(*screens, unhandledKey) == InputRoute::ToGame);
    CHECK(screens->ActiveRouter() == gameRouter);

    // 활성 화면이 없으면 마지막 설정 그대로다 — SetInputMode(GameOnly)가 덮이지 않는다.
    REQUIRE(fixture.PopScreen(game.Value(), hud.Value()));
    REQUIRE(fixture.SetMode(player, InputModeGameOnly{}));
    screens->Sync(ObjectHandle{}, nullptr);
    CHECK(viewport.InputState().captureMode == ui::MouseCaptureMode::CapturePermanently);
    CHECK(viewport.IsCaptured());
    CHECK(ScreenRouteOf(*screens, unhandledKey) == InputRoute::ToGame);
    CHECK(screens->ActiveRouter() == gameRouter);

    // 등록을 지우면 그 라우터도 없어진다.
    REQUIRE(screens->RemoveScreens(game.Value().widget.Handle()));
    CHECK(screens->ActiveRouter() == nullptr);
    CHECK(fixture.Unplace(player, game.Value()));
    CHECK(fixture.Unplace(player, menus.Value()));
}

// UG2a 5·6항: 두 플레이어는 각자 라우터와 UI 사용자를 갖는다 — 한 플레이어의 메뉴가 다른 플레이어
// 입력을 막지 않는다. 창을 떼면 라우터가 모두 지워진다.
TEST(UiWorld_PlayerScreensSeparatePlayers) {
    ViewportFixture fixture;
    REQUIRE(fixture.Start());
    auto* subsystem = fixture.Subsystem();
    REQUIRE(subsystem->Attach(fixture.viewport));
    auto& viewport = fixture.viewport;
    const ObjectHandle first = fixture.Player(0);
    auto second = fixture.AddPlayer(1);
    REQUIRE(second);
    PlayerScreenUi* firstScreens = fixture.ScreenUi(first);
    PlayerScreenUi* secondScreens = fixture.ScreenUi(second.Value());
    REQUIRE(firstScreens != nullptr && secondScreens != nullptr);
    auto firstStack = fixture.PlaceStack(first, 0);
    auto secondStack = fixture.PlaceStack(second.Value(), 0);
    REQUIRE(firstStack && secondStack);
    auto firstUser = viewport.PlayerUser(first);
    auto secondUser = viewport.PlayerUser(second.Value());
    REQUIRE(firstUser && secondUser);
    CHECK(firstUser.Value() != secondUser.Value());
    CHECK(fixture.StackUser(firstStack.Value()) == firstUser.Value());
    CHECK(fixture.StackUser(secondStack.Value()) == secondUser.Value());

    const auto unhandledKey = input::InputEvent::KeyDown(input::Key::A);
    REQUIRE(fixture.PushScreen(firstStack.Value(), MenuConfig()));
    REQUIRE(fixture.PushScreen(secondStack.Value(), GameConfig()));
    CHECK(ScreenRouteOf(*firstScreens, unhandledKey) == InputRoute::ToUi);
    CHECK(ScreenRouteOf(*secondScreens, unhandledKey) == InputRoute::ToGame);
    CHECK(firstScreens->ActiveRouter() != nullptr && secondScreens->ActiveRouter() != nullptr);
    CHECK(firstScreens->ActiveRouter() != secondScreens->ActiveRouter());

    // 창을 떼면 라우터가 지워지고, 다시 붙이기 전에는 라우팅하지 않는다.
    CHECK(fixture.Unplace(first, firstStack.Value()));
    CHECK(fixture.Unplace(second.Value(), secondStack.Value()));
    subsystem->Detach();
    CHECK(firstScreens->RouteInput(unhandledKey).Error() == ErrorCode::NotReady);
    CHECK(secondScreens->RouteInput(unhandledKey).Error() == ErrorCode::NotReady);
    CHECK(firstScreens->ActiveRouter() == nullptr);
    CHECK(secondScreens->ActiveRouter() == nullptr);
}

// PC가 게임 UI를 숨기면 그 플레이어의 층이 숨고, 전체 화면 층은 하나라도 숨긴 동안 숨는다. 나중에
// 만든 월드 위젯 층도 따르고 디버그 글자는 남는다.
TEST(UiWorld_PlayerScreensHideGameUi) {
    ViewportFixture fixture;
    REQUIRE(fixture.Start());
    auto* subsystem = fixture.Subsystem();
    REQUIRE(subsystem->Attach(fixture.viewport));
    auto& viewport = fixture.viewport;
    const ObjectHandle first = fixture.Player(0);
    auto second = fixture.AddPlayer(1);
    REQUIRE(second);
    PlayerScreenUi* firstScreens = fixture.ScreenUi(first);
    PlayerScreenUi* secondScreens = fixture.ScreenUi(second.Value());
    REQUIRE(firstScreens != nullptr && secondScreens != nullptr);
    PlayerController firstController(fixture.allocator);
    PlayerController secondController(fixture.allocator);
    const auto sync = [&]() noexcept {
        firstScreens->Sync(FirstControllerHandle, &firstController);
        secondScreens->Sync(SecondControllerHandle, &secondController);
    };
    const auto isHidden = [](const SharedPtr<ui::AnchorCanvas>& layer) noexcept {
        return layer->GetVisibility() == ui::Visibility::Hidden;
    };
    auto texts = viewport.EnsureDebugTextLayer(0);
    REQUIRE(texts);
    sync();
    CHECK(!firstController.IsGameUiHidden());
    CHECK(!isHidden(viewport.PlayerLayer(first)) && !isHidden(viewport.FullScreenLayer()));

    firstController.SetGameUiHidden(true);
    sync();
    CHECK(isHidden(viewport.PlayerLayer(first)) && isHidden(viewport.FullScreenLayer()));
    CHECK(!isHidden(viewport.PlayerLayer(second.Value())));
    CHECK(texts.Value()->GetVisibility() != ui::Visibility::Hidden);
    auto late = viewport.EnsureWorldWidgetLayer(0);
    auto other = viewport.EnsureWorldWidgetLayer(1);
    REQUIRE(late && other);
    CHECK(isHidden(late.Value()) && !isHidden(other.Value()));

    // 둘 다 숨겼다가 하나만 보이면 전체 화면 층은 아직 숨는다. 숨긴 플레이어가 나가면 보인다.
    secondController.SetGameUiHidden(true);
    sync();
    CHECK(isHidden(other.Value()));
    firstController.SetGameUiHidden(false);
    sync();
    CHECK(!isHidden(viewport.PlayerLayer(first)) && !isHidden(late.Value()));
    CHECK(isHidden(viewport.FullScreenLayer()));
    REQUIRE(fixture.RemovePlayer(second.Value()));
    CHECK(!isHidden(viewport.FullScreenLayer()));

    // PC가 없어지면 보인다. 새 PC의 값을 따른다.
    firstController.SetGameUiHidden(true);
    firstScreens->Sync(FirstControllerHandle, &firstController);
    CHECK(isHidden(viewport.PlayerLayer(first)));
    firstScreens->Sync(ObjectHandle{}, nullptr);
    CHECK(!isHidden(viewport.PlayerLayer(first)));
}

// UG2b: 게임 입력 거르기 — UI가 받은 사건은 게임에 가지 않고, 누름의 반복·놓음은 그 누름을 받은
// 쪽을 따른다. focus 상실은 주인 기록을 비운다.
TEST(UiWorld_GameInputFilterFollowsPressOwners) {
    ViewportFixture fixture;
    REQUIRE(fixture.Start());
    auto* subsystem = fixture.Subsystem();
    REQUIRE(subsystem->Attach(fixture.viewport));
    const ObjectHandle player = fixture.Player(0);
    GameInputFilter filter;
    Array<input::InputEvent> toGame(fixture.allocator);
    // 사건 하나를 거르고 게임에 갔는지 돌려준다(간 사건은 toGame 끝이다).
    const auto pass = [&](const input::InputEvent& event) noexcept {
        toGame.Clear();
        const bool filtered = static_cast<bool>(filter.Filter(
            *fixture.client, fixture.viewport, Span<const input::InputEvent>(&event, 1), toGame));
        CHECK(filtered);
        return filtered && toGame.Size() == 1;
    };
    using input::InputEvent;
    using input::Key;

    // UiOnly: 키는 UI다. GameOnly: 게임이다.
    REQUIRE(fixture.SetMode(player, InputModeUiOnly{}));
    CHECK(!pass(InputEvent::KeyDown(Key::W)));
    CHECK(!pass(InputEvent::KeyUp(Key::W)));
    REQUIRE(fixture.SetMode(player, InputModeGameOnly{}));
    CHECK(pass(InputEvent::KeyDown(Key::A)));

    // 게임에 준 누름의 반복·놓음은 UI 모드로 바뀌어도 게임에 간다.
    REQUIRE(fixture.SetMode(player, InputModeUiOnly{}));
    CHECK(pass(InputEvent::KeyDown(Key::A, true)));
    CHECK(pass(InputEvent::KeyUp(Key::A)));
    // UI가 받은 누름의 반복·놓음은 Game 모드로 돌아가도 게임에 가지 않는다.
    CHECK(!pass(InputEvent::KeyDown(Key::E)));
    REQUIRE(fixture.SetMode(player, InputModeGameOnly{}));
    CHECK(!pass(InputEvent::KeyDown(Key::E, true)));
    CHECK(!pass(InputEvent::KeyDown(Key::E)));
    CHECK(!pass(InputEvent::KeyUp(Key::E)));
    CHECK(pass(InputEvent::KeyDown(Key::E)));
    CHECK(pass(InputEvent::KeyUp(Key::E)));

    // 마우스 단추도 같다: UI 대상이 받은 누름의 놓음은 대상 밖이어도 게임에 가지 않는다.
    REQUIRE(fixture.SetMode(player, InputModeGameAndUi{}));
    auto target = fixture.PlaceTarget(player);
    REQUIRE(target);
    CHECK(!pass(MouseEvent(input::InputEventType::MouseDown, InsideTarget)));
    CHECK(!pass(MouseEvent(input::InputEventType::MouseUp, OutsideTarget)));
    CHECK(pass(MouseEvent(input::InputEventType::MouseDown, OutsideTarget)));
    CHECK(pass(MouseEvent(input::InputEventType::MouseUp, InsideTarget)));
    CHECK(fixture.viewport.PlayerLayer(player)->RemoveChild(*target.Value()));

    // focus 상실은 게임에 가고 주인 기록을 비운다 — UI가 받은 키의 다음 누름은 새 누름이다.
    REQUIRE(fixture.SetMode(player, InputModeUiOnly{}));
    CHECK(!pass(InputEvent::KeyDown(Key::F)));
    CHECK(pass(InputEvent::FocusLost()));
    REQUIRE(fixture.SetMode(player, InputModeGameOnly{}));
    CHECK(pass(InputEvent::KeyDown(Key::F)));
}

// UG2b: 패드 상태는 UI가 주인인 단추를 놓일 때까지 가리고, UI로 간 패드 사건은 게임이 주인인 눌린
// 단추만 남긴 상태(축 0)로 게임에 간다. 패드 i는 ControllerId i인 플레이어다.
TEST(UiWorld_GameInputFilterMasksGamepadButtons) {
    ViewportFixture fixture;
    REQUIRE(fixture.Start());
    auto* subsystem = fixture.Subsystem();
    REQUIRE(subsystem->Attach(fixture.viewport));
    const ObjectHandle first = fixture.Player(0);
    auto second = fixture.AddPlayer(1);
    REQUIRE(second);
    GameInputFilter filter;
    Array<input::InputEvent> toGame(fixture.allocator);
    const auto south = 1u << static_cast<uint32>(input::GamepadButton::South);
    const auto east = 1u << static_cast<uint32>(input::GamepadButton::East);
    // 패드 상태 하나를 거르고 게임에 간 상태를 돌려준다(가지 않았으면 연결 끊김 상태).
    const auto pass = [&](uint8 pad, uint32 buttons, float axis) noexcept {
        input::GamepadSnapshot snapshot;
        snapshot.connected = true;
        snapshot.buttons = buttons;
        snapshot.axes[0] = axis;
        const auto event = input::InputEvent::Gamepad(pad, snapshot);
        toGame.Clear();
        CHECK(filter.Filter(*fixture.client, fixture.viewport,
                            Span<const input::InputEvent>(&event, 1), toGame));
        return toGame.Size() == 1 ? toGame[0].gamepad : input::GamepadSnapshot{};
    };

    // 첫 플레이어 화면은 Game, 둘째 플레이어 화면은 메뉴다.
    auto firstStack = fixture.PlaceStack(first, 0);
    auto secondStack = fixture.PlaceStack(second.Value(), 0);
    REQUIRE(firstStack && secondStack);
    auto game = fixture.PushScreen(firstStack.Value(), GameConfig());
    REQUIRE(game);
    REQUIRE(fixture.PushScreen(secondStack.Value(), MenuConfig()));

    // 패드 1(둘째 — 메뉴): UI가 받으니 게임에는 단추 없음·축 0이다.
    auto routed = pass(1, south, 0.5f);
    CHECK(routed.connected && routed.buttons == 0 && routed.axes[0] == 0.0f);
    // 패드 0(첫째 — Game 화면): 게임에 그대로 간다.
    routed = pass(0, south, 0.5f);
    CHECK(routed.buttons == south && routed.axes[0] == 0.5f);

    // 첫째 화면을 메뉴로: 게임이 주인인 South는 남고 새로 누른 East(UI)는 가리며 축은 0이다.
    REQUIRE(fixture.SetScreenConfig(game.Value(), MenuConfig()));
    routed = pass(0, south | east, 0.5f);
    CHECK(routed.buttons == south && routed.axes[0] == 0.0f);
    // Game으로 돌아가도 UI가 받은 East는 놓일 때까지 가린다. 축은 다시 간다.
    REQUIRE(fixture.SetScreenConfig(game.Value(), GameConfig()));
    routed = pass(0, south | east, 0.25f);
    CHECK(routed.buttons == south && routed.axes[0] == 0.25f);
    routed = pass(0, south, 0.25f);
    CHECK(routed.buttons == south);
    routed = pass(0, south | east, 0.25f);
    CHECK(routed.buttons == (south | east));
    CHECK(fixture.Unplace(first, firstStack.Value()));
    CHECK(fixture.Unplace(second.Value(), secondStack.Value()));
}

// UG2b: 사건이 없는 프레임에도 Sync가 화면 설정을 적용한다(화면을 바꾼 프레임 — 21.3절).
TEST(UiWorld_GameInputFilterSyncsWithoutEvents) {
    ViewportFixture fixture;
    REQUIRE(fixture.Start());
    auto* subsystem = fixture.Subsystem();
    REQUIRE(subsystem->Attach(fixture.viewport));
    const ObjectHandle player = fixture.Player(0);
    REQUIRE(fixture.SetMode(player, InputModeGameOnly{}));
    CHECK(fixture.viewport.IsCaptured());
    auto stack = fixture.PlaceStack(player, 0);
    REQUIRE(stack);
    REQUIRE(fixture.PushScreen(stack.Value(), MenuConfig()));
    GameInputFilter filter;
    Array<input::InputEvent> toGame(fixture.allocator);
    REQUIRE(filter.Filter(*fixture.client, fixture.viewport, {}, toGame));
    CHECK(toGame.Size() == 0);
    CHECK(fixture.viewport.InputState().captureMode == ui::MouseCaptureMode::NoCapture);
    CHECK(!fixture.viewport.IsCaptured());
    CHECK(fixture.ScreenUi(player)->ShowMouseCursor());
    CHECK(fixture.Unplace(player, stack.Value()));
}

// 이벤트마다 Route만 부르는 호스트(에디터 패널)에서는 화면 설정이 프레임의 SyncPlayers에서만
// 적용된다.
TEST(UiWorld_GameInputFilterRoutesWithoutSyncing) {
    ViewportFixture fixture;
    REQUIRE(fixture.Start());
    auto* subsystem = fixture.Subsystem();
    REQUIRE(subsystem->Attach(fixture.viewport));
    const ObjectHandle player = fixture.Player(0);
    auto stack = fixture.PlaceStack(player, 0);
    REQUIRE(stack);
    REQUIRE(fixture.PushScreen(stack.Value(), GameConfig()));
    GameInputFilter filter;
    Array<input::InputEvent> toGame(fixture.allocator);
    REQUIRE(filter.SyncPlayers(*fixture.client, fixture.viewport, toGame));

    fixture.ScreenUi(player)->SetShowMouseCursor(true);
    CHECK(fixture.ScreenUi(player)->ShowMouseCursor());
    REQUIRE(fixture.PushScreen(stack.Value(), MenuConfig(true)));
    const auto down = input::InputEvent::KeyDown(input::Key::W);
    REQUIRE(filter.Route(*fixture.client, fixture.viewport, Span<const input::InputEvent>(&down, 1),
                         toGame));
    CHECK(!fixture.ControllerIgnoresMove(player));
    REQUIRE(filter.SyncPlayers(*fixture.client, fixture.viewport, toGame));
    CHECK(fixture.ControllerIgnoresMove(player));
    CHECK(fixture.Unplace(player, stack.Value()));
}

// UG2a 리뷰(51.6절 6항): CapturePermanently의 첫 누름은 라우터에 닿지 않고 capture만 건다(라우터가
// 본 장치가 그대로다). IncludingInitial은 라우터가 누름을 먼저 본 뒤 capture한다.
TEST(UiWorld_PlayerScreensPermanentCaptureOrder) {
    ViewportFixture fixture;
    REQUIRE(fixture.Start());
    auto* subsystem = fixture.Subsystem();
    REQUIRE(subsystem->Attach(fixture.viewport));
    auto& viewport = fixture.viewport;
    const ObjectHandle player = fixture.Player(0);
    PlayerScreenUi* screens = fixture.ScreenUi(player);
    REQUIRE(screens != nullptr);
    auto stack = fixture.PlaceStack(player, 0);
    REQUIRE(stack);
    PlayerController controller(fixture.allocator);
    auto screen = fixture.PushScreen(
        stack.Value(),
        ui::ScreenInputConfig::WithCapture(ui::ScreenInputMode::Game,
                                           ui::MouseCaptureMode::CapturePermanently, true));
    REQUIRE(screen);
    screens->Sync(FirstControllerHandle, &controller);
    CHECK(viewport.IsCaptured());
    ui::ScreenInputRouter* router = screens->ActiveRouter();
    REQUIRE(router != nullptr);
    auto device = router->ObserveDevice();
    REQUIRE(device);
    const auto press = MouseEvent(input::InputEventType::MouseDown, OutsideTarget);
    const auto release = MouseEvent(input::InputEventType::MouseUp, OutsideTarget);
    const auto captureLost = WindowEvent(input::InputEventType::PointerCaptureLost);

    // capture를 잃은 뒤 첫 누름: 라우터·게임 어디에도 주지 않는다.
    CHECK(ScreenRouteOf(*screens, captureLost) == InputRoute::ToGame);
    CHECK(!viewport.IsCaptured());
    device.Value()->SetDevice(ui::ScreenInputDevice::Gamepad);
    CHECK(ScreenRouteOf(*screens, press) == InputRoute::Consumed);
    CHECK(viewport.IsCaptured());
    CHECK(router->Device() == ui::ScreenInputDevice::Gamepad);
    (void)ScreenRouteOf(*screens, release);
    // capture 중 누름은 라우터를 거쳐 게임에 간다.
    CHECK(ScreenRouteOf(*screens, press) == InputRoute::ToGame);
    CHECK(router->Device() == ui::ScreenInputDevice::KeyboardMouse);
    (void)ScreenRouteOf(*screens, release);

    // IncludingInitial: 라우터가 누름을 볼 때(장치 바뀜 통지) 아직 capture 전이고, 뒤에
    // capture한다.
    REQUIRE(fixture.SetScreenConfig(
        screen.Value(),
        ui::ScreenInputConfig::WithCapture(
            ui::ScreenInputMode::Game,
            ui::MouseCaptureMode::CapturePermanentlyIncludingInitialMouseDown, true)));
    screens->Sync(FirstControllerHandle, &controller);
    CHECK(ScreenRouteOf(*screens, captureLost) == InputRoute::ToGame);
    CHECK(!viewport.IsCaptured());
    device.Value()->SetDevice(ui::ScreenInputDevice::Gamepad);
    uint32 seen = 0;
    bool capturedWhenSeen = true;
    auto subscribed = device.Value()->OnChanged().TryAddLambda([&](ui::ScreenInputDevice) noexcept {
        ++seen;
        capturedWhenSeen = viewport.IsCaptured();
    });
    REQUIRE(subscribed);
    CHECK(ScreenRouteOf(*screens, press) == InputRoute::ToGame);
    CHECK(seen == 1 && !capturedWhenSeen);
    CHECK(viewport.IsCaptured());
    device.Value()->OnChanged().Remove(subscribed.Value());
    (void)ScreenRouteOf(*screens, release);
    CHECK(fixture.Unplace(player, stack.Value()));
}

// UG2a 리뷰(51.6절 5항): 활성 라우터가 바뀌어도(아래 layer Game 숨김 → 위 layer 메뉴) 새 라우터는
// 이 호스트에 마지막으로 적용한 설정에서 이어 가므로 커서가 다시 보이면 가운데로 옮긴다.
TEST(UiWorld_PlayerScreensCenterCursorOnRouterSwap) {
    ViewportFixture fixture;
    REQUIRE(fixture.Start());
    auto* subsystem = fixture.Subsystem();
    REQUIRE(subsystem->Attach(fixture.viewport));
    auto& viewport = fixture.viewport;
    auto& host = fixture.host;
    const ObjectHandle player = fixture.Player(0);
    PlayerScreenUi* screens = fixture.ScreenUi(player);
    REQUIRE(screens != nullptr);
    auto game = fixture.PlaceStack(player, 0);
    auto menus = fixture.PlaceStack(player, 1);
    REQUIRE(game && menus);
    PlayerController controller(fixture.allocator);
    const Vec2 center(static_cast<float>(ViewportWidth) * 0.5f,
                      static_cast<float>(ViewportHeight) * 0.5f);

    REQUIRE(fixture.PushScreen(game.Value(), ui::ScreenInputConfig::WithCapture(
                                                 ui::ScreenInputMode::Game,
                                                 ui::MouseCaptureMode::CapturePermanently, true)));
    screens->Sync(FirstControllerHandle, &controller);
    CHECK(!screens->ShowMouseCursor() && viewport.IsCaptured());
    ui::ScreenInputRouter* gameRouter = screens->ActiveRouter();
    REQUIRE(gameRouter != nullptr);
    CHECK(host.cursorMoves == 0);

    auto menu = fixture.PushScreen(menus.Value(), MenuConfig());
    REQUIRE(menu);
    screens->Sync(FirstControllerHandle, &controller);
    CHECK(screens->ActiveRouter() != gameRouter);
    CHECK(screens->ShowMouseCursor() && !viewport.IsCaptured());
    CHECK(host.cursorMoves == 1 && host.cursorAt == center);

    // 메뉴를 닫으면 아래 Game 라우터가 메뉴 설정에서 이어 받아 다시 숨기고 capture한다.
    REQUIRE(fixture.PopScreen(menus.Value(), menu.Value()));
    screens->Sync(FirstControllerHandle, &controller);
    CHECK(screens->ActiveRouter() == gameRouter);
    CHECK(!screens->ShowMouseCursor() && viewport.IsCaptured());
    CHECK(host.cursorMoves == 1);
    CHECK(fixture.Unplace(player, game.Value()));
    CHECK(fixture.Unplace(player, menus.Value()));
}

// UG2a 리뷰(개정 18 오류): 다른 플레이어 사용자로 Element를 만든 컨테이너는 Busy다. Element를 다시
// 만들면 새 컨테이너의 라우터가 되고, 창을 뗐다 다시 붙이면 같은 컨테이너를 다시 등록할 수 있다.
TEST(UiWorld_PlayerScreensRebuildAndReregister) {
    ViewportFixture fixture;
    REQUIRE(fixture.Start());
    auto* subsystem = fixture.Subsystem();
    REQUIRE(subsystem->Attach(fixture.viewport));
    const ObjectHandle first = fixture.Player(0);
    auto second = fixture.AddPlayer(1);
    REQUIRE(second);
    PlayerScreenUi* screens = fixture.ScreenUi(first);
    REQUIRE(screens != nullptr);
    const auto unhandledKey = input::InputEvent::KeyDown(input::Key::A);

    auto others = fixture.PlaceStack(second.Value(), 0);
    REQUIRE(others);
    CHECK(screens->AddScreens(others.Value().widget.Handle(), 0).Error() == ErrorCode::Busy);
    CHECK(fixture.Unplace(second.Value(), others.Value()));

    // Element 재생성: 옛 컨테이너(비었으면 Game)가 아니라 새 컨테이너의 메뉴가 받는다.
    auto stack = fixture.PlaceStack(first, 0);
    REQUIRE(stack);
    REQUIRE(fixture.PushScreen(stack.Value(), GameConfig()));
    CHECK(ScreenRouteOf(*screens, unhandledKey) == InputRoute::ToGame);
    CHECK(fixture.Unplace(first, stack.Value()));
    REQUIRE(fixture.AttachStackElement(first, stack.Value()));
    REQUIRE(fixture.PushScreen(stack.Value(), MenuConfig()));
    CHECK(ScreenRouteOf(*screens, unhandledKey) == InputRoute::ToUi);

    // 창을 떼면 등록이 사라진다 — 다시 붙이면 같은 컨테이너를 다시 등록한다.
    CHECK(fixture.Unplace(first, stack.Value()));
    subsystem->Detach();
    CHECK(screens->AddScreens(stack.Value().widget.Handle(), 0).Error() == ErrorCode::NotReady);
    REQUIRE(subsystem->Attach(fixture.viewport));
    REQUIRE(screens->AddScreens(stack.Value().widget.Handle(), 0));
    REQUIRE(fixture.AttachStackElement(first, stack.Value()));
    REQUIRE(fixture.PushScreen(stack.Value(), MenuConfig()));
    CHECK(ScreenRouteOf(*screens, unhandledKey) == InputRoute::ToUi);
    CHECK(fixture.Unplace(first, stack.Value()));
}

// UG2a 리뷰(51.6절 5항): 무시를 켠 메뉴를 닫으면 차단만 풀린다 — 활성 화면이 없으면 마지막 설정
// 그대로라(UE 1622–1632행) 이동·시선 무시는 남는다.
TEST(UiWorld_PlayerScreensClosedMenuKeepsIgnores) {
    ViewportFixture fixture;
    REQUIRE(fixture.Start());
    auto* subsystem = fixture.Subsystem();
    REQUIRE(subsystem->Attach(fixture.viewport));
    const ObjectHandle player = fixture.Player(0);
    PlayerScreenUi* screens = fixture.ScreenUi(player);
    REQUIRE(screens != nullptr);
    auto stack = fixture.PlaceStack(player, 0);
    REQUIRE(stack);
    PlayerController controller(fixture.allocator);
    const auto unhandledKey = input::InputEvent::KeyDown(input::Key::A);

    auto menu = fixture.PushScreen(stack.Value(), MenuConfig(true));
    REQUIRE(menu);
    screens->Sync(FirstControllerHandle, &controller);
    CHECK(controller.IsMoveInputIgnored() && controller.IsLookInputIgnored());
    CHECK(ScreenRouteOf(*screens, unhandledKey) == InputRoute::ToUi);
    REQUIRE(fixture.PopScreen(stack.Value(), menu.Value()));
    screens->Sync(FirstControllerHandle, &controller);
    CHECK(ScreenRouteOf(*screens, unhandledKey) == InputRoute::ToGame);
    CHECK(controller.IsMoveInputIgnored() && controller.IsLookInputIgnored());
    CHECK(fixture.Unplace(player, stack.Value()));
}

// UG2a 리뷰 M1·M2: 첫 Sync 전에 정한 PC 커서는 처음 보는 PC의 값이고, 다른 PC로 바뀌면 마지막
// 설정에서 다시 정한다. 창 커서는 viewport focus를 본다 — 메뉴 Widget이 focus를 가지면 PC가 숨겨도
// 보이고(UE GetCursor), GameOnly로 viewport focus가 되면 숨는다.
TEST(UiWorld_PlayerScreensCursorFollowsFocusAndController) {
    ViewportFixture fixture;
    REQUIRE(fixture.Start());
    auto* subsystem = fixture.Subsystem();
    REQUIRE(subsystem->Attach(fixture.viewport));
    auto& viewport = fixture.viewport;
    auto& host = fixture.host;
    const ObjectHandle player = fixture.Player(0);
    PlayerScreenUi* screens = fixture.ScreenUi(player);
    REQUIRE(screens != nullptr);
    PlayerController first(fixture.allocator);
    PlayerController second(fixture.allocator);

    screens->SetShowMouseCursor(true);
    screens->Sync(FirstControllerHandle, &first);
    CHECK(screens->ShowMouseCursor() && host.cursorVisible);
    // 적용한 설정이 없으면 새 PC의 커서는 기본(숨김)이다. viewport focus라 창 커서도 숨는다.
    screens->Sync(SecondControllerHandle, &second);
    CHECK(!screens->ShowMouseCursor() && !host.cursorVisible);

    auto world = fixture.engine->CreateWorld(HudWorldDesc());
    REQUIRE(world);
    GameViewportWidgetSlot slot;
    slot.world = world.Value();
    {
        auto menu = fixture.NewScreen();
        REQUIRE(menu);
        const ObjectHandle handle = menu.Value().Handle();
        {
            ObjectRegistry& objects = fixture.engine->Objects();
            ObjectAccessScope scope(objects.OwnerAccess());
            auto widget = objects.ResolveForWrite<ui::UserWidget>(objects.OwnerAccess(), handle);
            REQUIRE(widget);
            widget.Value().Get().Value()->SetFocusable(true);
        }

        REQUIRE(subsystem->AddWidgetForPlayer(handle, player, slot));
        REQUIRE(fixture.SetMode(player, InputModeUiOnly{.focus = handle}));
        CHECK(!screens->ShowMouseCursor() && host.cursorVisible);
        REQUIRE(fixture.SetMode(player, InputModeGameOnly{}));
        CHECK(viewport.IsCaptured() && !host.cursorVisible);
        // capture를 풀어도 viewport focus라 PC가 숨긴 커서는 숨은 채다.
        viewport.ReleaseCapture();
        CHECK(!host.cursorVisible);
        REQUIRE(subsystem->RemoveWidget(handle));
    }

    REQUIRE(fixture.engine->DestroyWorld(world.Value()));
}

// UG2b 리뷰: 거르기의 Sync는 실제 PC(엔진 World의 PlayerController)에 화면 무시를 건다 — 무시를
// 켠 메뉴를 열면 걸리고, 메뉴를 Game으로 바꾸면 풀린다.
TEST(UiWorld_GameInputFilterAppliesControllerIntent) {
    ViewportFixture fixture;
    REQUIRE(fixture.Start());
    auto* subsystem = fixture.Subsystem();
    REQUIRE(subsystem->Attach(fixture.viewport));
    const ObjectHandle player = fixture.Player(0);
    auto stack = fixture.PlaceStack(player, 0);
    REQUIRE(stack);
    GameInputFilter filter;
    Array<input::InputEvent> toGame(fixture.allocator);
    auto menu = fixture.PushScreen(stack.Value(), MenuConfig(true));
    REQUIRE(menu);
    REQUIRE(filter.Filter(*fixture.client, fixture.viewport, {}, toGame));
    CHECK(fixture.ControllerIgnoresMove(player));
    REQUIRE(fixture.SetScreenConfig(menu.Value(), GameConfig()));
    REQUIRE(filter.Filter(*fixture.client, fixture.viewport, {}, toGame));
    CHECK(!fixture.ControllerIgnoresMove(player));
    CHECK(fixture.Unplace(player, stack.Value()));
}

// UG2b 리뷰 M2: PC handle은 그대로인데 한 프레임 풀지 못하면(Sync(handle, null)) PC 교체가
// 아니다 — 무시 수가 두 번 걸리지 않아 메뉴를 닫으면 풀린다.
TEST(UiWorld_PlayerScreensUnresolvedControllerIsNotAChange) {
    ViewportFixture fixture;
    REQUIRE(fixture.Start());
    auto* subsystem = fixture.Subsystem();
    REQUIRE(subsystem->Attach(fixture.viewport));
    const ObjectHandle player = fixture.Player(0);
    PlayerScreenUi* screens = fixture.ScreenUi(player);
    REQUIRE(screens != nullptr);
    auto stack = fixture.PlaceStack(player, 0);
    REQUIRE(stack);
    PlayerController controller(fixture.allocator);
    auto menu = fixture.PushScreen(stack.Value(), MenuConfig(true));
    REQUIRE(menu);
    screens->Sync(FirstControllerHandle, &controller);
    CHECK(controller.IsMoveInputIgnored());
    screens->Sync(FirstControllerHandle, nullptr);
    screens->Sync(FirstControllerHandle, &controller);
    REQUIRE(fixture.SetScreenConfig(menu.Value(), GameConfig()));
    screens->Sync(FirstControllerHandle, &controller);
    CHECK(!controller.IsMoveInputIgnored() && !controller.IsLookInputIgnored());
    CHECK(fixture.Unplace(player, stack.Value()));
}

// UG2b 리뷰 L1: PC가 바뀐 직후(Sync 전) 새 PC 시작 코드가 정한 커서 값은 새 PC의 것이라 다음
// Sync가 지우지 않는다. 그다음 PC 교체는 마지막 설정에서 다시 정한다.
TEST(UiWorld_PlayerScreensCursorSetBeforeSyncBelongsToNextController) {
    ViewportFixture fixture;
    REQUIRE(fixture.Start());
    auto* subsystem = fixture.Subsystem();
    REQUIRE(subsystem->Attach(fixture.viewport));
    const ObjectHandle player = fixture.Player(0);
    PlayerScreenUi* screens = fixture.ScreenUi(player);
    REQUIRE(screens != nullptr);
    auto stack = fixture.PlaceStack(player, 0);
    REQUIRE(stack);
    PlayerController first(fixture.allocator);
    PlayerController second(fixture.allocator);
    REQUIRE(fixture.PushScreen(stack.Value(), MenuConfig()));
    screens->Sync(FirstControllerHandle, &first);
    CHECK(screens->ShowMouseCursor());
    screens->SetShowMouseCursor(false);
    screens->Sync(SecondControllerHandle, &second);
    CHECK(!screens->ShowMouseCursor());
    screens->Sync(SecondControllerHandle, &second);
    CHECK(!screens->ShowMouseCursor());
    screens->Sync(FirstControllerHandle, &first);
    CHECK(screens->ShowMouseCursor());
    CHECK(fixture.Unplace(player, stack.Value()));
}

// UG2b 리뷰 L4: CapturePermanently의 첫 누름(Consumed)은 UI가 주인이라 그 놓음도 게임에 가지
// 않는다. capture 뒤 누름·놓음은 게임에 간다.
TEST(UiWorld_GameInputFilterConsumedPressOwnsRelease) {
    ViewportFixture fixture;
    REQUIRE(fixture.Start());
    auto* subsystem = fixture.Subsystem();
    REQUIRE(subsystem->Attach(fixture.viewport));
    const ObjectHandle player = fixture.Player(0);
    GameInputFilter filter;
    Array<input::InputEvent> toGame(fixture.allocator);
    const auto pass = [&](const input::InputEvent& event) noexcept {
        toGame.Clear();
        CHECK(filter.Filter(*fixture.client, fixture.viewport,
                            Span<const input::InputEvent>(&event, 1), toGame));
        return toGame.Size() == 1;
    };

    REQUIRE(fixture.SetMode(player, InputModeGameOnly{}));
    CHECK(fixture.viewport.IsCaptured());
    CHECK(pass(WindowEvent(input::InputEventType::PointerCaptureLost)));
    CHECK(!fixture.viewport.IsCaptured());
    CHECK(!pass(MouseEvent(input::InputEventType::MouseDown, OutsideTarget)));
    CHECK(fixture.viewport.IsCaptured());
    CHECK(!pass(MouseEvent(input::InputEventType::MouseUp, OutsideTarget)));
    CHECK(pass(MouseEvent(input::InputEventType::MouseDown, OutsideTarget)));
    CHECK(pass(MouseEvent(input::InputEventType::MouseUp, OutsideTarget)));
}

// UG2b 리뷰 L4: 손가락도 누름 주인을 따른다 — UI 대상에서 시작한 손가락의 이동·끝은 게임에 가지
// 않고, 대상 밖에서 시작한 손가락은 이동·끝까지 게임에 간다.
TEST(UiWorld_GameInputFilterTouchFollowsOwner) {
    ViewportFixture fixture;
    REQUIRE(fixture.Start());
    auto* subsystem = fixture.Subsystem();
    REQUIRE(subsystem->Attach(fixture.viewport));
    const ObjectHandle player = fixture.Player(0);
    REQUIRE(fixture.SetMode(player, InputModeGameAndUi{}));
    auto target = fixture.PlaceTarget(player);
    REQUIRE(target);
    GameInputFilter filter;
    Array<input::InputEvent> toGame(fixture.allocator);
    const auto pass = [&](const input::InputEvent& event) noexcept {
        toGame.Clear();
        CHECK(filter.Filter(*fixture.client, fixture.viewport,
                            Span<const input::InputEvent>(&event, 1), toGame));
        return toGame.Size() == 1;
    };
    using input::InputEvent;

    CHECK(!pass(InputEvent::TouchBegan(0, InsideTarget, InsideTarget)));
    CHECK(target.Value()->presses == 1);
    CHECK(!pass(InputEvent::TouchMoved(0, OutsideTarget, OutsideTarget)));
    CHECK(!pass(InputEvent::TouchEnded(0, OutsideTarget, OutsideTarget)));
    CHECK(pass(InputEvent::TouchBegan(1, OutsideTarget, OutsideTarget)));
    CHECK(pass(InputEvent::TouchMoved(1, InsideTarget, InsideTarget)));
    CHECK(pass(InputEvent::TouchEnded(1, InsideTarget, InsideTarget)));

    // UI가 가진 손가락은 게임의 제스처에 들지 않는다(TouchInput 5.2절): 두 손가락이 닿아도 게임이
    // 보는 손가락은 하나라 Pinch가 없다.
    const InputEvent both[] = {InputEvent::TouchBegan(0, InsideTarget, InsideTarget),
                               InputEvent::TouchBegan(1, OutsideTarget, OutsideTarget)};
    toGame.Clear();
    CHECK(
        filter.Filter(*fixture.client, fixture.viewport, Span<const InputEvent>(both, 2), toGame));
    input::InputState game;
    game.BeginFrame(toGame.View());
    input::TouchGestureRecognizer recognizer;
    constexpr float GestureFrameSeconds = 0.05f;
    recognizer.Update(game, GestureFrameSeconds);
    CHECK(game.TouchCount() == 1 && !recognizer.Gesture(input::TouchGesture::Pinch).active);
    CHECK(!pass(InputEvent::TouchEnded(0, InsideTarget, InsideTarget)));
    CHECK(pass(InputEvent::TouchEnded(1, OutsideTarget, OutsideTarget)));
    CHECK(fixture.viewport.PlayerLayer(player)->RemoveChild(*target.Value()));
}

// 커서가 World 위에 있는지다(TouchInput 5.5절): 자리를 모름, 화면 UI, 창 나감, 손가락과 섞임, 커서
// 숨김, 숨기고 끄는 동안.
TEST(UiWorld_GameViewportTellsWhetherTheCursorIsOverTheWorld) {
    ViewportFixture fixture;
    REQUIRE(fixture.Start());
    auto* subsystem = fixture.Subsystem();
    REQUIRE(subsystem->Attach(fixture.viewport));
    auto& viewport = fixture.viewport;
    const ObjectHandle player = fixture.Player(0);
    REQUIRE(fixture.SetMode(player, InputModeGameAndUi{}));
    REQUIRE(viewport.SetPlayerCursor(player, true, true));
    auto target = fixture.PlaceTarget(player);
    REQUIRE(target);
    using input::InputEvent;
    const auto route = [&](const InputEvent& event) noexcept {
        (void)RouteOf(viewport, player, event);
    };
    InputEvent leave;
    leave.type = input::InputEventType::MouseLeave;

    CHECK(!viewport.IsCursorOverWorld());
    route(InputEvent::MouseMove(OutsideTarget, OutsideTarget));
    CHECK(viewport.IsCursorOverWorld());
    route(InputEvent::MouseMove(InsideTarget, InsideTarget));
    CHECK(!viewport.IsCursorOverWorld());

    // 손가락은 마우스 커서의 자리를 바꾸지 않는다.
    route(InputEvent::TouchBegan(0, OutsideTarget, OutsideTarget));
    CHECK(!viewport.IsCursorOverWorld());
    route(InputEvent::TouchEnded(0, OutsideTarget, OutsideTarget));
    route(InputEvent::MouseMove(OutsideTarget, OutsideTarget));
    route(InputEvent::TouchBegan(0, InsideTarget, InsideTarget));
    CHECK(viewport.IsCursorOverWorld());
    route(InputEvent::TouchEnded(0, InsideTarget, InsideTarget));

    CHECK(viewport.NoteWindowEvent(player, leave));
    CHECK(!viewport.IsCursorOverWorld());
    route(InputEvent::MouseMove(OutsideTarget, OutsideTarget));
    CHECK(viewport.IsCursorOverWorld());

    // 눌러 끄느라 커서를 숨긴 동안은 누른 자리로 답한다.
    route(MouseEvent(input::InputEventType::MouseDown, OutsideTarget, input::MouseButton::Left));
    REQUIRE(viewport.IsCaptured());
    CHECK(viewport.IsCursorOverWorld());
    route(MouseEvent(input::InputEventType::MouseUp, OutsideTarget, input::MouseButton::Left));
    CHECK(viewport.IsCursorOverWorld());

    // PlayerController가 커서를 숨기면 가리키는 것이 없다.
    // UI focus가 남아 있으면 커서가 보이므로(CursorShown) 비운다.
    REQUIRE(viewport.SetPlayerCursor(player, true, false));
    REQUIRE(viewport.ClearUserFocus(player));
    CHECK(!viewport.IsCursorOverWorld());
    CHECK(viewport.PlayerLayer(player)->RemoveChild(*target.Value()));
}

// UG2b 리뷰 M1: UI 처리기가 다른 플레이어를 지워도 거르기는 플레이어를 다시 모아 지운 플레이어의
// 패드 사건을 게임에 그대로 주고, 남은 플레이어만 Sync한다.
TEST(UiWorld_GameInputFilterHandlerRemovesAnotherPlayer) {
    ViewportFixture fixture;
    REQUIRE(fixture.Start());
    auto* subsystem = fixture.Subsystem();
    REQUIRE(subsystem->Attach(fixture.viewport));
    const ObjectHandle first = fixture.Player(0);
    auto second = fixture.AddPlayer(1);
    REQUIRE(second);
    REQUIRE(fixture.SetMode(first, InputModeGameAndUi{}));
    auto stack = fixture.PlaceStack(second.Value(), 0);
    REQUIRE(stack);
    REQUIRE(fixture.PushScreen(stack.Value(), MenuConfig()));
    auto target = fixture.PlaceRemovingTarget(first);
    REQUIRE(target);

    handlerRemoval = HandlerPlayerRemoval{fixture.client.Get(), second.Value(),
                                          fixture.viewport.PlayerLayer(second.Value()),
                                          stack.Value().element.Get()};
    input::GamepadSnapshot pad;
    pad.connected = true;
    pad.buttons = 1u << static_cast<uint32>(input::GamepadButton::South);
    const input::InputEvent events[] = {MouseEvent(input::InputEventType::MouseDown, InsideTarget),
                                        input::InputEvent::Gamepad(1, pad)};
    GameInputFilter filter;
    Array<input::InputEvent> toGame(fixture.allocator);
    const bool filtered = static_cast<bool>(filter.Filter(
        *fixture.client, fixture.viewport, Span<const input::InputEvent>(events, 2), toGame));
    const HandlerPlayerRemoval removal = handlerRemoval;
    handlerRemoval = {};
    CHECK(filtered);
    CHECK(removal.calls == 1 && removal.result == ErrorCode::None);
    // 누름은 UI가 받았고, 지운 플레이어의 패드 사건은 그대로 게임에 간다(단추가 남는다).
    REQUIRE(toGame.Size() == 1);
    CHECK(toGame[0].type == input::InputEventType::GamepadState);
    CHECK(toGame[0].gamepad.buttons == pad.buttons);
    CHECK(fixture.viewport.PlayerLayer(first)->RemoveChild(*target.Value()));
    // 지운 플레이어의 layer는 이미 없다 — 스택만 비운다.
    CHECK(fixture.ReleaseStack(stack.Value()));
}

// UG2b 2차 리뷰 M1: UI 처리기가 라우팅 중인 플레이어 자신을 지워도 Fatal 없이 그 사건은 UI 몫으로
// 끝나고, 다음 사건부터 그 플레이어가 없어 게임에 그대로 간다.
TEST(UiWorld_GameInputFilterHandlerRemovesItsOwnPlayer) {
    ViewportFixture fixture;
    REQUIRE(fixture.Start());
    auto* subsystem = fixture.Subsystem();
    REQUIRE(subsystem->Attach(fixture.viewport));
    auto second = fixture.AddPlayer(1);
    REQUIRE(second);
    REQUIRE(fixture.SetMode(fixture.Player(0), InputModeGameAndUi{}));
    REQUIRE(fixture.SetMode(second.Value(), InputModeGameAndUi{}));
    const ObjectHandle first = fixture.Player(0);
    auto target = fixture.PlaceRemovingTarget(first);
    REQUIRE(target);

    handlerRemoval = HandlerPlayerRemoval{
        fixture.client.Get(), first, fixture.viewport.PlayerLayer(first), target.Value().Get()};
    const input::InputEvent events[] = {MouseEvent(input::InputEventType::MouseDown, InsideTarget),
                                        input::InputEvent::KeyDown(input::Key::W)};
    GameInputFilter filter;
    Array<input::InputEvent> toGame(fixture.allocator);
    const bool filtered = static_cast<bool>(filter.Filter(
        *fixture.client, fixture.viewport, Span<const input::InputEvent>(events, 2), toGame));
    const HandlerPlayerRemoval removal = handlerRemoval;
    handlerRemoval = {};
    CHECK(filtered);
    CHECK(removal.calls == 1 && removal.result == ErrorCode::None);
    CHECK(!fixture.viewport.PlayerLayer(first));
    // 누름은 UI가 받았다. 키보드는 이제 첫 LocalPlayer(둘째)의 것이고 그 UI가 받지 않아 게임에
    // 간다.
    REQUIRE(toGame.Size() == 1);
    CHECK(toGame[0].type == input::InputEventType::KeyDown && toGame[0].key == input::Key::W);
    CHECK(fixture.Player(0) == second.Value());
}

// UG2b 2차 리뷰 L3: MaxPlayers를 넘는 플레이어는 모으지 않는다 — 그 PlayerScreenUi는 Sync되지 않아
// 원하는 이동 무시가 PC에 걸리지 않는다.
TEST(UiWorld_GameInputFilterSkipsPlayersPastTheLimit) {
    ViewportFixture fixture;
    REQUIRE(fixture.Start());
    auto* subsystem = fixture.Subsystem();
    REQUIRE(subsystem->Attach(fixture.viewport));
    ObjectHandle last;
    for (int32 id = 1; id <= static_cast<int32>(GameInputFilter::MaxPlayers); ++id) {
        auto added = fixture.AddPlayer(id);
        REQUIRE(added);
        last = added.Value();
    }

    const ObjectHandle first = fixture.Player(0);
    PlayerScreenUi* firstScreens = fixture.ScreenUi(first);
    PlayerScreenUi* lastScreens = fixture.ScreenUi(last);
    REQUIRE(firstScreens != nullptr && lastScreens != nullptr);
    firstScreens->SetIgnoreMoveInput(true);
    lastScreens->SetIgnoreMoveInput(true);
    GameInputFilter filter;
    Array<input::InputEvent> toGame(fixture.allocator);
    REQUIRE(filter.Filter(*fixture.client, fixture.viewport, {}, toGame));
    CHECK(toGame.IsEmpty());
    CHECK(fixture.ControllerIgnoresMove(first));
    CHECK(!fixture.ControllerIgnoresMove(last));
}

namespace {

constexpr Guid ScreenActionContextId{0x55473243, 0x10};

// 화면에 동작 처리기를 묶는다(handled가 거짓이면 화면이 처리하지 않는다).
bool ScreenActionBind(ViewportFixture& fixture, ObjectHandle screen, Guid action, uint32& calls,
                      bool handled) noexcept {
    ObjectRegistry& objects = fixture.engine->Objects();
    const auto access = objects.OwnerAccess();
    ObjectAccessScope scope(access);
    auto resolved = objects.ResolveForWrite<ui::Screen>(access, screen);
    return resolved && resolved.Value().Get().Value()->BindAction(
                           action, Delegate<bool()>::CreateLambda([&calls, handled]() noexcept {
                               ++calls;
                               return handled;
                           }));
}

// action마다 키 이름 하나를 묶은 컨텍스트 bundle이다.
bool ScreenActionBundle(Allocator& allocator, Span<const Guid> actions,
                        Span<const char* const> keys, input::InputContextBundle& bundle) noexcept {
    bundle.id = ScreenActionContextId;
    for (usize index = 0; index < actions.Size(); ++index) {
        input::InputActionData data(allocator);
        data.id = actions[index];
        input::InputBinding binding(allocator);
        binding.action = actions[index];
        if (!bundle.actions.TryPushBack(Move(data)) || !binding.key.TryAssign(keys[index]) ||
            !bundle.data.bindings.TryPushBack(Move(binding))) {
            return false;
        }
    }

    return true;
}

// 그 플레이어 PC 평가기에 컨텍스트를 넣거나(처음) 바꾸고 바로 다시 만든다.
bool ScreenActionSetContext(ViewportFixture& fixture, ObjectHandle player, Span<const Guid> actions,
                            Span<const char* const> keys) noexcept {
    input::InputContextBundle bundle(fixture.allocator);
    if (!ScreenActionBundle(fixture.allocator, actions, keys, bundle)) {
        return false;
    }

    bool applied = false;
    (void)fixture.client->WithInstance([&](GameInstance& instance) noexcept {
        ObjectHandle controller;
        (void)instance.WithLocalPlayer(player, [&](LocalPlayer& local) noexcept {
            controller = local.PlayerControllerHandle();
        });
        World* world = instance.CurrentWorld();
        if (world == nullptr || controller.IsNull()) {
            return;
        }

        (void)world->With<PlayerController>(controller, [&](PlayerController& pc) noexcept {
            input::PlayerActionInput& input = pc.ActionInput();
            auto changed = input.HasContext(ScreenActionContextId)
                               ? input.UpdateContext(Move(bundle))
                               : input.AddContext(Move(bundle), 0);
            applied = changed && input.ApplyPendingChanges(input::InputState{}, 0, nullptr);
        });
    });
    return applied;
}

// 사건을 걸러 게임 몫을 돌려준다(실패하면 빈 배열 — CHECK가 실패를 적는다).
Array<input::InputEvent> ScreenActionFilter(ViewportFixture& fixture, GameInputFilter& filter,
                                            Span<const input::InputEvent> events) noexcept {
    Array<input::InputEvent> toGame(fixture.allocator);
    CHECK(filter.Filter(*fixture.client, fixture.viewport, events, toGame));
    return toGame;
}

} // namespace

// UG2c1: 게임 경로의 화면 동작 키는 그 PC 평가기의 바인딩이다. 화면이 처리한 동작의 키는 게임에
// 가지 않고, 처리하지 않은 동작·mapping 없는 키는 게임에 간다. UI가 처리한 누름은 동작에 맞추지
// 않는다. 리바인딩은 다음 Sync부터 따른다.
TEST(UiWorld_ScreenActionKeysComeFromControllerBindings) {
    ViewportFixture fixture;
    REQUIRE(fixture.Start());
    auto* subsystem = fixture.Subsystem();
    REQUIRE(subsystem->Attach(fixture.viewport));
    const ObjectHandle player = fixture.Player(0);
    REQUIRE(fixture.SetMode(player, InputModeGameAndUi{}));
    auto stack = fixture.PlaceStack(player, 0);
    REQUIRE(stack);
    ui::ScreenInputConfig config;
    config.mode = ui::ScreenInputMode::GameAndMenu;
    auto screen = fixture.PushScreen(stack.Value(), config);
    REQUIRE(screen);
    auto target = fixture.PlaceTarget(player);
    REQUIRE(target);

    constexpr Guid confirm{0x55473243, 0x11};
    constexpr Guid pass{0x55473243, 0x12};
    constexpr Guid jump{0x55473243, 0x13};
    constexpr Guid click{0x55473243, 0x14};
    uint32 confirms = 0;
    uint32 passes = 0;
    uint32 clicks = 0;
    REQUIRE(ScreenActionBind(fixture, screen.Value(), confirm, confirms, true));
    REQUIRE(ScreenActionBind(fixture, screen.Value(), pass, passes, false));
    REQUIRE(ScreenActionBind(fixture, screen.Value(), click, clicks, true));
    PlayerScreenUi* screens = fixture.ScreenUi(player);
    REQUIRE(screens != nullptr);
    REQUIRE(screens->AddActionMapping({Guid{}, confirm, 0}));
    REQUIRE(screens->AddActionMapping({Guid{}, pass, 0}));
    REQUIRE(screens->AddActionMapping({Guid{}, click, 0}));
    CHECK(screens->AddActionMapping({Guid{}, click, 1}).Error() == ErrorCode::AlreadyExists);
    const Guid actions[] = {confirm, pass, jump, click};
    const char* const keys[] = {"E", "Q", "SpaceBar", "LeftMouseButton"};
    REQUIRE(ScreenActionSetContext(fixture, player, Span<const Guid>(actions, 4),
                                   Span<const char* const>(keys, 4)));

    GameInputFilter filter;
    // 첫 프레임: Sync가 키 테이블을 복사하기 전이라 E는 아직 게임에 간다.
    const input::InputEvent firstFrame[] = {input::InputEvent::KeyDown(input::Key::E),
                                            input::InputEvent::KeyUp(input::Key::E)};
    auto toGame = ScreenActionFilter(fixture, filter, Span<const input::InputEvent>(firstFrame, 2));
    CHECK(toGame.Size() == 2 && confirms == 0);

    const input::InputEvent keysFrame[] = {
        input::InputEvent::KeyDown(input::Key::E),     input::InputEvent::KeyUp(input::Key::E),
        input::InputEvent::KeyDown(input::Key::Q),     input::InputEvent::KeyUp(input::Key::Q),
        input::InputEvent::KeyDown(input::Key::Space), input::InputEvent::KeyUp(input::Key::Space)};
    toGame = ScreenActionFilter(fixture, filter, Span<const input::InputEvent>(keysFrame, 6));
    CHECK(confirms == 1 && passes == 1);
    // E 누름은 화면이 처리해 놓음까지 UI 몫이다. 처리하지 않은 Q와 mapping 없는 스페이스는 간다.
    REQUIRE(toGame.Size() == 4);
    CHECK(toGame[0].key == input::Key::Q && toGame[1].key == input::Key::Q);
    CHECK(toGame[2].key == input::Key::Space && toGame[3].key == input::Key::Space);

    // UI(대상)가 처리한 왼쪽 누름은 동작에 맞추지 않는다. 대상 밖 누름은 화면 동작이다.
    const input::InputEvent mouseFrame[] = {
        MouseEvent(input::InputEventType::MouseDown, InsideTarget),
        MouseEvent(input::InputEventType::MouseUp, InsideTarget),
        MouseEvent(input::InputEventType::MouseDown, OutsideTarget),
        MouseEvent(input::InputEventType::MouseUp, OutsideTarget)};
    toGame = ScreenActionFilter(fixture, filter, Span<const input::InputEvent>(mouseFrame, 4));
    CHECK(clicks == 1 && target.Value()->presses == 1);
    CHECK(toGame.IsEmpty());

    // 리바인딩: confirm을 R로 바꾸면 Sync 뒤부터 R이 화면 동작이고 E는 게임에 간다.
    const char* const rebound[] = {"R", "Q", "SpaceBar", "LeftMouseButton"};
    REQUIRE(ScreenActionSetContext(fixture, player, Span<const Guid>(actions, 4),
                                   Span<const char* const>(rebound, 4)));
    (void)ScreenActionFilter(fixture, filter, {});
    const input::InputEvent reboundFrame[] = {
        input::InputEvent::KeyDown(input::Key::E), input::InputEvent::KeyUp(input::Key::E),
        input::InputEvent::KeyDown(input::Key::R), input::InputEvent::KeyUp(input::Key::R)};
    toGame = ScreenActionFilter(fixture, filter, Span<const input::InputEvent>(reboundFrame, 4));
    CHECK(confirms == 2);
    REQUIRE(toGame.Size() == 2);
    CHECK(toGame[0].key == input::Key::E && toGame[1].key == input::Key::E);

    REQUIRE(screens->RemoveActionMapping(Guid{}, confirm));
    CHECK(screens->RemoveActionMapping(Guid{}, confirm).Error() == ErrorCode::NotFound);
    CHECK(fixture.viewport.PlayerLayer(player)->RemoveChild(*target.Value()));
    CHECK(fixture.Unplace(player, stack.Value()));
}

// UG2c1: 라우터가 나중에 만들어져도(컨테이너 Element가 늦게 생김) 앞서 더한 화면 동작을 받는다.
TEST(UiWorld_ScreenActionMappingReachesLaterRouters) {
    ViewportFixture fixture;
    REQUIRE(fixture.Start());
    auto* subsystem = fixture.Subsystem();
    REQUIRE(subsystem->Attach(fixture.viewport));
    const ObjectHandle player = fixture.Player(0);
    REQUIRE(fixture.SetMode(player, InputModeGameAndUi{}));
    PlayerScreenUi* screens = fixture.ScreenUi(player);
    REQUIRE(screens != nullptr);
    constexpr Guid confirm{0x55473243, 0x21};
    REQUIRE(screens->AddActionMapping({Guid{}, confirm, 0}));
    CHECK(screens->AddActionMapping({Guid{}, Guid{}, 0}).Error() == ErrorCode::InvalidArgument);
    const Guid actions[] = {confirm};
    const char* const keys[] = {"E"};
    REQUIRE(ScreenActionSetContext(fixture, player, Span<const Guid>(actions, 1),
                                   Span<const char* const>(keys, 1)));

    auto stack = fixture.PlaceStack(player, 0);
    REQUIRE(stack);
    ui::ScreenInputConfig config;
    config.mode = ui::ScreenInputMode::GameAndMenu;
    auto screen = fixture.PushScreen(stack.Value(), config);
    REQUIRE(screen);
    uint32 confirms = 0;
    REQUIRE(ScreenActionBind(fixture, screen.Value(), confirm, confirms, true));
    GameInputFilter filter;
    (void)ScreenActionFilter(fixture, filter, {});
    REQUIRE(screens->ActiveRouter() != nullptr);
    CHECK(screens->ActiveRouter()->Mappings().Size() == 1);
    const input::InputEvent frame[] = {input::InputEvent::KeyDown(input::Key::E)};
    auto toGame = ScreenActionFilter(fixture, filter, Span<const input::InputEvent>(frame, 1));
    CHECK(confirms == 1 && toGame.IsEmpty());
    CHECK(fixture.Unplace(player, stack.Value()));
}

namespace {

constexpr Guid ScreenInfoContextId{0x55473342, 0x10};
constexpr TextLiteral ScreenInfoConfirmText = Loc("Test.UiWorld.Confirm", "Confirm");
constexpr TextLiteral ScreenInfoMapText = Loc("Test.UiWorld.Map", "Map");
constexpr TextLiteral ScreenInfoLeaveText = Loc("Test.UiWorld.Leave", "Leave");

// 시험 컨텍스트의 액션 하나다(key 이름은 둘까지, 없으면 null). priority가 0이 아니거나 generic이
// 거짓이면 액션 설정에 ScreenActionMetadata를 넣는다.
struct ScreenInfoAction {
    Guid action;
    const char* firstKey = nullptr;
    const char* secondKey = nullptr;
    int32 priority = 0;
    const TextLiteral* description = nullptr;
    bool generic = true;
    input::InputValueType valueType = input::InputValueType::Boolean;
};

// 그 플레이어 PC에서 fn(PlayerController&)을 부른다(PC를 풀었으면 참).
template <class Fn>
bool ScreenInfoWithController(ViewportFixture& fixture, ObjectHandle player, Fn&& fn) noexcept {
    bool called = false;
    (void)fixture.client->WithInstance([&](GameInstance& instance) noexcept {
        ObjectHandle controller;
        (void)instance.WithLocalPlayer(player, [&](LocalPlayer& local) noexcept {
            controller = local.PlayerControllerHandle();
        });
        World* world = instance.CurrentWorld();
        if (world == nullptr || controller.IsNull()) {
            return;
        }

        (void)world->With<PlayerController>(
            controller, [&](PlayerController& pc) noexcept { called = fn(pc); });
    });
    return called;
}

// actions로 컨텍스트 bundle을 만들어 그 PC 평가기에 넣거나(처음) 바꾸고 바로 다시 만든다.
bool ScreenInfoSetContext(ViewportFixture& fixture, ObjectHandle player,
                          Span<const ScreenInfoAction> actions) noexcept {
    static const char* const mappingNames[] = {"InfoA", "InfoB", "InfoC", "InfoD",
                                               "InfoE", "InfoF", "InfoG", "InfoH"};
    Allocator& allocator = fixture.allocator;
    input::InputContextBundle bundle(allocator);
    bundle.id = ScreenInfoContextId;
    for (usize index = 0; index < actions.Size(); ++index) {
        const ScreenInfoAction& entry = actions[index];
        input::InputActionData data(allocator);
        data.id = entry.action;
        if (entry.description != nullptr) {
            data.settings.description = *entry.description;
        }

        data.settings.valueType = entry.valueType;
        if (entry.priority != 0 || !entry.generic) {
            if (index >= sizeof(mappingNames) / sizeof(mappingNames[0])) {
                return false;
            }

            input::PlayerMappingSettings& mapping =
                data.settings.mappingSettings.Emplace(allocator);
            if (!mapping.name.TryAssign(mappingNames[index]) ||
                !mapping.metadata.Emplace<ui::ScreenActionMetadata>(fixture.engine->Types(),
                                                                    allocator)) {
                return false;
            }

            ui::ScreenActionMetadata* metadata = mapping.metadata.Get<ui::ScreenActionMetadata>();
            metadata->navBarPriority = entry.priority;
            metadata->isGenericInputAction = entry.generic;
        }

        if (!bundle.actions.TryPushBack(Move(data))) {
            return false;
        }

        const char* const keys[] = {entry.firstKey, entry.secondKey};
        for (const char* key : keys) {
            if (key == nullptr) {
                continue;
            }

            input::InputBinding binding(allocator);
            binding.action = entry.action;
            if (!binding.key.TryAssign(key) || !bundle.data.bindings.TryPushBack(Move(binding))) {
                return false;
            }
        }
    }

    return ScreenInfoWithController(fixture, player, [&](PlayerController& pc) noexcept {
        input::PlayerActionInput& input = pc.ActionInput();
        auto changed = input.HasContext(ScreenInfoContextId) ? input.UpdateContext(Move(bundle))
                                                             : input.AddContext(Move(bundle), 0);
        return changed && input.ApplyPendingChanges(input::InputState{}, 0, nullptr);
    });
}

// 화면에 표시 값과 함께 처리하는 바인딩을 묶는다.
bool ScreenInfoBind(ViewportFixture& fixture, ObjectHandle screen, Guid action,
                    const ui::ScreenActionDisplay& display) noexcept {
    ObjectRegistry& objects = fixture.engine->Objects();
    const auto access = objects.OwnerAccess();
    ObjectAccessScope scope(access);
    auto resolved = objects.ResolveForWrite<ui::Screen>(access, screen);
    return resolved &&
           resolved.Value().Get().Value()->BindAction(
               action, Delegate<bool()>::CreateLambda([]() noexcept { return true; }), display);
}

// 화면을 fn(ui::Screen&)으로 고친다.
template <class Fn>
bool ScreenInfoEdit(ViewportFixture& fixture, ObjectHandle screen, Fn&& fn) noexcept {
    ObjectRegistry& objects = fixture.engine->Objects();
    const auto access = objects.OwnerAccess();
    ObjectAccessScope scope(access);
    auto resolved = objects.ResolveForWrite<ui::Screen>(access, screen);
    if (!resolved) {
        return false;
    }

    fn(*resolved.Value().Get().Value());
    return true;
}

// 메뉴 입력 설정(GameAndMenu — 맞지 않은 누름을 막지 않는다)의 화면을 올린다.
Result<ObjectHandle> ScreenInfoPush(ViewportFixture& fixture,
                                    const PlacedScreenStack& stack) noexcept {
    ui::ScreenInputConfig config;
    config.mode = ui::ScreenInputMode::GameAndMenu;
    return fixture.PushScreen(stack, config);
}

} // namespace

// UG3b2(51.7절 UG3b 4항): 활성 화면의 표시 동작은 domain이 맞고 화면에 바인딩이 있으며 표시하는
// 것이다. 면제 장치가 아니면 지금 장치의 key가 없는 동작을 빼고(기본은 패드만), 뒤로 key 동작은
// 끝, 그다음 navBarPriority 오름차순, 같으면 mapping 순서다. 화면 뒤로 항목은 맨 끝이다. Touch에서
// key가 없으면 키보드 key로 뒤로를 판정한다. 평가기 테이블에 없는 action은 이름·key 없이 남는다.
// mapping에 없는 액션·주입 전용 액션도 InfoFor가 답한다.
TEST(UiWorld_PlayerScreenInfoGathersActiveScreenActions) {
    ViewportFixture fixture;
    REQUIRE(fixture.Start());
    REQUIRE(fixture.Subsystem()->Attach(fixture.viewport));
    const ObjectHandle player = fixture.Player(0);
    REQUIRE(fixture.SetMode(player, InputModeGameAndUi{}));
    auto stack = fixture.PlaceStack(player, 0);
    REQUIRE(stack);
    auto screen = ScreenInfoPush(fixture, stack.Value());
    REQUIRE(screen);

    constexpr Guid confirm{0x55473342, 1};
    constexpr Guid cancel{0x55473342, 2};
    constexpr Guid inventory{0x55473342, 3};
    constexpr Guid hidden{0x55473342, 4};
    constexpr Guid foreign{0x55473342, 5};
    constexpr Guid unbound{0x55473342, 6};
    constexpr Guid map{0x55473342, 7};
    constexpr Guid jump{0x55473342, 8};
    constexpr Guid injected{0x55473342, 9};
    constexpr Guid otherDomain{0x55473342, 0x20};
    const ScreenInfoAction table[] = {
        {confirm, "E", "Gamepad_FaceButton_Bottom", 5, &ScreenInfoConfirmText},
        {cancel, "Escape", "Gamepad_FaceButton_Right"},
        {inventory, "I", nullptr, 1},
        {hidden, "H"},
        {foreign, "F"},
        {unbound, "U"},
        {jump, "SpaceBar"}};
    REQUIRE(ScreenInfoSetContext(fixture, player, table));
    ui::ScreenActionDisplay plain;
    ui::ScreenActionDisplay hiddenDisplay;
    hiddenDisplay.displayInActionBar = false;
    ui::ScreenActionDisplay mapDisplay;
    mapDisplay.displayName = ScreenInfoMapText;
    const Guid plainBound[] = {confirm, cancel, inventory, foreign};
    for (const Guid& action : plainBound) {
        REQUIRE(ScreenInfoBind(fixture, screen.Value(), action, plain));
    }

    REQUIRE(ScreenInfoBind(fixture, screen.Value(), hidden, hiddenDisplay));
    REQUIRE(ScreenInfoBind(fixture, screen.Value(), map, mapDisplay));
    REQUIRE(ScreenInfoEdit(fixture, screen.Value(), [](ui::Screen& value) noexcept {
        value.SetDisplayBackInActionBar(true);
    }));
    PlayerScreenUi* screens = fixture.ScreenUi(player);
    REQUIRE(screens != nullptr);
    const ui::ScreenActionMapping mappings[] = {{Guid{}, confirm, 0},      {Guid{}, cancel, 0},
                                                {Guid{}, inventory, 0},    {Guid{}, hidden, 0},
                                                {otherDomain, foreign, 0}, {Guid{}, unbound, 0},
                                                {Guid{}, map, 0}};
    for (const ui::ScreenActionMapping& mapping : mappings) {
        REQUIRE(screens->AddActionMapping(mapping));
    }

    SharedPtr<PlayerScreenInfo> info = screens->Info();
    REQUIRE(info);
    CHECK(info->Player() == player);
    GameInputFilter filter;
    (void)ScreenActionFilter(fixture, filter, {});
    const auto viewportUser = fixture.viewport.PlayerUser(player);
    REQUIRE(viewportUser);
    CHECK(info->UserIndex() == viewportUser.Value());

    const input::InputKey escape = input::InputKey::FromKey(input::Key::Escape);
    const input::InputKey east = input::InputKey::FromGamepadButton(input::GamepadButton::East);
    Span<const ui::BoundScreenAction> actions = info->Actions();
    REQUIRE(actions.Size() == 5);
    CHECK(actions[0].action == map && actions[0].key.kind == input::InputKeyKind::None);
    CHECK(actions[0].displayName.SourcePattern() == ScreenInfoMapText.Source());
    CHECK(actions[1].action == inventory && actions[1].navBarPriority == 1);
    CHECK(actions[1].key == input::InputKey::FromKey(input::Key::I));
    CHECK(actions[2].action == confirm && actions[2].navBarPriority == 5);
    CHECK(actions[2].key == input::InputKey::FromKey(input::Key::E));
    CHECK(actions[2].displayName.SourcePattern() == ScreenInfoConfirmText.Source());
    CHECK(actions[2].screen == screen.Value() && !actions[2].back);
    CHECK(actions[3].action == cancel && actions[3].key == escape && !actions[3].back);
    CHECK(actions[4].back && actions[4].action == Guid{} && actions[4].key == escape);
    CHECK(actions[4].displayName.SourcePattern() == StringView("Back"));

    // 패드: 면제가 아니라 패드 key가 없는 동작(inventory·map)이 빠진다.
    info->DeviceState()->SetDevice(ui::ScreenInputDevice::Gamepad);
    (void)ScreenActionFilter(fixture, filter, {});
    actions = info->Actions();
    REQUIRE(actions.Size() == 3);
    CHECK(actions[0].action == confirm &&
          actions[0].key == input::InputKey::FromGamepadButton(input::GamepadButton::South));
    CHECK(actions[1].action == cancel && actions[1].key == east);
    CHECK(actions[2].back && actions[2].key == east);

    // Touch: 면제라 key 없이 남고, 터치 key가 없는 cancel은 키보드 key(Escape)로 뒤로다.
    info->DeviceState()->SetDevice(ui::ScreenInputDevice::Touch);
    (void)ScreenActionFilter(fixture, filter, {});
    actions = info->Actions();
    REQUIRE(actions.Size() == 5);
    CHECK(actions[0].action == map && actions[1].action == inventory);
    CHECK(actions[2].action == confirm && actions[2].key.kind == input::InputKeyKind::None);
    CHECK(actions[3].action == cancel);
    CHECK(actions[4].back && actions[4].key == input::InputKey::FromKey(input::Key::Back));

    // mapping에 없는 액션과 주입 전용 액션도 표시 자료가 있다(평가기 테이블의 모든 action).
    ui::ScreenActionInfo actionInfo(fixture.allocator);
    auto known = info->InfoFor(jump, actionInfo);
    REQUIRE(known);
    CHECK(known.Value() && actionInfo.keys.Size() == 1);
    CHECK(!info->InfoFor(injected, actionInfo).Value());
    REQUIRE(ScreenInfoWithController(fixture, player, [&](PlayerController& pc) noexcept {
        input::InputActionData injectOnly(fixture.allocator);
        injectOnly.id = injected;
        injectOnly.settings.description = ScreenInfoLeaveText;
        return static_cast<bool>(
            pc.ActionInput().InjectValue(injectOnly, input::InputValue::FromBool(true)));
    }));
    (void)ScreenActionFilter(fixture, filter, {});
    known = info->InfoFor(injected, actionInfo);
    REQUIRE(known);
    CHECK(known.Value() && actionInfo.description.SourcePattern() == ScreenInfoLeaveText.Source());
    CHECK(fixture.Unplace(player, stack.Value()));
}

// UG3b2(51.7절 UG3b 6항): 리바인딩·장치·같은 패드 이름 다시 정함·domain·뒤로 표시·mapping·화면·PC
// 바뀜이 그 Sync에 알림을 한 번 내고, 바뀜이 없으면 알리지 않는다. 한 프레임의 여러 바뀜도 한
// 번이다.
TEST(UiWorld_PlayerScreenInfoNotifiesOncePerChange) {
    ViewportFixture fixture;
    REQUIRE(fixture.Start());
    REQUIRE(fixture.Subsystem()->Attach(fixture.viewport));
    const ObjectHandle player = fixture.Player(0);
    REQUIRE(fixture.SetMode(player, InputModeGameAndUi{}));
    auto stack = fixture.PlaceStack(player, 0);
    REQUIRE(stack);
    auto screen = ScreenInfoPush(fixture, stack.Value());
    REQUIRE(screen);
    constexpr Guid confirm{0x55473342, 0x31};
    constexpr Guid extra{0x55473342, 0x32};
    const ScreenInfoAction first[] = {{confirm, "E"}};
    REQUIRE(ScreenInfoSetContext(fixture, player, first));
    REQUIRE(ScreenInfoBind(fixture, screen.Value(), confirm, ui::ScreenActionDisplay{}));
    PlayerScreenUi* screens = fixture.ScreenUi(player);
    REQUIRE(screens != nullptr);
    REQUIRE(screens->AddActionMapping({Guid{}, confirm, 0}));
    SharedPtr<PlayerScreenInfo> info = screens->Info();
    REQUIRE(info);
    uint32 changes = 0;
    REQUIRE(info->OnChanged().TryAddLambda([&changes]() noexcept { ++changes; }));
    GameInputFilter filter;
    const auto sync = [&]() noexcept { (void)ScreenActionFilter(fixture, filter, {}); };

    sync();
    CHECK(changes == 1 && info->Revision() == 1);
    REQUIRE(info->Actions().Size() == 1);
    sync();
    CHECK(changes == 1);

    // 리바인딩(평가기 BindingRevision).
    const ScreenInfoAction rebound[] = {{confirm, "R"}};
    REQUIRE(ScreenInfoSetContext(fixture, player, rebound));
    sync();
    CHECK(changes == 2);
    REQUIRE(info->Actions().Size() == 1);
    CHECK(info->Actions()[0].key == input::InputKey::FromKey(input::Key::R));

    // 장치, 그리고 같은 패드 이름 다시 정하기(UE도 다시 알린다).
    info->DeviceState()->SetDevice(ui::ScreenInputDevice::Gamepad);
    sync();
    CHECK(changes == 3 && info->Actions().IsEmpty());
    REQUIRE(screens->SetGamepadName(InputIconSettings::GenericGamepad));
    sync();
    CHECK(changes == 4);
    info->DeviceState()->SetDevice(ui::ScreenInputDevice::KeyboardMouse);
    sync();
    CHECK(changes == 5);

    // domain·뒤로 표시(같은 값은 바뀜이 아니다)·mapping.
    REQUIRE(ScreenInfoEdit(fixture, screen.Value(), [](ui::Screen& value) noexcept {
        value.SetActionDomain(Guid{0x55473342, 0x40});
    }));
    sync();
    CHECK(changes == 6);
    REQUIRE(ScreenInfoEdit(fixture, screen.Value(), [](ui::Screen& value) noexcept {
        value.SetDisplayBackInActionBar(true);
    }));
    sync();
    CHECK(changes == 7 && info->Actions().Size() == 2);
    REQUIRE(ScreenInfoEdit(fixture, screen.Value(), [](ui::Screen& value) noexcept {
        value.SetDisplayBackInActionBar(true);
    }));
    sync();
    CHECK(changes == 7);
    REQUIRE(screens->AddActionMapping({Guid{}, extra, 0}));
    sync();
    CHECK(changes == 8);

    // 한 프레임의 두 바뀜은 알림 한 번이다.
    REQUIRE(screens->RemoveActionMapping(Guid{}, extra));
    REQUIRE(ScreenInfoEdit(fixture, screen.Value(),
                           [](ui::Screen& value) noexcept { value.SetActionDomain(Guid{}); }));
    sync();
    CHECK(changes == 9);

    // 화면 바뀜(새 화면이 활성 — 바인딩이 없어 뒤로 항목도 없다).
    auto second = ScreenInfoPush(fixture, stack.Value());
    REQUIRE(second);
    sync();
    CHECK(changes == 10 && info->Actions().IsEmpty());

    // PC 바뀜. PC handle이 없는 동안은 Sync마다 알리지 않고, 표시 자료는 빈다(f09d1ac7b 리뷰 M1).
    screens->Sync(SecondControllerHandle, nullptr);
    CHECK(changes == 11 && info->Revision() == 11);
    screens->Sync(ObjectHandle{}, nullptr);
    CHECK(changes == 12);
    screens->Sync(ObjectHandle{}, nullptr);
    screens->Sync(ObjectHandle{}, nullptr);
    CHECK(changes == 12);
    ui::ScreenActionInfo actionInfo(fixture.allocator);
    auto known = info->InfoFor(confirm, actionInfo);
    REQUIRE(known);
    CHECK(!known.Value());
    CHECK(fixture.Unplace(player, stack.Value()));
}

// UG3c1(51.7절 "UG3c 구현 세부" 2항): 플레이어 목록은 등록 순서이고, 플레이어를 더하거나 지우면 그
// handle로 한 번씩 알린다.
TEST(UiWorld_GameViewportPlayerListAndNotices) {
    ViewportFixture fixture;
    REQUIRE(fixture.Start());
    GameViewportUiSubsystem* subsystem = fixture.Subsystem();
    const ObjectHandle first = fixture.Player(0);
    REQUIRE(subsystem->Players().Size() == 1);
    CHECK(subsystem->Players()[0] == first);
    ObjectHandle added;
    ObjectHandle removed;
    uint32 notices = 0;
    REQUIRE(subsystem->OnPlayerAdded().TryAddLambda([&](ObjectHandle player) noexcept {
        added = player;
        ++notices;
    }));
    REQUIRE(subsystem->OnPlayerRemoved().TryAddLambda([&](ObjectHandle player) noexcept {
        removed = player;
        ++notices;
    }));

    auto second = fixture.AddPlayer(1);
    REQUIRE(second);
    CHECK(notices == 1 && added == second.Value());
    REQUIRE(subsystem->Players().Size() == 2);
    CHECK(subsystem->Players()[0] == first && subsystem->Players()[1] == second.Value());

    REQUIRE(fixture.RemovePlayer(second.Value()));
    CHECK(notices == 2 && removed == second.Value());
    REQUIRE(subsystem->Players().Size() == 1);
    CHECK(subsystem->Players()[0] == first);
}

// UG3b2(51.7절 UG3b 4항): 같은 priority는 mapping 순서이고, 같은 action이 빈 domain과 화면 domain에
// 함께 있으면 두 번 나온다(줄이지 않는다 — 표시줄이 거른다).
TEST(UiWorld_PlayerScreenInfoKeepsMappingOrderAndDomains) {
    ViewportFixture fixture;
    REQUIRE(fixture.Start());
    REQUIRE(fixture.Subsystem()->Attach(fixture.viewport));
    const ObjectHandle player = fixture.Player(0);
    REQUIRE(fixture.SetMode(player, InputModeGameAndUi{}));
    auto stack = fixture.PlaceStack(player, 0);
    REQUIRE(stack);
    auto screen = ScreenInfoPush(fixture, stack.Value());
    REQUIRE(screen);
    constexpr Guid first{0x55473344, 1};
    constexpr Guid second{0x55473344, 2};
    constexpr Guid third{0x55473344, 3};
    constexpr Guid twice{0x55473344, 4};
    constexpr Guid domain{0x55473344, 0x10};
    const ScreenInfoAction table[] = {{first, "A"}, {second, "B"}, {third, "C"}, {twice, "D"}};
    REQUIRE(ScreenInfoSetContext(fixture, player, table));
    const Guid bound[] = {first, second, third, twice};
    for (const Guid& action : bound) {
        REQUIRE(ScreenInfoBind(fixture, screen.Value(), action, ui::ScreenActionDisplay{}));
    }

    REQUIRE(ScreenInfoEdit(fixture, screen.Value(),
                           [&](ui::Screen& value) noexcept { value.SetActionDomain(domain); }));
    PlayerScreenUi* screens = fixture.ScreenUi(player);
    REQUIRE(screens != nullptr);
    const ui::ScreenActionMapping mappings[] = {{Guid{}, third, 0},
                                                {Guid{}, first, 0},
                                                {Guid{}, second, 0},
                                                {domain, twice, 0},
                                                {Guid{}, twice, 0}};
    for (const ui::ScreenActionMapping& mapping : mappings) {
        REQUIRE(screens->AddActionMapping(mapping));
    }

    GameInputFilter filter;
    (void)ScreenActionFilter(fixture, filter, {});
    Span<const ui::BoundScreenAction> actions = screens->Info()->Actions();
    REQUIRE(actions.Size() == 5);
    CHECK(actions[0].action == third && actions[1].action == first && actions[2].action == second);
    CHECK(actions[3].action == twice && actions[3].domain == domain);
    CHECK(actions[4].action == twice && actions[4].domain == Guid{});
    CHECK(fixture.Unplace(player, stack.Value()));
}

// UG3b2(51.7절 "UG3b2 구현 세부" 8항): 플레이어를 지우면 쥔 snapshot의 목록이 비고 Player()가
// null이 되며 한 번 알린다. 장치 상태는 계속 읽을 수 있다.
TEST(UiWorld_PlayerScreenInfoEmptiesWhenThePlayerLeaves) {
    ViewportFixture fixture;
    REQUIRE(fixture.Start());
    REQUIRE(fixture.Subsystem()->Attach(fixture.viewport));
    auto second = fixture.AddPlayer(1);
    REQUIRE(second);
    PlayerScreenUi* screens = fixture.ScreenUi(second.Value());
    REQUIRE(screens != nullptr);
    SharedPtr<PlayerScreenInfo> info = screens->Info();
    REQUIRE(info);
    uint32 changes = 0;
    REQUIRE(info->OnChanged().TryAddLambda([&changes]() noexcept { ++changes; }));
    GameInputFilter filter;
    (void)ScreenActionFilter(fixture, filter, {});
    CHECK(changes == 1 && info->Player() == second.Value());

    REQUIRE(fixture.RemovePlayer(second.Value()));
    CHECK(changes == 2 && info->Revision() == 2);
    CHECK(info->Player().IsNull() && info->Actions().IsEmpty());
    REQUIRE(info->DeviceState());
    CHECK(info->DeviceState()->Device() == ui::ScreenInputDevice::KeyboardMouse);
}

// UG3b2(51.7절 "UG3b2 구현 세부" 6항): CVar `ui.action_bar.ignore_opt_out`가 참이면 표시를 끈
// 바인딩도 모으고, 그 바뀜은 알림을 낸다.
TEST(UiWorld_PlayerScreenInfoIgnoreOptOutShowsHiddenActions) {
    test::config::ConfigFixture settings;
    REQUIRE(GeneratedType<ui::ScreenInputDevice>::Register(settings.types));
    REQUIRE(GeneratedType<InputIconSettings>::Register(settings.types));
    REQUIRE(RegisterInputIconSettings(settings.Context()));
    REQUIRE(settings.Context().Sync());
    ViewportFixture fixture;
    fixture.config.settings = &settings.Context();
    REQUIRE(fixture.Start());
    REQUIRE(fixture.Subsystem()->Attach(fixture.viewport));
    const ObjectHandle player = fixture.Player(0);
    REQUIRE(fixture.SetMode(player, InputModeGameAndUi{}));
    auto stack = fixture.PlaceStack(player, 0);
    REQUIRE(stack);
    auto screen = ScreenInfoPush(fixture, stack.Value());
    REQUIRE(screen);
    constexpr Guid quickSave{0x55473342, 0x51};
    const ScreenInfoAction table[] = {{quickSave, "F5"}};
    REQUIRE(ScreenInfoSetContext(fixture, player, table));
    ui::ScreenActionDisplay hiddenDisplay;
    hiddenDisplay.displayInActionBar = false;
    REQUIRE(ScreenInfoBind(fixture, screen.Value(), quickSave, hiddenDisplay));
    PlayerScreenUi* screens = fixture.ScreenUi(player);
    REQUIRE(screens != nullptr);
    REQUIRE(screens->AddActionMapping({Guid{}, quickSave, 0}));
    SharedPtr<PlayerScreenInfo> info = screens->Info();
    REQUIRE(info);
    uint32 changes = 0;
    REQUIRE(info->OnChanged().TryAddLambda([&changes]() noexcept { ++changes; }));
    GameInputFilter filter;
    (void)ScreenActionFilter(fixture, filter, {});
    CHECK(changes == 1 && info->Actions().IsEmpty());

    REQUIRE(settings.Context().AddAssignment(config::ConfigLayer::Console, "test",
                                             "ui.action_bar.ignore_opt_out", "true"));
    REQUIRE(settings.Context().Sync());
    (void)ScreenActionFilter(fixture, filter, {});
    CHECK(changes == 2);
    REQUIRE(info->Actions().Size() == 1);
    CHECK(info->Actions()[0].action == quickSave);
    CHECK(fixture.Unplace(player, stack.Value()));
}

namespace {

// 표시줄 entry가 보이는 동작이다(시험 비교용 사본).
struct ActionBarEntryView {
    Guid action;
    bool back = false;
    ObjectHandle player;
};

// 엔진 Registry에 소유 플레이어가 정해진 HUD UserWidget을 만들고 트리 root에 표시줄을 둔다. HUD
// 트리에 시험 글꼴 서비스를 준다(entry 단추 트리가 잇는다 — withShaper가 거짓이면 주지 않는다).
Result<ObjectHandle> ActionBarMakeHud(ViewportFixture& fixture, RootRef<ui::UserWidget>& root,
                                      ObjectHandle player,
                                      ClassRef<BoundActionButtonWidget> buttons,
                                      bool withShaper = true) noexcept {
    auto shaper = SharedPtr<ui::FixedTextShaper>::TryMake(fixture.allocator, fixture.allocator);
    if (!shaper) {
        return Result<ObjectHandle>::Failure(shaper.Error());
    }

    auto made = fixture.NewScreen();
    if (!made) {
        return Result<ObjectHandle>::Failure(made.Error());
    }

    root = Move(made.Value());
    ObjectRegistry& objects = fixture.engine->Objects();
    const auto access = objects.OwnerAccess();
    ObjectAccessScope scope(access);
    auto hud = objects.ResolveForWrite<ui::UserWidget>(access, root.Handle());
    if (!hud || !hud.Value().Get().Value()->Initialize(objects) ||
        !hud.Value().Get().Value()->SetOwningPlayer(objects, player)) {
        return Result<ObjectHandle>::Failure(ErrorCode::InvalidArgument);
    }

    auto tree = objects.ResolveForWrite<ui::WidgetTree>(access, hud.Value().Get().Value()->Tree());
    if (!tree) {
        return Result<ObjectHandle>::Failure(tree.Error());
    }

    if (withShaper) {
        tree.Value().Get().Value()->SetTextShaper(shaper.Value());
    }

    auto bar = tree.Value().Get().Value()->ConstructWidget(
        objects, GeneratedType<BoundActionBarWidget>::Id(), "Bar");
    if (!bar || !tree.Value().Get().Value()->SetRoot(objects, bar.Value().Handle())) {
        return Result<ObjectHandle>::Failure(ErrorCode::InvalidArgument);
    }

    auto widget = objects.ResolveForWrite<BoundActionBarWidget>(access, bar.Value().Handle());
    if (!widget) {
        return Result<ObjectHandle>::Failure(widget.Error());
    }

    widget.Value().Get().Value()->SetActionButtonClass(buttons);
    return Result<ObjectHandle>::Success(bar.Value().Handle());
}

// 표시줄 entry들이 보이는 동작이다.
Array<ActionBarEntryView> ActionBarEntries(ViewportFixture& fixture, ObjectHandle bar) noexcept {
    Array<ActionBarEntryView> views(fixture.allocator);
    ObjectRegistry& objects = fixture.engine->Objects();
    const auto access = objects.OwnerAccess();
    ObjectAccessScope scope(access);
    auto widget = objects.Resolve<BoundActionBarWidget>(access, bar);
    if (!widget) {
        return views;
    }

    for (usize index = 0; index < widget.Value().Get().Value()->ChildCount(); ++index) {
        auto entry = widget.Value().Get().Value()->EntryAt(objects, index);
        auto button = entry ? objects.Resolve<BoundActionButtonWidget>(access, entry.Value())
                            : Result<Borrow<BoundActionButtonWidget>>::Failure(entry.Error());
        if (button) {
            const BoundActionButtonWidget& value = *button.Value().Get().Value();
            (void)views.TryPushBack({value.RepresentedAction().action,
                                     value.RepresentedAction().back, value.RepresentedPlayer()});
        }
    }

    return views;
}

// 표시줄 index번 entry 단추를 누른다(실행했으면 참).
bool ActionBarClick(ViewportFixture& fixture, ObjectHandle bar, usize index) noexcept {
    ObjectRegistry& objects = fixture.engine->Objects();
    const auto access = objects.OwnerAccess();
    ObjectAccessScope scope(access);
    ObjectHandle entryHandle;
    {
        auto widget = objects.Resolve<BoundActionBarWidget>(access, bar);
        auto entry = widget ? widget.Value().Get().Value()->EntryAt(objects, index)
                            : Result<ObjectHandle>::Failure(widget.Error());
        if (!entry) {
            return false;
        }

        entryHandle = entry.Value();
    }

    auto button = objects.ResolveForWrite<BoundActionButtonWidget>(access, entryHandle);
    return button && button.Value().Get().Value()->ExecuteRepresentedAction(objects);
}

// 스택의 화면 수다(Element가 없으면 0).
usize ActionBarScreenCount(ViewportFixture& fixture, const PlacedScreenStack& stack) noexcept {
    ObjectRegistry& objects = fixture.engine->Objects();
    ObjectAccessScope scope(objects.OwnerAccess());
    auto widget = objects.ResolveForWrite<ui::ScreenStackWidget>(objects.OwnerAccess(),
                                                                 stack.widget.Handle());
    auto native =
        widget ? widget.Value().Get().Value()->NativeContainer() : SharedPtr<ui::ScreenContainer>{};
    return native ? native->ScreenCount() : 0;
}

// 표시줄 index번 entry 단추의 이름 칸 Text 원문 서식이다(아래 정의).
StringView ActionBarEntryNamePattern(ViewportFixture& fixture, ObjectHandle bar,
                                     usize index) noexcept;

bool ActionBarQueued(ViewportFixture& fixture, ObjectHandle bar) noexcept {
    ObjectRegistry& objects = fixture.engine->Objects();
    ObjectAccessScope scope(objects.OwnerAccess());
    auto widget = objects.Resolve<BoundActionBarWidget>(objects.OwnerAccess(), bar);
    return widget && widget.Value().Get().Value()->IsRebuildQueued();
}

} // namespace

// UG3c3(51.7절 UG3c 2·3항, "UG3c 구현 세부" 6·7항): 표시줄은 붙을 때 바로 활성 화면 동작과 같은
// entry를 만들고(뒤로 항목 끝), 동작이 바뀌면 다음 UI frame에 한 번 다시 만든다. 단추는 바인딩
// 콜백을 부르고, 바인딩이 바뀐 낡은 단추는 아무것도 하지 않는다. 뒤로 단추는 화면 뒤로 가기다.
// 단추 클래스가 없으면 빈 표시줄이다.
TEST(UiWorld_ActionBarFollowsScreenActions) {
    ViewportFixture fixture;
    REQUIRE(fixture.Start());
    GameViewportUiSubsystem* subsystem = fixture.Subsystem();
    REQUIRE(subsystem->Attach(fixture.viewport));
    const ObjectHandle player = fixture.Player(0);
    REQUIRE(fixture.SetMode(player, InputModeGameAndUi{}));
    auto stack = fixture.PlaceStack(player, 0);
    REQUIRE(stack);
    auto screen = ScreenInfoPush(fixture, stack.Value());
    REQUIRE(screen);
    constexpr Guid confirm{0x55473352, 1};
    constexpr Guid save{0x55473352, 2};
    const ScreenInfoAction table[] = {{confirm, "E"}, {save, "F5"}};
    REQUIRE(ScreenInfoSetContext(fixture, player, table));
    uint32 confirms = 0;
    REQUIRE(ScreenActionBind(fixture, screen.Value(), confirm, confirms, true));
    REQUIRE(ScreenInfoEdit(fixture, screen.Value(), [](ui::Screen& value) noexcept {
        value.SetDisplayBackInActionBar(true);
    }));
    PlayerScreenUi* screens = fixture.ScreenUi(player);
    REQUIRE(screens != nullptr);
    REQUIRE(screens->AddActionMapping({Guid{}, confirm, 0}));
    GameInputFilter filter;
    (void)ScreenActionFilter(fixture, filter, {});

    // 글꼴 서비스가 없는 HUD 트리(Sandbox — FT3 전)도 항목을 만든다: 이름 칸은 비고(Warning 한 번
    // — 단추마다) 항목·아이콘·클릭은 그대로다(51.7절 UG3c4c).
    {
        RootRef<ui::UserWidget> hud;
        auto bar = ActionBarMakeHud(
            fixture, hud, player, ClassRef<BoundActionButtonWidget>::Of<BoundActionButtonWidget>(),
            false);
        REQUIRE(bar);
        REQUIRE(subsystem->AddWidgetForPlayer(hud.Handle(), player, WorldlessSlot()));
        auto entries = ActionBarEntries(fixture, bar.Value());
        REQUIRE(entries.Size() == 2);
        CHECK(entries[0].action == confirm && entries[1].back);
        CHECK(ActionBarEntryNamePattern(fixture, bar.Value(), 0).IsEmpty());
        CHECK(ActionBarEntryNamePattern(fixture, bar.Value(), 1).IsEmpty());
        REQUIRE(ActionBarClick(fixture, bar.Value(), 0));
        CHECK(confirms == 1);
        confirms = 0;
        REQUIRE(subsystem->RemoveWidget(hud.Handle()));
        (void)fixture.viewport.App().RunDeferredTeardown();
    }

    {
        RootRef<ui::UserWidget> hud;
        auto bar = ActionBarMakeHud(
            fixture, hud, player, ClassRef<BoundActionButtonWidget>::Of<BoundActionButtonWidget>());
        REQUIRE(bar);
        REQUIRE(subsystem->AddWidgetForPlayer(hud.Handle(), player, WorldlessSlot()));
        auto entries = ActionBarEntries(fixture, bar.Value());
        REQUIRE(entries.Size() == 2);
        CHECK(entries[0].action == confirm && !entries[0].back);
        CHECK(entries[1].back && entries[1].action == Guid{});

        REQUIRE(ActionBarClick(fixture, bar.Value(), 0));
        CHECK(confirms == 1);

        // 동작이 늘면 다음 UI frame에 한 번 다시 만든다.
        uint32 saves = 0;
        REQUIRE(ScreenActionBind(fixture, screen.Value(), save, saves, true));
        REQUIRE(screens->AddActionMapping({Guid{}, save, 0}));
        (void)ScreenActionFilter(fixture, filter, {});
        CHECK(ActionBarQueued(fixture, bar.Value()));
        // 낡은 단추(바인딩이 바뀐 화면)는 아무것도 하지 않는다.
        CHECK(!ActionBarClick(fixture, bar.Value(), 0));
        CHECK(confirms == 1);
        CHECK(ActionBarEntries(fixture, bar.Value()).Size() == 2);
        // 다음 UI frame(프레임 시작 뒤 배치가 프레임 타이머를 돌린다).
        fixture.viewport.App().BeginFrame();
        const Vec2 size(static_cast<float>(ViewportWidth), static_cast<float>(ViewportHeight));
        REQUIRE(fixture.viewport.App().UpdatePaintCache(ui::Geometry::Root(size, {}), 1.0f));
        CHECK(!ActionBarQueued(fixture, bar.Value()));
        entries = ActionBarEntries(fixture, bar.Value());
        REQUIRE(entries.Size() == 3);
        CHECK(entries[0].action == confirm && entries[1].action == save && entries[2].back);
        REQUIRE(ActionBarClick(fixture, bar.Value(), 1));
        CHECK(saves == 1 && confirms == 1);

        // 뒤로 단추는 화면 뒤로 가기다(화면 하나라 스택이 빈다).
        REQUIRE(ActionBarClick(fixture, bar.Value(), 2));
        CHECK(ActionBarScreenCount(fixture, stack.Value()) == 0);
        REQUIRE(subsystem->RemoveWidget(hud.Handle()));
        // HUD를 떼는 것은 명시 해제라 뒤로 간 화면까지 바로 해체한다(21.4절 — 미룬 해체가 없다).
        CHECK(fixture.viewport.App().PendingTeardownCount() == 0);
    }

    // 단추 클래스가 없으면 빈 표시줄이다(Error 한 번).
    {
        RootRef<ui::UserWidget> hud;
        auto bar = ActionBarMakeHud(fixture, hud, player, ClassRef<BoundActionButtonWidget>{});
        REQUIRE(bar);
        REQUIRE(subsystem->AddWidgetForPlayer(hud.Handle(), player, WorldlessSlot()));
        CHECK(ActionBarEntries(fixture, bar.Value()).IsEmpty());
        REQUIRE(subsystem->RemoveWidget(hud.Handle()));
        // 뗀 HUD UserWidget의 해체는 다음 UI frame이다 — 지금 돌린다.
        (void)fixture.viewport.App().RunDeferredTeardown();
    }

    CHECK(fixture.Unplace(player, stack.Value()));
}

namespace {

// 표시줄 index번 entry 단추의 이름 칸 Text 원문 서식이다(없으면 빈 문자열).
StringView ActionBarEntryNamePattern(ViewportFixture& fixture, ObjectHandle bar,
                                     usize index) noexcept {
    ObjectRegistry& objects = fixture.engine->Objects();
    const auto access = objects.OwnerAccess();
    ObjectAccessScope scope(access);
    auto widget = objects.Resolve<BoundActionBarWidget>(access, bar);
    auto entry = widget ? widget.Value().Get().Value()->EntryAt(objects, index)
                        : Result<ObjectHandle>::Failure(widget.Error());
    auto button = entry ? objects.Resolve<BoundActionButtonWidget>(access, entry.Value())
                        : Result<Borrow<BoundActionButtonWidget>>::Failure(entry.Error());
    auto tree = button
                    ? objects.Resolve<ui::WidgetTree>(access, button.Value().Get().Value()->Tree())
                    : Result<Borrow<ui::WidgetTree>>::Failure(button.Error());
    auto name = tree ? tree.Value().Get().Value()->FindWidget(objects, "actionName")
                     : Result<ObjectHandle>::Failure(tree.Error());
    auto label = name ? objects.Resolve<ui::TextLabelWidget>(access, name.Value())
                      : Result<Borrow<ui::TextLabelWidget>>::Failure(name.Error());
    return label ? label.Value().Get().Value()->GetText().SourcePattern() : StringView{};
}

// 표시줄의 설정을 고친다.
template <class Fn>
bool ActionBarEdit(ViewportFixture& fixture, ObjectHandle bar, Fn&& fn) noexcept {
    ObjectRegistry& objects = fixture.engine->Objects();
    ObjectAccessScope scope(objects.OwnerAccess());
    auto widget = objects.ResolveForWrite<BoundActionBarWidget>(objects.OwnerAccess(), bar);
    if (!widget) {
        return false;
    }

    fn(*widget.Value().Get().Value());
    return true;
}

} // namespace

// UG3c3(51.7절 UG3c 3항, "UG3c 구현 세부" 7항): displayOwningPlayerActionsOnly가 거짓이면 다른
// 플레이어 동작이 먼저, 소유 플레이어가 맨 뒤이고 다른 플레이어 단추 이름은 "[P{n}] 이름" 서식이다.
// ignoreDuplicateActions를 끄면 같은 action(빈 domain과 화면 domain mapping)이 두 번 나온다.
// 플레이어를 더하면 다시 만들기를 요청한다.
TEST(UiWorld_ActionBarShowsOtherPlayersAndDuplicates) {
    ViewportFixture fixture;
    REQUIRE(fixture.Start());
    GameViewportUiSubsystem* subsystem = fixture.Subsystem();
    REQUIRE(subsystem->Attach(fixture.viewport));
    const ObjectHandle first = fixture.Player(0);
    auto second = fixture.AddPlayer(1);
    REQUIRE(second);
    constexpr Guid confirm{0x55473353, 1};
    constexpr Guid firstDomain{0x55473353, 0x10};
    const ObjectHandle players[] = {first, second.Value()};
    PlacedScreenStack stacks[2];
    uint32 confirms[2] = {};
    for (usize index = 0; index < 2; ++index) {
        REQUIRE(fixture.SetMode(players[index], InputModeGameAndUi{}));
        auto stack = fixture.PlaceStack(players[index], 0);
        REQUIRE(stack);
        stacks[index] = Move(stack.Value());
        auto screen = ScreenInfoPush(fixture, stacks[index]);
        REQUIRE(screen);
        const ScreenInfoAction table[] = {{confirm, "E", nullptr, 0, &ScreenInfoConfirmText}};
        REQUIRE(ScreenInfoSetContext(fixture, players[index], table));
        REQUIRE(ScreenActionBind(fixture, screen.Value(), confirm, confirms[index], true));
        PlayerScreenUi* screens = fixture.ScreenUi(players[index]);
        REQUIRE(screens != nullptr);
        REQUIRE(screens->AddActionMapping({Guid{}, confirm, 0}));
        if (index == 0) {
            // 첫 플레이어 화면은 domain을 갖고 같은 action을 그 domain에도 묶는다.
            REQUIRE(ScreenInfoEdit(fixture, screen.Value(), [&](ui::Screen& value) noexcept {
                value.SetActionDomain(firstDomain);
            }));
            REQUIRE(screens->AddActionMapping({firstDomain, confirm, 0}));
        }
    }

    GameInputFilter filter;
    (void)ScreenActionFilter(fixture, filter, {});
    {
        RootRef<ui::UserWidget> hud;
        auto bar = ActionBarMakeHud(
            fixture, hud, first, ClassRef<BoundActionButtonWidget>::Of<BoundActionButtonWidget>());
        REQUIRE(bar);
        REQUIRE(ActionBarEdit(fixture, bar.Value(), [](BoundActionBarWidget& value) noexcept {
            value.SetDisplayOwningPlayerActionsOnly(false);
        }));
        REQUIRE(subsystem->AddWidgetForPlayer(hud.Handle(), first, WorldlessSlot()));
        auto entries = ActionBarEntries(fixture, bar.Value());
        REQUIRE(entries.Size() == 2);
        CHECK(entries[0].player == second.Value() && entries[0].action == confirm);
        CHECK(entries[1].player == first && entries[1].action == confirm);
        CHECK(ActionBarEntryNamePattern(fixture, bar.Value(), 0) ==
              StringView("[P{PlayerNum}] {ActionName}"));
        CHECK(ActionBarEntryNamePattern(fixture, bar.Value(), 1) == ScreenInfoConfirmText.Source());

        // 같은 action 거르기를 끄면 첫 플레이어 동작이 두 번이다(다음 UI frame).
        REQUIRE(ActionBarEdit(fixture, bar.Value(), [](BoundActionBarWidget& value) noexcept {
            value.SetIgnoreDuplicateActions(false);
        }));
        CHECK(ActionBarQueued(fixture, bar.Value()));
        fixture.viewport.App().BeginFrame();
        const Vec2 size(static_cast<float>(ViewportWidth), static_cast<float>(ViewportHeight));
        REQUIRE(fixture.viewport.App().UpdatePaintCache(ui::Geometry::Root(size, {}), 1.0f));
        entries = ActionBarEntries(fixture, bar.Value());
        REQUIRE(entries.Size() == 3);
        CHECK(entries[1].player == first && entries[2].player == first);

        // 플레이어를 더하면 다시 만들기를 요청한다.
        auto third = fixture.AddPlayer(2);
        REQUIRE(third);
        CHECK(ActionBarQueued(fixture, bar.Value()));
        REQUIRE(subsystem->RemoveWidget(hud.Handle()));
        (void)fixture.viewport.App().RunDeferredTeardown();
        REQUIRE(fixture.RemovePlayer(third.Value()));
    }

    for (usize index = 0; index < 2; ++index) {
        CHECK(fixture.Unplace(players[index], stacks[index]));
    }
}

namespace {

// 그 PC 평가기를 빈 입력으로 한 번 평가하고 actions의 상태를 out에 적는다(주입만 값이 된다).
bool ScreenInjectEvaluate(ViewportFixture& fixture, ObjectHandle player, Span<const Guid> actions,
                          input::ActionStateView* out) noexcept {
    return ScreenInfoWithController(fixture, player, [&](PlayerController& pc) noexcept {
        input::PlayerActionInput& input = pc.ActionInput();
        if (!input.Evaluate(input::InputState{}, input::ActionEvalContext{})) {
            return false;
        }

        for (usize index = 0; index < actions.Size(); ++index) {
            out[index] = input.ActionState(actions[index]);
        }

        input.FinishDispatch();
        return true;
    });
}

} // namespace

// UG3b3(51.7절 UG3b 7항, "UG3b3 구현 세부"): generic 아닌 화면 동작은 바인딩 콜백을 부르지 않고 그
// PC 평가기에 크기 1 값(Boolean 참·Axis1D 1·Axis2D (1, 0))으로 주입된다. 쌓은 주입은 PC가 없는
// Sync(Sync(nullptr))에서 버려지고, Sync가 불리지 않은 프레임의 주입은 다음 Sync에 들어간다. 화면에
// 바인딩이 없으면 주입하지 않고 일반 처리(게임에 감)다.
TEST(UiWorld_ScreenActionNonGenericInjectsIntoController) {
    ViewportFixture fixture;
    REQUIRE(fixture.Start());
    REQUIRE(fixture.Subsystem()->Attach(fixture.viewport));
    const ObjectHandle player = fixture.Player(0);
    REQUIRE(fixture.SetMode(player, InputModeGameAndUi{}));
    auto stack = fixture.PlaceStack(player, 0);
    REQUIRE(stack);
    auto screen = ScreenInfoPush(fixture, stack.Value());
    REQUIRE(screen);
    constexpr Guid press{0x55473343, 1};
    constexpr Guid axis{0x55473343, 2};
    constexpr Guid stick{0x55473343, 3};
    constexpr Guid generic{0x55473343, 4};
    constexpr Guid unbound{0x55473343, 5};
    const ScreenInfoAction table[] = {
        {press, "E", nullptr, 0, nullptr, false, input::InputValueType::Boolean},
        {axis, "R", nullptr, 0, nullptr, false, input::InputValueType::Axis1D},
        {stick, "T", nullptr, 0, nullptr, false, input::InputValueType::Axis2D},
        {generic, "G"},
        {unbound, "U", nullptr, 0, nullptr, false, input::InputValueType::Boolean}};
    REQUIRE(ScreenInfoSetContext(fixture, player, table));
    uint32 calls[4] = {};
    const Guid bound[] = {press, axis, stick, generic};
    for (usize index = 0; index < 4; ++index) {
        REQUIRE(ScreenActionBind(fixture, screen.Value(), bound[index], calls[index], true));
    }

    PlayerScreenUi* screens = fixture.ScreenUi(player);
    REQUIRE(screens != nullptr);
    const Guid mapped[] = {press, axis, stick, generic, unbound};
    for (const Guid& action : mapped) {
        REQUIRE(screens->AddActionMapping({Guid{}, action, 0}));
    }

    GameInputFilter filter;
    (void)ScreenActionFilter(fixture, filter, {});
    const input::InputEvent frame[] = {
        input::InputEvent::KeyDown(input::Key::E), input::InputEvent::KeyDown(input::Key::R),
        input::InputEvent::KeyDown(input::Key::T), input::InputEvent::KeyDown(input::Key::G),
        input::InputEvent::KeyDown(input::Key::U)};
    auto toGame = ScreenActionFilter(fixture, filter, Span<const input::InputEvent>(frame, 5));
    CHECK(calls[0] == 0 && calls[1] == 0 && calls[2] == 0 && calls[3] == 1);
    // 바인딩이 없는 동작의 key는 일반 처리로 게임에 간다.
    REQUIRE(toGame.Size() == 1);
    CHECK(toGame[0].key == input::Key::U);

    input::ActionStateView states[4];
    const Guid observed[] = {press, axis, stick, unbound};
    REQUIRE(ScreenInjectEvaluate(fixture, player, Span<const Guid>(observed, 4), states));
    CHECK(states[0].found && states[0].value.type == input::InputValueType::Boolean &&
          states[0].value.value.x == 1.0);
    CHECK(states[1].found && states[1].value.type == input::InputValueType::Axis1D &&
          states[1].value.value.x == 1.0);
    CHECK(states[2].found && states[2].value.type == input::InputValueType::Axis2D &&
          states[2].value.value.x == 1.0 && states[2].value.value.y == 0.0);
    CHECK(!states[3].value.IsNonZero());

    // Sync(nullptr)는 쌓인 주입을 버린다.
    const input::InputEvent upFrame[] = {
        input::InputEvent::KeyUp(input::Key::E), input::InputEvent::KeyUp(input::Key::R),
        input::InputEvent::KeyUp(input::Key::T), input::InputEvent::KeyUp(input::Key::G),
        input::InputEvent::KeyUp(input::Key::U)};
    (void)ScreenActionFilter(fixture, filter, Span<const input::InputEvent>(upFrame, 5));
    REQUIRE(ScreenInjectEvaluate(fixture, player, Span<const Guid>(observed, 1), states));
    (void)ScreenRouteOf(*screens, input::InputEvent::KeyDown(input::Key::E));
    (void)ScreenRouteOf(*screens, input::InputEvent::KeyUp(input::Key::E));
    screens->Sync(ObjectHandle{}, nullptr);
    (void)ScreenActionFilter(fixture, filter, {});
    REQUIRE(ScreenInjectEvaluate(fixture, player, Span<const Guid>(observed, 1), states));
    CHECK(!states[0].value.IsNonZero());

    // Sync가 불리지 않은 프레임의 주입은 다음 Sync에 들어간다.
    (void)ScreenRouteOf(*screens, input::InputEvent::KeyDown(input::Key::E));
    (void)ScreenRouteOf(*screens, input::InputEvent::KeyUp(input::Key::E));
    CHECK(calls[0] == 0);
    (void)ScreenActionFilter(fixture, filter, {});
    REQUIRE(ScreenInjectEvaluate(fixture, player, Span<const Guid>(observed, 1), states));
    CHECK(states[0].found && states[0].value.IsNonZero());

    // 다른 PC(다른 handle)로 Sync하면 버린다(325bab754 리뷰 시험 a).
    (void)ScreenRouteOf(*screens, input::InputEvent::KeyDown(input::Key::E));
    (void)ScreenRouteOf(*screens, input::InputEvent::KeyUp(input::Key::E));
    ObjectHandle realHandle;
    REQUIRE(ScreenInfoWithController(fixture, player, [&](PlayerController& pc) noexcept {
        realHandle = pc.Handle();
        screens->Sync(SecondControllerHandle, &pc);
        return true;
    }));
    (void)ScreenActionFilter(fixture, filter, {});
    REQUIRE(ScreenInjectEvaluate(fixture, player, Span<const Guid>(observed, 1), states));
    CHECK(!states[0].value.IsNonZero());

    // 같은 PC handle을 그 프레임에 풀지 못하면 남겨 다음 Sync에 넣는다(리뷰 L2·시험 c).
    (void)ScreenRouteOf(*screens, input::InputEvent::KeyDown(input::Key::E));
    (void)ScreenRouteOf(*screens, input::InputEvent::KeyUp(input::Key::E));
    screens->Sync(realHandle, nullptr);
    (void)ScreenActionFilter(fixture, filter, {});
    REQUIRE(ScreenInjectEvaluate(fixture, player, Span<const Guid>(observed, 1), states));
    CHECK(states[0].found && states[0].value.IsNonZero());

    // 주입 전용 항목이 테이블에 들거나 빠지면 snapshot이 한 번씩 알린다(리뷰 시험 g).
    SharedPtr<PlayerScreenInfo> info = screens->Info();
    REQUIRE(info);
    uint32 changes = 0;
    REQUIRE(info->OnChanged().TryAddLambda([&changes]() noexcept { ++changes; }));
    constexpr Guid injectOnlyId{0x55473343, 6};
    REQUIRE(ScreenInfoWithController(fixture, player, [&](PlayerController& pc) noexcept {
        input::InputActionData injectOnly(fixture.allocator);
        injectOnly.id = injectOnlyId;
        return static_cast<bool>(
            pc.ActionInput().InjectValue(injectOnly, input::InputValue::FromBool(true)));
    }));
    (void)ScreenActionFilter(fixture, filter, {});
    CHECK(changes == 1);
    REQUIRE(ScreenInjectEvaluate(fixture, player, Span<const Guid>(observed, 1), states));
    REQUIRE(ScreenInjectEvaluate(fixture, player, Span<const Guid>(observed, 1), states));
    (void)ScreenActionFilter(fixture, filter, {});
    CHECK(changes == 2);
    ui::ScreenActionInfo removedInfo(fixture.allocator);
    CHECK(!info->InfoFor(injectOnlyId, removedInfo).Value());

    // PC가 없으면 key 표도 비어 화면 동작이 맞지 않는다 — 주입도 콜백도 없다(리뷰 L1·시험 d).
    screens->Sync(ObjectHandle{}, nullptr);
    (void)ScreenRouteOf(*screens, input::InputEvent::KeyDown(input::Key::E));
    (void)ScreenRouteOf(*screens, input::InputEvent::KeyUp(input::Key::E));
    CHECK(calls[0] == 0);
    screens->Sync(ObjectHandle{}, nullptr);
    CHECK(info->Actions().Size() == 4);
    REQUIRE(ScreenInjectEvaluate(fixture, player, Span<const Guid>(observed, 1), states));
    CHECK(!states[0].value.IsNonZero());
    CHECK(fixture.Unplace(player, stack.Value()));
}

// 설정 문맥에 InputIconSettings가 등록되지 않았으면 `ui.action_bar.ignore_opt_out`은
// 기본값(거짓)이다 (51.7절 "UG3b2 구현 세부" 6항 — 325bab754 리뷰 시험 f). 읽기가 죽지 않는다.
TEST(UiWorld_PlayerScreenInfoUnregisteredSettingsHideOptOut) {
    test::config::ConfigFixture settings;
    REQUIRE(settings.Context().Sync());
    ViewportFixture fixture;
    fixture.config.settings = &settings.Context();
    REQUIRE(fixture.Start());
    REQUIRE(fixture.Subsystem()->Attach(fixture.viewport));
    const ObjectHandle player = fixture.Player(0);
    REQUIRE(fixture.SetMode(player, InputModeGameAndUi{}));
    auto stack = fixture.PlaceStack(player, 0);
    REQUIRE(stack);
    auto screen = ScreenInfoPush(fixture, stack.Value());
    REQUIRE(screen);
    constexpr Guid shown{0x55473345, 1};
    constexpr Guid hidden{0x55473345, 2};
    const ScreenInfoAction table[] = {{shown, "E"}, {hidden, "H"}};
    REQUIRE(ScreenInfoSetContext(fixture, player, table));
    ui::ScreenActionDisplay hiddenDisplay;
    hiddenDisplay.displayInActionBar = false;
    REQUIRE(ScreenInfoBind(fixture, screen.Value(), shown, ui::ScreenActionDisplay{}));
    REQUIRE(ScreenInfoBind(fixture, screen.Value(), hidden, hiddenDisplay));
    PlayerScreenUi* screens = fixture.ScreenUi(player);
    REQUIRE(screens != nullptr);
    REQUIRE(screens->AddActionMapping({Guid{}, shown, 0}));
    REQUIRE(screens->AddActionMapping({Guid{}, hidden, 0}));
    GameInputFilter filter;
    (void)ScreenActionFilter(fixture, filter, {});
    Span<const ui::BoundScreenAction> actions = screens->Info()->Actions();
    REQUIRE(actions.Size() == 1);
    CHECK(actions[0].action == shown);
    CHECK(fixture.Unplace(player, stack.Value()));
}

// 727a45f2a 리뷰 M1: 처리기가 자기 플레이어를 지우고 누름을 처리했다고 답하지 않아도 그 누름은 UI
// 몫으로 끝난다(capture·게임 몫 없음 — 다음 첫 플레이어의 게임 입력이 되지 않는다).
TEST(UiWorld_GameInputFilterUnhandledSelfRemovalStaysWithUi) {
    ViewportFixture fixture;
    REQUIRE(fixture.Start());
    auto* subsystem = fixture.Subsystem();
    REQUIRE(subsystem->Attach(fixture.viewport));
    auto second = fixture.AddPlayer(1);
    REQUIRE(second);
    const ObjectHandle first = fixture.Player(0);
    REQUIRE(fixture.SetMode(first, InputModeGameAndUi{}));
    auto target = fixture.PlaceRemovingTarget(first);
    REQUIRE(target);

    handlerRemoval = HandlerPlayerRemoval{
        fixture.client.Get(), first, fixture.viewport.PlayerLayer(first), target.Value().Get()};
    handlerRemoval.reportHandled = false;
    const input::InputEvent events[] = {MouseEvent(input::InputEventType::MouseDown, InsideTarget),
                                        MouseEvent(input::InputEventType::MouseUp, InsideTarget),
                                        input::InputEvent::KeyDown(input::Key::W)};
    GameInputFilter filter;
    Array<input::InputEvent> toGame(fixture.allocator);
    const bool filtered = static_cast<bool>(filter.Filter(
        *fixture.client, fixture.viewport, Span<const input::InputEvent>(events, 3), toGame));
    const HandlerPlayerRemoval removal = handlerRemoval;
    handlerRemoval = {};
    CHECK(filtered);
    CHECK(removal.calls == 1 && removal.result == ErrorCode::None);
    CHECK(!fixture.viewport.IsCaptured());
    REQUIRE(toGame.Size() == 1);
    CHECK(toGame[0].type == input::InputEventType::KeyDown && toGame[0].key == input::Key::W);
}

// 727a45f2a 리뷰 M2: 활성 화면이 있는(라우터·입력 호스트가 걸린) 플레이어를 UI 처리기가 지운다 —
// 라우터는 라우팅이 끝날 때까지 살고, 다음 사건은 남은 플레이어의 것이다.
TEST(UiWorld_GameInputFilterSelfRemovalWithActiveScreens) {
    ViewportFixture fixture;
    REQUIRE(fixture.Start());
    auto* subsystem = fixture.Subsystem();
    REQUIRE(subsystem->Attach(fixture.viewport));
    auto second = fixture.AddPlayer(1);
    REQUIRE(second);
    const ObjectHandle first = fixture.Player(0);
    REQUIRE(fixture.SetMode(first, InputModeGameAndUi{}));
    auto stack = fixture.PlaceStack(first, 0);
    REQUIRE(stack);
    ui::ScreenInputConfig config;
    config.mode = ui::ScreenInputMode::GameAndMenu;
    REQUIRE(fixture.PushScreen(stack.Value(), config));
    auto target = fixture.PlaceRemovingTarget(first);
    REQUIRE(target);
    GameInputFilter filter;
    Array<input::InputEvent> toGame(fixture.allocator);
    // 한 프레임 돌려 라우터를 만들고 입력 호스트를 건다.
    REQUIRE(filter.Filter(*fixture.client, fixture.viewport, {}, toGame));
    PlayerScreenUi* screens = fixture.ScreenUi(first);
    REQUIRE(screens != nullptr && screens->ActiveRouter() != nullptr);

    handlerRemoval =
        HandlerPlayerRemoval{fixture.client.Get(), first, fixture.viewport.PlayerLayer(first),
                             target.Value().Get(), stack.Value().element.Get()};
    const input::InputEvent events[] = {MouseEvent(input::InputEventType::MouseDown, InsideTarget),
                                        input::InputEvent::KeyDown(input::Key::W)};
    const bool filtered = static_cast<bool>(filter.Filter(
        *fixture.client, fixture.viewport, Span<const input::InputEvent>(events, 2), toGame));
    const HandlerPlayerRemoval removal = handlerRemoval;
    handlerRemoval = {};
    CHECK(filtered);
    CHECK(removal.calls == 1 && removal.result == ErrorCode::None);
    CHECK(fixture.Player(0) == second.Value());
    REQUIRE(toGame.Size() == 1);
    CHECK(toGame[0].type == input::InputEventType::KeyDown && toGame[0].key == input::Key::W);
    // 지운 플레이어의 layer는 이미 없다 — 스택만 비운다.
    CHECK(fixture.ReleaseStack(stack.Value()));
}

// 727a45f2a 리뷰 M2: 화면 동작 처리기(라우터 Dispatch 안)가 자기 플레이어를 지운다 — 도는
// 라우터와 컨테이너는 라우팅이 끝날 때까지 살고, 그 키는 게임에 가지 않는다.
TEST(UiWorld_GameInputFilterScreenActionRemovesItsOwnPlayer) {
    ViewportFixture fixture;
    REQUIRE(fixture.Start());
    auto* subsystem = fixture.Subsystem();
    REQUIRE(subsystem->Attach(fixture.viewport));
    auto second = fixture.AddPlayer(1);
    REQUIRE(second);
    const ObjectHandle first = fixture.Player(0);
    REQUIRE(fixture.SetMode(first, InputModeGameAndUi{}));
    auto stack = fixture.PlaceStack(first, 0);
    REQUIRE(stack);
    ui::ScreenInputConfig config;
    config.mode = ui::ScreenInputMode::GameAndMenu;
    auto screen = fixture.PushScreen(stack.Value(), config);
    REQUIRE(screen);
    constexpr Guid leave{0x55473243, 0x31};
    PlayerScreenUi* screens = fixture.ScreenUi(first);
    REQUIRE(screens != nullptr);
    REQUIRE(screens->AddActionMapping({Guid{}, leave, 0}));
    const Guid actions[] = {leave};
    const char* const keys[] = {"Escape"};
    REQUIRE(ScreenActionSetContext(fixture, first, Span<const Guid>(actions, 1),
                                   Span<const char* const>(keys, 1)));

    // "나가기" 동작: 자기 UI를 떼고 자기 플레이어를 지운다(Delegate 안 저장소에 맞게 상태는
    // 구조체 하나로 가리킨다).
    struct LeaveAction {
        SharedPtr<ui::AnchorCanvas> layer;
        ui::Element* element = nullptr;
        GameInstanceClient* client = nullptr;
        ObjectHandle player;
        uint32 calls = 0;
        ErrorCode removed = ErrorCode::Busy;
    };

    LeaveAction leaveAction{fixture.viewport.PlayerLayer(first), stack.Value().element.Get(),
                            fixture.client.Get(), first};
    {
        ObjectRegistry& objects = fixture.engine->Objects();
        const auto access = objects.OwnerAccess();
        ObjectAccessScope scope(access);
        auto resolved = objects.ResolveForWrite<ui::Screen>(access, screen.Value());
        REQUIRE(resolved);
        LeaveAction* state = &leaveAction;
        REQUIRE(resolved.Value().Get().Value()->BindAction(
            leave, Delegate<bool()>::CreateLambda([state]() noexcept {
                ++state->calls;
                if (!state->layer->RemoveChild(*state->element)) {
                    return true;
                }

                const ObjectHandle player = state->player;
                auto result =
                    state->client->WithInstance([player](GameInstance& instance) noexcept {
                        return instance.RemoveLocalPlayer(player);
                    });
                state->removed = result ? ErrorCode::None : result.Error();
                return true;
            })));
    }

    GameInputFilter filter;
    Array<input::InputEvent> toGame(fixture.allocator);
    // 지워지는 플레이어의 snapshot을 쥔다(UG3b2 "구현 세부" 8항 — 라우팅 중 지움도 알림 한 번).
    SharedPtr<PlayerScreenInfo> info = screens->Info();
    REQUIRE(info);
    uint32 changes = 0;
    REQUIRE(info->OnChanged().TryAddLambda([&changes]() noexcept { ++changes; }));
    // 한 프레임 돌려 키 테이블을 복사한다.
    REQUIRE(filter.Filter(*fixture.client, fixture.viewport, {}, toGame));
    CHECK(changes == 1 && info->Actions().Size() == 1);
    const input::InputEvent events[] = {input::InputEvent::KeyDown(input::Key::Escape),
                                        input::InputEvent::KeyUp(input::Key::Escape),
                                        input::InputEvent::KeyDown(input::Key::W)};
    REQUIRE(filter.Filter(*fixture.client, fixture.viewport,
                          Span<const input::InputEvent>(events, 3), toGame));
    CHECK(leaveAction.calls == 1 && leaveAction.removed == ErrorCode::None);
    CHECK(changes == 2 && info->Player().IsNull() && info->Actions().IsEmpty());
    ui::ScreenActionInfo leaveInfo(fixture.allocator);
    auto leaveKnown = info->InfoFor(leave, leaveInfo);
    REQUIRE(leaveKnown);
    CHECK(!leaveKnown.Value());
    CHECK(fixture.Player(0) == second.Value());
    // Escape 누름은 화면 동작이 처리해 놓음까지 UI 몫이다. W는 남은 플레이어의 게임 입력이다.
    REQUIRE(toGame.Size() == 1);
    CHECK(toGame[0].type == input::InputEventType::KeyDown && toGame[0].key == input::Key::W);
    CHECK(fixture.ReleaseStack(stack.Value()));
}

namespace rocks::ui_world_game_viewport_tests_file {
namespace {

// 화면 동작으로 자기 UI를 떼고 자기 플레이어를 지우는 시도다(Delegate 안 저장소에 맞게 처리기는
// 이 구조체 하나를 가리킨다). handled는 처리기가 돌려주는 값이다.
struct SelfLeaveAction {
    SharedPtr<ui::AnchorCanvas> layer;
    ui::Element* element = nullptr;
    GameInstanceClient* client = nullptr;
    ObjectHandle player;
    bool handled = true;
    uint32 calls = 0;
    ErrorCode removed = ErrorCode::Busy;
};

bool SelfLeaveBind(ViewportFixture& fixture, ObjectHandle screen, Guid action,
                   SelfLeaveAction& leave) noexcept {
    ObjectRegistry& objects = fixture.engine->Objects();
    const auto access = objects.OwnerAccess();
    ObjectAccessScope scope(access);
    auto resolved = objects.ResolveForWrite<ui::Screen>(access, screen);
    SelfLeaveAction* state = &leave;
    return resolved && resolved.Value().Get().Value()->BindAction(
                           action, Delegate<bool()>::CreateLambda([state]() noexcept {
                               ++state->calls;
                               if (!state->layer->RemoveChild(*state->element)) {
                                   return state->handled;
                               }

                               const ObjectHandle player = state->player;
                               auto result = state->client->WithInstance(
                                   [player](GameInstance& instance) noexcept {
                                       return instance.RemoveLocalPlayer(player);
                                   });
                               state->removed = result ? ErrorCode::None : result.Error();
                               return state->handled;
                           }));
}

usize SelfLeaveScreenCount(ViewportFixture& fixture, const PlacedScreenStack& stack) noexcept {
    ObjectRegistry& objects = fixture.engine->Objects();
    const auto access = objects.OwnerAccess();
    ObjectAccessScope scope(access);
    auto widget = objects.ResolveForWrite<ui::ScreenStackWidget>(access, stack.widget.Handle());
    return widget ? widget.Value().Get().Value()->ScreenCount() : 0;
}

// focus를 잃으면 handlerRemoval의 플레이어를 지우는 UI 대상이다(설정 적용의 focus 비우기가 부른다).
class FocusLeavingTarget final : public ui::Element {
    ROCKS_UI_ELEMENT(FocusLeavingTarget, ui::Element)

public:
    explicit FocusLeavingTarget(Allocator& allocator) noexcept : ui::Element(allocator) {
    }

    Vec2 ComputeDesiredSize(float) const noexcept override {
        return {TargetSize, TargetSize};
    }

    bool SupportsKeyboardFocus() const noexcept override {
        return true;
    }

    void OnFocusLost(uint32 user) noexcept override {
        ui::Element::OnFocusLost(user);
        if (handlerRemoval.client == nullptr) {
            return;
        }

        ui::Element* const detaches[] = {handlerRemoval.detachFirst, handlerRemoval.detachSecond};
        for (ui::Element* detach : detaches) {
            if (handlerRemoval.layer && detach != nullptr &&
                !handlerRemoval.layer->RemoveChild(*detach)) {
                handlerRemoval.result = ErrorCode::NotFound;
                return;
            }
        }

        ++handlerRemoval.calls;
        const ObjectHandle player = handlerRemoval.player;
        auto removed =
            handlerRemoval.client->WithInstance([player](GameInstance& instance) noexcept {
                return instance.RemoveLocalPlayer(player);
            });
        handlerRemoval.result = removed ? ErrorCode::None : removed.Error();
    }
};

// 패드 확인(Accept)을 처리하는 focus 대상이다.
class PadAcceptTarget final : public ui::Element {
    ROCKS_UI_ELEMENT(PadAcceptTarget, ui::Element)

public:
    explicit PadAcceptTarget(Allocator& allocator) noexcept : ui::Element(allocator) {
    }

    Vec2 ComputeDesiredSize(float) const noexcept override {
        return {TargetSize, TargetSize};
    }

    bool SupportsKeyboardFocus() const noexcept override {
        return true;
    }

    ui::KeyReply OnKeyEvent(const ui::KeyEvent& key) noexcept override {
        if (key.input.type == input::InputEventType::KeyDown &&
            key.action == ui::NavigationAction::Accept) {
            ++accepts;
            return ui::KeyReply::Handled();
        }

        return ui::Element::OnKeyEvent(key);
    }

    uint32 accepts = 0;
};

Result<SharedPtr<PadAcceptTarget>> PadAcceptPlace(ViewportFixture& fixture,
                                                  ObjectHandle player) noexcept {
    auto target = SharedPtr<PadAcceptTarget>::TryMake(fixture.allocator, fixture.allocator);
    if (!target) {
        return target;
    }

    ui::CanvasSlot slot;
    slot.offset = Vec4(0.0f, 0.0f, TargetSize, TargetSize);
    if (auto added = fixture.viewport.PlayerLayer(player)->TryAddSlot(target.Value(), slot);
        !added) {
        return Result<SharedPtr<PadAcceptTarget>>::Failure(added.Error());
    }

    const Vec2 size(static_cast<float>(ViewportWidth), static_cast<float>(ViewportHeight));
    if (auto painted = fixture.viewport.App().UpdatePaintCache(ui::Geometry::Root(size, {}), 1.0f);
        !painted) {
        return Result<SharedPtr<PadAcceptTarget>>::Failure(painted.Error());
    }

    return target;
}

Result<SharedPtr<FocusLeavingTarget>> FocusLeavingPlace(ViewportFixture& fixture,
                                                        ObjectHandle player) noexcept {
    auto target = SharedPtr<FocusLeavingTarget>::TryMake(fixture.allocator, fixture.allocator);
    if (!target) {
        return target;
    }

    ui::CanvasSlot slot;
    slot.offset = Vec4(0.0f, 0.0f, TargetSize, TargetSize);
    if (auto added = fixture.viewport.PlayerLayer(player)->TryAddSlot(target.Value(), slot);
        !added) {
        return Result<SharedPtr<FocusLeavingTarget>>::Failure(added.Error());
    }

    const Vec2 size(static_cast<float>(ViewportWidth), static_cast<float>(ViewportHeight));
    if (auto painted = fixture.viewport.App().UpdatePaintCache(ui::Geometry::Root(size, {}), 1.0f);
        !painted) {
        return Result<SharedPtr<FocusLeavingTarget>>::Failure(painted.Error());
    }

    return target;
}

// 첫 플레이어의 대상에 focus를 주고 영구 capture 화면을 올린 뒤 한 프레임 거른다. 설정 적용의
// focus 비우기가 처리기를 부른다 — withEvent면 RouteInput(W 사건), 아니면 Sync에서다.
// removeSecond면 처리기가 둘째 플레이어를, 아니면 자기 플레이어를 지운다.
void FocusLeavingRun(bool withEvent, bool removeSecond) noexcept {
    ViewportFixture fixture;
    REQUIRE(fixture.Start());
    auto* subsystem = fixture.Subsystem();
    REQUIRE(subsystem->Attach(fixture.viewport));
    auto second = fixture.AddPlayer(1);
    REQUIRE(second);
    const ObjectHandle first = fixture.Player(0);
    REQUIRE(fixture.SetMode(first, InputModeGameAndUi{}));
    auto stack = fixture.PlaceStack(first, 0);
    REQUIRE(stack);
    REQUIRE(fixture.PushScreen(stack.Value(), ui::ScreenInputConfig::WithCapture(
                                                  ui::ScreenInputMode::Game,
                                                  ui::MouseCaptureMode::CapturePermanently, true)));
    auto target = FocusLeavingPlace(fixture, first);
    REQUIRE(target);
    auto user = fixture.viewport.PlayerUser(first);
    REQUIRE(user);
    REQUIRE(fixture.viewport.App().SetFocus(user.Value(), target.Value()));

    if (removeSecond) {
        handlerRemoval = HandlerPlayerRemoval{fixture.client.Get(), second.Value(),
                                              fixture.viewport.PlayerLayer(second.Value())};
    } else {
        handlerRemoval =
            HandlerPlayerRemoval{fixture.client.Get(), first, fixture.viewport.PlayerLayer(first),
                                 target.Value().Get(), stack.Value().element.Get()};
    }

    GameInputFilter filter;
    Array<input::InputEvent> toGame(fixture.allocator);
    const input::InputEvent events[] = {input::InputEvent::KeyDown(input::Key::W)};
    const bool filtered = static_cast<bool>(
        filter.Filter(*fixture.client, fixture.viewport,
                      Span<const input::InputEvent>(events, withEvent ? 1 : 0), toGame));
    const HandlerPlayerRemoval removal = handlerRemoval;
    handlerRemoval = {};
    CHECK(filtered);
    CHECK(removal.calls == 1 && removal.result == ErrorCode::None);
    const ObjectHandle remaining = removeSecond ? first : second.Value();
    CHECK(fixture.Player(0) == remaining);
    CHECK(fixture.Player(1).IsNull());
    if (withEvent && !removeSecond) {
        // 지운 플레이어의 사건은 UI 몫으로 끝난다.
        CHECK(toGame.IsEmpty());
    }

    // 다음 프레임은 남은 플레이어만 본다.
    toGame.Clear();
    CHECK(filter.Filter(*fixture.client, fixture.viewport, {}, toGame));
    if (removeSecond) {
        CHECK(fixture.viewport.PlayerLayer(first)->RemoveChild(*target.Value()));
        CHECK(fixture.Unplace(first, stack.Value()));
    } else {
        CHECK(fixture.ReleaseStack(stack.Value()));
    }
}

} // namespace
} // namespace rocks::ui_world_game_viewport_tests_file

// f8ba8e0d6 리뷰 M1: 왼쪽 누름에 묶인 화면 동작이 자기 플레이어를 지운다 — 그 누름은 capture를
// 시작하지 않고(누르는 동안 capture 화면이어도) 다음 W는 남은 플레이어의 게임 입력이다.
TEST(UiWorld_ScreenMouseActionRemovingItsPlayerStartsNoCapture) {
    ViewportFixture fixture;
    REQUIRE(fixture.Start());
    auto* subsystem = fixture.Subsystem();
    REQUIRE(subsystem->Attach(fixture.viewport));
    auto second = fixture.AddPlayer(1);
    REQUIRE(second);
    const ObjectHandle first = fixture.Player(0);
    REQUIRE(fixture.SetMode(first, InputModeGameAndUi{}));
    auto stack = fixture.PlaceStack(first, 0);
    REQUIRE(stack);
    auto screen = fixture.PushScreen(
        stack.Value(),
        ui::ScreenInputConfig::WithCapture(ui::ScreenInputMode::GameAndMenu,
                                           ui::MouseCaptureMode::CaptureDuringMouseDown, false));
    REQUIRE(screen);
    constexpr Guid leave{0x55473243, 0x41};
    PlayerScreenUi* screens = fixture.ScreenUi(first);
    REQUIRE(screens != nullptr);
    REQUIRE(screens->AddActionMapping({Guid{}, leave, 0}));
    const Guid actions[] = {leave};
    const char* const keys[] = {"LeftMouseButton"};
    REQUIRE(ScreenActionSetContext(fixture, first, Span<const Guid>(actions, 1),
                                   Span<const char* const>(keys, 1)));
    SelfLeaveAction leaveAction{fixture.viewport.PlayerLayer(first), stack.Value().element.Get(),
                                fixture.client.Get(), first};
    REQUIRE(SelfLeaveBind(fixture, screen.Value(), leave, leaveAction));

    GameInputFilter filter;
    Array<input::InputEvent> toGame(fixture.allocator);
    // 한 프레임 돌려 키 테이블을 복사한다.
    REQUIRE(filter.Filter(*fixture.client, fixture.viewport, {}, toGame));
    const input::InputEvent events[] = {MouseEvent(input::InputEventType::MouseDown, OutsideTarget),
                                        MouseEvent(input::InputEventType::MouseUp, OutsideTarget),
                                        input::InputEvent::KeyDown(input::Key::W)};
    REQUIRE(filter.Filter(*fixture.client, fixture.viewport,
                          Span<const input::InputEvent>(events, 3), toGame));
    CHECK(leaveAction.calls == 1 && leaveAction.removed == ErrorCode::None);
    CHECK(fixture.Player(0) == second.Value());
    CHECK(!fixture.viewport.IsCaptured());
    REQUIRE(toGame.Size() == 1);
    CHECK(toGame[0].type == input::InputEventType::KeyDown && toGame[0].key == input::Key::W);
    CHECK(fixture.ReleaseStack(stack.Value()));
}

// f8ba8e0d6 리뷰 M1: Escape에 묶인 화면 동작이 자기 플레이어를 지우고 처리하지 않았다고 답해도
// 버려진 라우터는 화면 뒤로 가기를 하지 않는다(스택의 화면 수가 그대로다).
TEST(UiWorld_ScreenActionRemovalSkipsBackWhenUnhandled) {
    ViewportFixture fixture;
    REQUIRE(fixture.Start());
    auto* subsystem = fixture.Subsystem();
    REQUIRE(subsystem->Attach(fixture.viewport));
    auto second = fixture.AddPlayer(1);
    REQUIRE(second);
    const ObjectHandle first = fixture.Player(0);
    REQUIRE(fixture.SetMode(first, InputModeGameAndUi{}));
    auto stack = fixture.PlaceStack(first, 0);
    REQUIRE(stack);
    ui::ScreenInputConfig config;
    config.mode = ui::ScreenInputMode::GameAndMenu;
    REQUIRE(fixture.PushScreen(stack.Value(), config));
    auto screen = fixture.PushScreen(stack.Value(), config);
    REQUIRE(screen);
    constexpr Guid leave{0x55473243, 0x42};
    PlayerScreenUi* screens = fixture.ScreenUi(first);
    REQUIRE(screens != nullptr);
    REQUIRE(screens->AddActionMapping({Guid{}, leave, 0}));
    const Guid actions[] = {leave};
    const char* const keys[] = {"Escape"};
    REQUIRE(ScreenActionSetContext(fixture, first, Span<const Guid>(actions, 1),
                                   Span<const char* const>(keys, 1)));
    SelfLeaveAction leaveAction{fixture.viewport.PlayerLayer(first), stack.Value().element.Get(),
                                fixture.client.Get(), first};
    leaveAction.handled = false;
    REQUIRE(SelfLeaveBind(fixture, screen.Value(), leave, leaveAction));

    GameInputFilter filter;
    Array<input::InputEvent> toGame(fixture.allocator);
    REQUIRE(filter.Filter(*fixture.client, fixture.viewport, {}, toGame));
    REQUIRE(SelfLeaveScreenCount(fixture, stack.Value()) == 2);
    const input::InputEvent events[] = {input::InputEvent::KeyDown(input::Key::Escape),
                                        input::InputEvent::KeyUp(input::Key::Escape),
                                        input::InputEvent::KeyDown(input::Key::W)};
    REQUIRE(filter.Filter(*fixture.client, fixture.viewport,
                          Span<const input::InputEvent>(events, 3), toGame));
    CHECK(leaveAction.calls == 1 && leaveAction.removed == ErrorCode::None);
    CHECK(fixture.Player(0) == second.Value());
    CHECK(SelfLeaveScreenCount(fixture, stack.Value()) == 2);
    REQUIRE(toGame.Size() == 1);
    CHECK(toGame[0].type == input::InputEventType::KeyDown && toGame[0].key == input::Key::W);
    CHECK(fixture.ReleaseStack(stack.Value()));
}

// f8ba8e0d6 리뷰 L5: 설정 적용(focus 비우기)의 focus 잃음 처리기가 자기 플레이어를 지운다 —
// Sync에서도, RouteInput(사건 라우팅 앞 라우터 고르기)에서도 남은 플레이어는 그대로 돈다.
TEST(UiWorld_FocusLostHandlerRemovesItsOwnPlayer) {
    FocusLeavingRun(false, false);
    FocusLeavingRun(true, false);
}

// f8ba8e0d6 리뷰 L3: 첫 플레이어 Sync의 focus 잃음 처리기가 둘째 플레이어를 지우면 둘째의 Sync는
// 건너뛴다(지운 플레이어의 PlayerScreenUi를 쓰지 않는다).
TEST(UiWorld_FocusLostHandlerRemovesALaterPlayerDuringSync) {
    FocusLeavingRun(false, true);
}

// f8ba8e0d6 리뷰 L5: 게임 경로 패드 — South에 묶인 화면 동작은 키 테이블 복사 뒤부터 맞고, 받은
// South는 게임에 가는 패드 상태에서 가린다.
TEST(UiWorld_ScreenActionMatchesGamepadButtonsOnTheGamePath) {
    ViewportFixture fixture;
    REQUIRE(fixture.Start());
    auto* subsystem = fixture.Subsystem();
    REQUIRE(subsystem->Attach(fixture.viewport));
    const ObjectHandle player = fixture.Player(0);
    REQUIRE(fixture.SetMode(player, InputModeGameAndUi{}));
    auto stack = fixture.PlaceStack(player, 0);
    REQUIRE(stack);
    ui::ScreenInputConfig config;
    config.mode = ui::ScreenInputMode::GameAndMenu;
    auto screen = fixture.PushScreen(stack.Value(), config);
    REQUIRE(screen);
    constexpr Guid confirm{0x55473243, 0x43};
    uint32 confirms = 0;
    REQUIRE(ScreenActionBind(fixture, screen.Value(), confirm, confirms, true));
    PlayerScreenUi* screens = fixture.ScreenUi(player);
    REQUIRE(screens != nullptr);
    REQUIRE(screens->AddActionMapping({Guid{}, confirm, 0}));
    const Guid actions[] = {confirm};
    const char* const keys[] = {"Gamepad_FaceButton_Bottom"};
    REQUIRE(ScreenActionSetContext(fixture, player, Span<const Guid>(actions, 1),
                                   Span<const char* const>(keys, 1)));

    GameInputFilter filter;
    const uint32 south = 1u << static_cast<uint32>(input::GamepadButton::South);
    const auto padFrame = [&](uint32 buttons) noexcept {
        input::GamepadSnapshot snapshot;
        snapshot.connected = true;
        snapshot.buttons = buttons;
        const auto event = input::InputEvent::Gamepad(0, snapshot);
        auto toGame = ScreenActionFilter(fixture, filter, Span<const input::InputEvent>(&event, 1));
        return toGame.Size() == 1 ? toGame[0].gamepad.buttons : ~uint32{0};
    };

    // 첫 프레임: Sync가 키 테이블을 복사하기 전이라 South는 게임에 간다.
    CHECK(padFrame(south) == south && confirms == 0);
    CHECK(padFrame(0) == 0);
    // 복사 뒤: 새 South 누름은 화면 동작이고 게임에 가는 상태에서 가린다.
    CHECK(padFrame(south) == 0 && confirms == 1);
    CHECK(padFrame(0) == 0);

    // focus 대상(UI)이 처리한 South는 화면 동작에 맞추지 않고 게임에서도 가린다. 개정 26 회귀:
    // focus 없는 동안 놓은 South가 UI에 눌린 채 남으면 이 누름을 놓친다.
    auto accept = PadAcceptPlace(fixture, player);
    REQUIRE(accept);
    auto user = fixture.viewport.PlayerUser(player);
    REQUIRE(user);
    REQUIRE(fixture.viewport.App().SetFocus(user.Value(), accept.Value()));
    CHECK(padFrame(south) == 0);
    CHECK(confirms == 1);
    CHECK(accept.Value()->accepts == 1);
    CHECK(padFrame(0) == 0);
    CHECK(fixture.viewport.PlayerLayer(player)->RemoveChild(*accept.Value()));
    CHECK(fixture.Unplace(player, stack.Value()));
}

namespace rocks::ui_world_game_viewport_tests_file {
namespace {

constexpr uint64 ScreenMappingJumpPackage = 1;
constexpr uint64 ScreenMappingMenuPackage = 2;
constexpr uint64 ScreenMappingCountedPackage = 3;
constexpr uint64 ScreenMappingLaterPackage = 4;
// 매니페스트에 없는 에셋이다(고정된 실패).
constexpr uint64 ScreenMappingMissingPackage = 9;
constexpr uint64 ScreenMappingJumpLow = 0x51;
constexpr uint64 ScreenMappingMenuLow = 0x52;
constexpr uint64 ScreenMappingCountedLow = 0x53;
constexpr uint64 ScreenMappingLaterLow = 0x54;

// 점프 액션(SpaceBar)과 그것을 쓰는 메뉴 컨텍스트(Untracked)·등록 횟수를 세는 컨텍스트·나중에
// 상주시키는 컨텍스트를 만든다.
bool ScreenMappingBuild(input_asset_test::InputAssetScene& scene) noexcept {
    using input_asset_test::Id;
    const ObjectHandle jump = scene.AddAction(ScreenMappingJumpPackage, Id(ScreenMappingJumpLow),
                                              input::InputValueType::Boolean);
    const ObjectHandle menu = scene.AddContext(ScreenMappingMenuPackage, Id(ScreenMappingMenuLow));
    const ObjectHandle counted =
        scene.AddContext(ScreenMappingCountedPackage, Id(ScreenMappingCountedLow));
    const ObjectHandle later =
        scene.AddContext(ScreenMappingLaterPackage, Id(ScreenMappingLaterLow));
    if (jump.IsNull() || menu.IsNull() || counted.IsNull() || later.IsNull()) {
        return false;
    }

    input::InputContext* countedValue =
        asset_test::Pointer<input::InputContext>(scene.Source(), counted);
    if (countedValue == nullptr) {
        return false;
    }

    countedValue->data.registrationTracking =
        input::ContextRegistrationTracking::CountRegistrations;
    const ObjectHandle contexts[] = {menu, counted, later};
    for (ObjectHandle context : contexts) {
        if (!scene.LinkAction(context, jump) ||
            !scene.AddBinding(context, Id(ScreenMappingJumpLow), "SpaceBar")) {
            return false;
        }
    }

    return true;
}

bool ScreenMappingSet(ViewportFixture& fixture, ObjectHandle screen, uint64 package,
                      int32 priority) noexcept {
    ObjectRegistry& objects = fixture.engine->Objects();
    const auto access = objects.OwnerAccess();
    ObjectAccessScope scope(access);
    auto resolved = objects.ResolveForWrite<ui::Screen>(access, screen);
    return resolved &&
           resolved.Value().Get().Value()->SetInputMapping(asset_test::FixedId(package), priority);
}

// 그 플레이어 PC 평가기를 지금 다시 만든다(게임 프레임의 평가 대신).
bool ScreenMappingRebuild(ViewportFixture& fixture, ObjectHandle player) noexcept {
    bool rebuilt = false;
    (void)fixture.client->WithInstance([&](GameInstance& instance) noexcept {
        ObjectHandle controller;
        (void)instance.WithLocalPlayer(player, [&](LocalPlayer& local) noexcept {
            controller = local.PlayerControllerHandle();
        });
        World* world = instance.CurrentWorld();
        if (world == nullptr || controller.IsNull()) {
            return;
        }

        (void)world->With<PlayerController>(controller, [&](PlayerController& pc) noexcept {
            rebuilt = static_cast<bool>(
                pc.ActionInput().ApplyPendingChanges(input::InputState{}, 0, nullptr));
        });
    });
    return rebuilt;
}

// 그 플레이어 PC 평가기의 컨텍스트 칸 세대다(없으면 0 — PC를 풀지 못하면 CHECK가 실패를 적는다).
uint64 ScreenMappingSerial(ViewportFixture& fixture, ObjectHandle player,
                           uint64 contextLow) noexcept {
    uint64 serial = 0;
    bool read = false;
    (void)fixture.client->WithInstance([&](GameInstance& instance) noexcept {
        ObjectHandle controller;
        (void)instance.WithLocalPlayer(player, [&](LocalPlayer& local) noexcept {
            controller = local.PlayerControllerHandle();
        });
        World* world = instance.CurrentWorld();
        if (world == nullptr || controller.IsNull()) {
            return;
        }

        read = static_cast<bool>(
            world->With<PlayerController>(controller, [&](PlayerController& pc) noexcept {
                serial = pc.ActionInput().ContextSerial(input_asset_test::Id(contextLow));
            }));
    });
    CHECK(read);
    return serial;
}

} // namespace
} // namespace rocks::ui_world_game_viewport_tests_file

// UG2c2: 컨테이너의 활성 화면 mapping context가 PC 에셋 컨텍스트가 된다. 화면이 바뀌면 빠지고
// 들어오며, 우선순위 바꿈은 빼고 다시 넣는다(등록 횟수를 세는 컨텍스트도 두 화면을 다 닫으면
// 남지 않는다 — 51장 개정 25 리뷰 M1). 상주가 아닌 에셋은 상주한 뒤 Sync부터, 매니페스트에 없는
// 에셋은 적용하지 않는다. 컨테이너를 떼면 모두 빠진다.
TEST(UiWorld_ScreenInputMappingFollowsActiveScreens) {
    asset_test::AssetEnv env;
    input_asset_test::InputAssetScene scene(env);
    REQUIRE(scene.Ready() && ScreenMappingBuild(scene) && scene.Start());
    // 화면을 만드는 쪽이 context를 상주시킨다.
    auto menuLease = scene.Load(ScreenMappingMenuPackage);
    auto countedLease = scene.Load(ScreenMappingCountedPackage);
    REQUIRE(menuLease && countedLease);
    {
        ViewportFixture fixture;
        REQUIRE(fixture.Start());
        auto* subsystem = fixture.Subsystem();
        REQUIRE(subsystem->Attach(fixture.viewport));
        subsystem->SetInputAssets(scene.manager.Get());
        CHECK(subsystem->InputAssets() == scene.manager.Get());
        const ObjectHandle player = fixture.Player(0);
        REQUIRE(fixture.SetMode(player, InputModeGameAndUi{}));
        auto stack = fixture.PlaceStack(player, 0);
        REQUIRE(stack);
        GameInputFilter filter;
        Array<input::InputEvent> toGame(fixture.allocator);
        const auto frame = [&]() noexcept {
            toGame.Clear();
            return filter.Filter(*fixture.client, fixture.viewport, {}, toGame).IsOk();
        };
        const auto serial = [&](uint64 contextLow) noexcept {
            return ScreenMappingSerial(fixture, player, contextLow);
        };

        ui::ScreenInputConfig config;
        config.mode = ui::ScreenInputMode::GameAndMenu;
        auto menu = fixture.PushScreen(stack.Value(), config);
        REQUIRE(menu);
        REQUIRE(ScreenMappingSet(fixture, menu.Value(), ScreenMappingMenuPackage, 1));
        REQUIRE(frame());
        CHECK(serial(ScreenMappingMenuLow) != 0);

        // 화면 context의 바인딩 키(SpaceBar)는 평가기가 다시 만든 뒤 Sync부터 화면 동작에 맞는다.
        const Guid jump = input_asset_test::Id(ScreenMappingJumpLow);
        uint32 jumps = 0;
        REQUIRE(ScreenActionBind(fixture, menu.Value(), jump, jumps, true));
        PlayerScreenUi* screens = fixture.ScreenUi(player);
        REQUIRE(screens != nullptr);
        REQUIRE(screens->AddActionMapping({Guid{}, jump, 0}));
        REQUIRE(ScreenMappingRebuild(fixture, player));
        REQUIRE(frame());
        const input::InputEvent space[] = {input::InputEvent::KeyDown(input::Key::Space),
                                           input::InputEvent::KeyUp(input::Key::Space)};
        toGame.Clear();
        REQUIRE(filter.Filter(*fixture.client, fixture.viewport,
                              Span<const input::InputEvent>(space, 2), toGame));
        CHECK(jumps == 1 && toGame.IsEmpty());

        // 위 화면이 활성이면 그 context만 남는다.
        auto inner = fixture.PushScreen(stack.Value(), config);
        REQUIRE(inner);
        REQUIRE(ScreenMappingSet(fixture, inner.Value(), ScreenMappingCountedPackage, 2));
        REQUIRE(frame());
        CHECK(serial(ScreenMappingMenuLow) == 0);
        const uint64 innerSerial = serial(ScreenMappingCountedLow);
        CHECK(innerSerial != 0);
        // 바뀌지 않으면 다시 넣지 않는다.
        REQUIRE(frame());
        CHECK(serial(ScreenMappingCountedLow) == innerSerial);

        // 같은 에셋·다른 우선순위: 빼고 다시 넣어 새 칸이 된다.
        auto top = fixture.PushScreen(stack.Value(), config);
        REQUIRE(top);
        REQUIRE(ScreenMappingSet(fixture, top.Value(), ScreenMappingCountedPackage, 3));
        REQUIRE(frame());
        const uint64 topSerial = serial(ScreenMappingCountedLow);
        CHECK(topSerial != 0 && topSerial != innerSerial);
        REQUIRE(fixture.PopScreen(stack.Value(), top.Value()));
        REQUIRE(frame());
        CHECK(serial(ScreenMappingCountedLow) != 0 && serial(ScreenMappingCountedLow) != topSerial);
        REQUIRE(fixture.PopScreen(stack.Value(), inner.Value()));
        REQUIRE(frame());
        CHECK(serial(ScreenMappingCountedLow) == 0);
        CHECK(serial(ScreenMappingMenuLow) != 0);

        // 상주가 아닌 에셋은 상주한 뒤 Sync부터다.
        REQUIRE(ScreenMappingSet(fixture, menu.Value(), ScreenMappingLaterPackage, 1));
        REQUIRE(frame());
        CHECK(serial(ScreenMappingMenuLow) == 0 && serial(ScreenMappingLaterLow) == 0);
        auto laterLease = scene.Load(ScreenMappingLaterPackage);
        REQUIRE(laterLease);
        REQUIRE(frame());
        CHECK(serial(ScreenMappingLaterLow) != 0);

        // 매니페스트에 없는 에셋은 적용하지 않고(Error 한 번) 앞 context는 빠진다.
        REQUIRE(ScreenMappingSet(fixture, menu.Value(), ScreenMappingMissingPackage, 1));
        REQUIRE(frame());
        REQUIRE(frame());
        CHECK(serial(ScreenMappingLaterLow) == 0);

        // 다시 상주한 에셋으로 바꾸면 적용한다. 컨테이너를 떼면 빠진다.
        REQUIRE(ScreenMappingSet(fixture, menu.Value(), ScreenMappingMenuPackage, 1));
        REQUIRE(frame());
        CHECK(serial(ScreenMappingMenuLow) != 0);
        CHECK(fixture.Unplace(player, stack.Value()));
        REQUIRE(frame());
        CHECK(serial(ScreenMappingMenuLow) == 0);
    }
}

// UG2c2: PC가 바뀌면 적용 테이블을 비우고 활성 화면의 context를 새 PC에 넣는다(UE와 다른 점
// — 51.6절). PC가 없는 Sync는 아무것도 하지 않는다. 같은 handle의 PC는 다시 넣지 않는다.
TEST(UiWorld_ScreenInputMappingMovesToANewController) {
    asset_test::AssetEnv env;
    input_asset_test::InputAssetScene scene(env);
    REQUIRE(scene.Ready() && ScreenMappingBuild(scene) && scene.Start());
    auto menuLease = scene.Load(ScreenMappingMenuPackage);
    REQUIRE(menuLease);
    {
        ViewportFixture fixture;
        REQUIRE(fixture.Start());
        auto* subsystem = fixture.Subsystem();
        REQUIRE(subsystem->Attach(fixture.viewport));
        subsystem->SetInputAssets(scene.manager.Get());
        const ObjectHandle player = fixture.Player(0);
        PlayerScreenUi* screens = fixture.ScreenUi(player);
        REQUIRE(screens != nullptr);
        auto stack = fixture.PlaceStack(player, 0);
        REQUIRE(stack);
        ui::ScreenInputConfig config;
        config.mode = ui::ScreenInputMode::GameAndMenu;
        auto menu = fixture.PushScreen(stack.Value(), config);
        REQUIRE(menu);
        REQUIRE(ScreenMappingSet(fixture, menu.Value(), ScreenMappingMenuPackage, 1));
        const Guid menuId = input_asset_test::Id(ScreenMappingMenuLow);

        PlayerController blocked(fixture.allocator);
        PlayerController first(fixture.allocator);
        PlayerController second(fixture.allocator);
        // 다른 소스가 같은 id를 넣은 PC에서는 넣기가 고정 실패(InvalidArgument)다. 실패 기록은 PC
        // 마다라 다음 PC에는 넣는다(1d4b2e82e 리뷰 L1).
        input::InputContextBundle direct(fixture.allocator);
        direct.id = menuId;
        REQUIRE(blocked.ActionInput().AddContext(Move(direct), 0));
        const uint64 directSerial = blocked.ActionInput().ContextSerial(menuId);
        screens->Sync(SecondControllerHandle, &blocked);
        screens->Sync(SecondControllerHandle, &blocked);
        CHECK(blocked.ActionInput().ContextSerial(menuId) == directSerial);
        screens->Sync(FirstControllerHandle, nullptr);
        CHECK(!first.ActionInput().HasContext(menuId));
        screens->Sync(FirstControllerHandle, &first);
        const uint64 firstSerial = first.ActionInput().ContextSerial(menuId);
        CHECK(firstSerial != 0);
        screens->Sync(FirstControllerHandle, &first);
        CHECK(first.ActionInput().ContextSerial(menuId) == firstSerial);

        const ObjectHandle thirdHandle{0x5043, 3, 1};
        screens->Sync(thirdHandle, &second);
        CHECK(second.ActionInput().HasContext(menuId));
        // 옛 PC의 context는 옛 PC가 쥔다(끝나며 놓는다).
        CHECK(first.ActionInput().ContextSerial(menuId) == firstSerial);
        CHECK(fixture.Unplace(player, stack.Value()));
        screens->Sync(thirdHandle, &second);
        CHECK(!second.ActionInput().HasContext(menuId));
    }
}

// 4d85f76b5 리뷰 L1: 패드 1 플레이어가 South를 쥔 채 East 화면 동작으로 자기를 지운 뒤 놓은
// South는 어느 플레이어에게도 가지 않지만 UI 패드 상태에 맞춘다 — 같은 ControllerId로 다시 들어온
// 플레이어가 focus 대상에서 누른 첫 South를 UI가 받는다(맞추지 않으면 UI는 South를 눌린 채로
// 기억해 이 누름을 새 누름으로 보지 않는다).
TEST(UiWorld_GamepadLeaveAndRejoinKeepsTheFirstPress) {
    ViewportFixture fixture;
    REQUIRE(fixture.Start());
    auto* subsystem = fixture.Subsystem();
    REQUIRE(subsystem->Attach(fixture.viewport));
    auto second = fixture.AddPlayer(1);
    REQUIRE(second);
    REQUIRE(fixture.SetMode(second.Value(), InputModeGameAndUi{}));
    auto stack = fixture.PlaceStack(second.Value(), 0);
    REQUIRE(stack);
    ui::ScreenInputConfig config;
    config.mode = ui::ScreenInputMode::GameAndMenu;
    auto screen = fixture.PushScreen(stack.Value(), config);
    REQUIRE(screen);
    constexpr Guid leave{0x55473243, 0x61};
    PlayerScreenUi* screens = fixture.ScreenUi(second.Value());
    REQUIRE(screens != nullptr);
    REQUIRE(screens->AddActionMapping({Guid{}, leave, 0}));
    const Guid actions[] = {leave};
    const char* const keys[] = {"Gamepad_FaceButton_Right"};
    REQUIRE(ScreenActionSetContext(fixture, second.Value(), Span<const Guid>(actions, 1),
                                   Span<const char* const>(keys, 1)));
    SelfLeaveAction leaveAction{fixture.viewport.PlayerLayer(second.Value()),
                                stack.Value().element.Get(), fixture.client.Get(), second.Value()};
    REQUIRE(SelfLeaveBind(fixture, screen.Value(), leave, leaveAction));

    GameInputFilter filter;
    Array<input::InputEvent> toGame(fixture.allocator);
    const uint32 south = 1u << static_cast<uint32>(input::GamepadButton::South);
    const uint32 east = 1u << static_cast<uint32>(input::GamepadButton::East);
    const auto padFrame = [&](uint32 buttons) noexcept {
        input::GamepadSnapshot snapshot;
        snapshot.connected = true;
        snapshot.buttons = buttons;
        const auto event = input::InputEvent::Gamepad(1, snapshot);
        toGame.Clear();
        return filter
            .Filter(*fixture.client, fixture.viewport, Span<const input::InputEvent>(&event, 1),
                    toGame)
            .IsOk();
    };

    // 한 프레임 돌려 키 테이블을 복사하고, South를 쥔 채(focus가 없어 UI 패드 상태에 맞춘다) East로
    // 나간 뒤 모두 놓는다(놓음은 어느 플레이어에게도 가지 않는다).
    REQUIRE(padFrame(0));
    REQUIRE(padFrame(south));
    CHECK(leaveAction.calls == 0);
    REQUIRE(padFrame(south | east));
    CHECK(leaveAction.calls == 1 && leaveAction.removed == ErrorCode::None);
    REQUIRE(padFrame(0));

    auto rejoined = fixture.AddPlayer(1);
    REQUIRE(rejoined);
    REQUIRE(fixture.SetMode(rejoined.Value(), InputModeGameAndUi{}));
    auto accept = PadAcceptPlace(fixture, rejoined.Value());
    REQUIRE(accept);
    auto user = fixture.viewport.PlayerUser(rejoined.Value());
    REQUIRE(user);
    REQUIRE(fixture.viewport.App().SetFocus(user.Value(), accept.Value()));
    REQUIRE(padFrame(south));
    CHECK(accept.Value()->accepts == 1);
    REQUIRE(padFrame(0));
    CHECK(fixture.viewport.PlayerLayer(rejoined.Value())->RemoveChild(*accept.Value()));
    CHECK(fixture.ReleaseStack(stack.Value()));
}

// 6a32846d6 리뷰 L1: 라우터 고르기(설정 적용의 focus 비우기)에서 focus 잃음 처리기가 플레이어를
// 지우면 그 사건은 RouteKey를 거치지 않는다 — 거르기가 그 패드 상태도 UI에 맞춰, 같은
// ControllerId로 다시 들어온 플레이어가 focus 대상에서 누른 첫 South를 UI가 받는다.
TEST(UiWorld_GamepadStateSyncsWhenRouterSelectionRemovesThePlayer) {
    ViewportFixture fixture;
    REQUIRE(fixture.Start());
    auto* subsystem = fixture.Subsystem();
    REQUIRE(subsystem->Attach(fixture.viewport));
    auto second = fixture.AddPlayer(1);
    REQUIRE(second);
    const ObjectHandle first = fixture.Player(0);
    REQUIRE(fixture.SetMode(first, InputModeGameAndUi{}));
    auto stack = fixture.PlaceStack(first, 0);
    REQUIRE(stack);
    auto target = FocusLeavingPlace(fixture, first);
    REQUIRE(target);
    auto user = fixture.viewport.PlayerUser(first);
    REQUIRE(user);
    REQUIRE(fixture.viewport.App().SetFocus(user.Value(), target.Value()));

    GameInputFilter filter;
    Array<input::InputEvent> toGame(fixture.allocator);
    const uint32 south = 1u << static_cast<uint32>(input::GamepadButton::South);
    const auto padFrame = [&](uint32 buttons) noexcept {
        input::GamepadSnapshot snapshot;
        snapshot.connected = true;
        snapshot.buttons = buttons;
        const auto event = input::InputEvent::Gamepad(0, snapshot);
        toGame.Clear();
        return filter
            .Filter(*fixture.client, fixture.viewport, Span<const input::InputEvent>(&event, 1),
                    toGame)
            .IsOk();
    };

    // focus 대상이 South를 받는다(UI 패드 상태에 South가 눌려 있다).
    REQUIRE(padFrame(south));
    // Game 화면을 올리면 다음 사건의 라우터 고르기가 그 설정을 적용해 focus를 비우고, 처리기가
    // 플레이어를 지운다 — 그 사건(South 놓음)은 RouteKey를 거치지 않는다.
    REQUIRE(fixture.PushScreen(stack.Value(), ui::ScreenInputConfig::WithCapture(
                                                  ui::ScreenInputMode::Game,
                                                  ui::MouseCaptureMode::CapturePermanently, true)));
    handlerRemoval =
        HandlerPlayerRemoval{fixture.client.Get(), first, fixture.viewport.PlayerLayer(first),
                             target.Value().Get(), stack.Value().element.Get()};
    REQUIRE(padFrame(0));
    const HandlerPlayerRemoval removal = handlerRemoval;
    handlerRemoval = {};
    CHECK(removal.calls == 1 && removal.result == ErrorCode::None);
    CHECK(fixture.Player(0) == second.Value());

    auto rejoined = fixture.AddPlayer(0);
    REQUIRE(rejoined);
    REQUIRE(fixture.SetMode(rejoined.Value(), InputModeGameAndUi{}));
    auto accept = PadAcceptPlace(fixture, rejoined.Value());
    REQUIRE(accept);
    auto rejoinedUser = fixture.viewport.PlayerUser(rejoined.Value());
    REQUIRE(rejoinedUser);
    REQUIRE(fixture.viewport.App().SetFocus(rejoinedUser.Value(), accept.Value()));
    REQUIRE(padFrame(south));
    CHECK(accept.Value()->accepts == 1);
    REQUIRE(padFrame(0));
    CHECK(fixture.viewport.PlayerLayer(rejoined.Value())->RemoveChild(*accept.Value()));
    CHECK(fixture.ReleaseStack(stack.Value()));
}

// 6a32846d6 리뷰 nit 2: 플레이어 layer가 없는(HUD를 뗀) 동안의 창 focus 잃음도 UI·viewport에
// 알린다 — 걸려 있던 capture가 풀린다.
TEST(UiWorld_WindowFocusLossWithoutPlayerLayersReleasesCapture) {
    ViewportFixture fixture;
    REQUIRE(fixture.Start());
    auto* subsystem = fixture.Subsystem();
    REQUIRE(subsystem->Attach(fixture.viewport));
    const ObjectHandle player = fixture.Player(0);
    REQUIRE(fixture.SetMode(player, InputModeGameOnly{}));
    REQUIRE(fixture.viewport.IsCaptured());
    subsystem->Detach();
    REQUIRE(!fixture.viewport.PlayerLayer(player));
    REQUIRE(fixture.viewport.IsCaptured());

    GameInputFilter filter;
    Array<input::InputEvent> toGame(fixture.allocator);
    const auto lost = input::InputEvent::FocusLost();
    REQUIRE(filter.Filter(*fixture.client, fixture.viewport,
                          Span<const input::InputEvent>(&lost, 1), toGame));
    CHECK(!fixture.viewport.IsCaptured());
    // 창 사건은 늘 게임에도 간다.
    REQUIRE(toGame.Size() == 1);
    CHECK(toGame[0].type == input::InputEventType::FocusLost);
}

// 848331c2e 리뷰 L1: 라우터 고르기(Game capture 화면 설정 적용의 focus 비우기)에서 처리기가
// 플레이어를 지워 창 사건이 viewport RouteInput에 닿지 않아도, 거르기가 그 창 사건을 알려 걸린
// capture를 푼다.
TEST(UiWorld_WindowEventReachesTheViewportWhenRouterSelectionRemovesThePlayer) {
    ViewportFixture fixture;
    REQUIRE(fixture.Start());
    auto* subsystem = fixture.Subsystem();
    REQUIRE(subsystem->Attach(fixture.viewport));
    auto second = fixture.AddPlayer(1);
    REQUIRE(second);
    const ObjectHandle first = fixture.Player(0);
    REQUIRE(fixture.SetMode(first, InputModeGameAndUi{}));
    auto stack = fixture.PlaceStack(first, 0);
    REQUIRE(stack);
    auto target = FocusLeavingPlace(fixture, first);
    REQUIRE(target);
    auto user = fixture.viewport.PlayerUser(first);
    REQUIRE(user);

    // UI 밖 누름(게임 몫)이 누르는 동안의 capture를 건다(놓음은 보내지 않는다).
    GameInputFilter filter;
    Array<input::InputEvent> toGame(fixture.allocator);
    const auto press = MouseEvent(input::InputEventType::MouseDown, OutsideTarget);
    REQUIRE(filter.Filter(*fixture.client, fixture.viewport,
                          Span<const input::InputEvent>(&press, 1), toGame));
    REQUIRE(fixture.viewport.IsCaptured());
    REQUIRE(fixture.viewport.App().SetFocus(user.Value(), target.Value()));
    REQUIRE(fixture.PushScreen(stack.Value(), ui::ScreenInputConfig::WithCapture(
                                                  ui::ScreenInputMode::Game,
                                                  ui::MouseCaptureMode::CapturePermanently, true)));
    handlerRemoval =
        HandlerPlayerRemoval{fixture.client.Get(), first, fixture.viewport.PlayerLayer(first),
                             target.Value().Get(), stack.Value().element.Get()};

    toGame.Clear();
    input::InputEvent lost = input::InputEvent::FocusLost();
    lost.type = input::InputEventType::PointerCaptureLost;
    REQUIRE(filter.Filter(*fixture.client, fixture.viewport,
                          Span<const input::InputEvent>(&lost, 1), toGame));
    const HandlerPlayerRemoval removal = handlerRemoval;
    handlerRemoval = {};
    CHECK(removal.calls == 1 && removal.result == ErrorCode::None);
    CHECK(fixture.Player(0) == second.Value());
    CHECK(!fixture.viewport.IsCaptured());
    CHECK(fixture.ReleaseStack(stack.Value()));
}
