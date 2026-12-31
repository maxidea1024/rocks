#include "SandboxGameHud.h"

#include "SandboxPauseScreen.h"
#include "ScreenHost.h"

#include <AssetRuntime/AssetManager.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Engine/Engine.h>
#include <EngineAssets/EngineAssetsSubsystem.h>
#include <Gameplay/GameInstance.generated.h>
#include <Gameplay/GameInstance.h>
#include <Gameplay/GameInstanceClient.h>
#include <UiWidget/Core/AssetManagerWidgetAssetSource.h>
#include <UiWidget/Core/UserWidget.generated.h>
#include <UiWidget/Core/WidgetTemplateLibrary.h>
#include <Gameplay/LocalPlayer.generated.h>
#include <Gameplay/LocalPlayer.h>
#include <InputActions/InputContext.generated.h>
#include <UiConversationSample/ConversationSampleNames.h>
#include <UiInventorySample/InventorySampleNames.h>
#include <UiScreens/Screen.generated.h>
#include <UiScreens/ScreenInputRouter.h>
#include <UiScreens/ScreenStackWidget.generated.h>
#include <UiWindowHost/Services/UiAccessibilitySettings.h>
#include <UiWidget/Core/WidgetTree.generated.h>
#include <UiWebBrowser/WebBrowserPresenter.h>
#include <WebBrowser/BrowserEngineRegistry.h>
#include <UiWorld/ActionIconWidget.generated.h>
#include <UiWorld/BoundActionBarWidget.generated.h>
#include <UiWorld/BoundActionButtonWidget.generated.h>
#include <UiWorld/GameViewportUiSubsystem.h>
#include <UiWorld/InputIconSubsystem.h>
#include <UiWorld/PlayerScreenUi.h>

namespace sandbox {

namespace {

inline constexpr LogCategory LogSandboxHud{"Sandbox.Hud"};

// HUD 입력 context 동기 로드 위치 이름이다(AssetManager::LoadBlocking site).
constexpr const char SandboxHudContextLoadSite[] = "Sandbox HUD input context";
// 견본 단추의 아이콘 하위 Widget 이름이다(BoundActionButtonWidget 기본 트리 — 51.7절 UG3c 2항).
constexpr StringView SandboxHudActionIconName = "actionIcon";
// 화면 스택 등록 layer다(HUD 화면 하나뿐).
constexpr int32 SandboxHudScreensLayer = 0;
// 견본 화면 입력 context 우선순위다.
constexpr int32 SandboxHudContextPriority = 0;

// 첫 LocalPlayer와 지금 World다(없으면 빈 handle·null).
struct SandboxHudOwner {
    ObjectHandle player;
    World* world = nullptr;
};

} // namespace

SandboxGameHud::SandboxGameHud(Allocator& allocator, platform::Window& window) noexcept
    : allocator_(allocator), window_(window), host_(window), viewport_(allocator, host_),
      inventory_(allocator), conversation_(allocator) {
}

SandboxGameHud::~SandboxGameHud() noexcept {
    Hide();
}

Result<bool> SandboxGameHud::Show(Engine& engine, GameInstanceClient& client,
                                  screen::ScreenHost& screen, bool required) noexcept {
    if (subsystem_ != nullptr) {
        return Result<bool>::Failure(ErrorCode::Busy);
    }

    GameViewportUiSubsystem* subsystem = engine.GetSubsystem<GameViewportUiSubsystem>();
    if (subsystem == nullptr) {
        Log::Error(LogSandboxHud, "The game HUD needs the GameViewportUi engine subsystem");
        return Result<bool>::Failure(ErrorCode::NotFound);
    }

    // /Game 쿠킹이 없거나 HUD가 매니페스트에 없으면 --hud가 아닐 때만 HUD 없이 돈다.
    EngineAssetsSubsystem* assets = engine.GetSubsystem<EngineAssetsSubsystem>();
    if (assets == nullptr) {
        if (!required) {
            Log::Info(LogSandboxHud, "The game HUD is not shown: there is no /Game cook");
            return Result<bool>::Success(false);
        }

        Log::Error(LogSandboxHud, "--hud needs a /Game cook (asset.cooked_root)");
        return Result<bool>::Failure(ErrorCode::NotFound);
    }

    AssetManager& manager = assets->Manager();
    auto id = manager.FindByPath(SandboxGameHudPath);
    if (!id) {
        if (id.Error() == ErrorCode::NotFound && !required) {
            Log::Info(LogSandboxHud, "The game HUD is not shown: the cook has no {Path}",
                      SandboxGameHudPath);
            return Result<bool>::Success(false);
        }

        Log::Error(LogSandboxHud,
                   "The game HUD {Path} is not in the cook: {Error} (write it with "
                   "ui-sample-content and cook again)",
                   SandboxGameHudPath, ErrorCodeName(id.Error()));
        return Result<bool>::Failure(id.Error());
    }

    // 목록 엔트리·스타일 시트까지 풀어야 하므로 WidgetAsset::Compile이 아니라 라이브러리로 만든다.
    // template이 객체 그래프 byte를 복사해 쥐므로 라이브러리와 소스는 여기서 끝난다.
    ui::AssetManagerWidgetAssetSource source(manager);
    ui::WidgetTemplateLibrary library(source, allocator_);
    ui::WidgetCompileDiagnostic why(allocator_);
    auto compiled = library.FindOrCompile(id.Value(), &why);
    if (!compiled) {
        Log::Error(LogSandboxHud, "The game HUD {Path} could not be compiled: {Error} ({Why})",
                   SandboxGameHudPath, ErrorCodeName(compiled.Error()),
                   ui::WidgetCompileDiagnosticName(why.code));
        return Result<bool>::Failure(compiled.Error());
    }

    ObjectRegistry& objects = engine.Objects();
    Result<RootRef<ui::UserWidget>> instance =
        Result<RootRef<ui::UserWidget>>::Failure(ErrorCode::NotReady);
    {
        ObjectAccessScope scope(objects.OwnerAccess());
        instance = compiled.Value()->Instantiate(objects);
    }

    if (!instance) {
        Log::Error(LogSandboxHud, "The game HUD {Path} could not be instantiated: {Error}",
                   SandboxGameHudPath, ErrorCodeName(instance.Error()));
        return Result<bool>::Failure(instance.Error());
    }

    SandboxHudOwner owner;
    (void)client.WithInstance([&](GameInstance& game) noexcept {
        owner.player = game.LocalPlayerCount() != 0 ? game.LocalPlayerAt(0) : ObjectHandle{};
        owner.world = game.CurrentWorld();
    });
    if (owner.player.IsNull() || owner.world == nullptr) {
        Log::Error(LogSandboxHud, "The game HUD needs a local player and a world");
        return Result<bool>::Failure(ErrorCode::NotFound);
    }

    // 동작 표시줄 견본(51.7절 UG3c4c): 화면 스택·표시줄·입력 에셋을 찾는다(낡은 쿠킹이면 HUD
    // 경로가 없을 때와 같은 규칙).
    auto prepared = PrepareActions(engine, manager, instance.Value().Handle(), required);
    if (!prepared || !prepared.Value()) {
        return prepared;
    }

    if (auto shaped = ApplyTextShaper(engine, instance.Value().Handle()); !shaped) {
        Log::Error(LogSandboxHud, "The game HUD text shaper could not be set: {Error}",
                   ErrorCodeName(shaped.Error()));
        contextLease_ = AssetLease{};
        return Result<bool>::Failure(shaped.Error());
    }

    // 원인은 준비 함수가 남긴다.
    if (auto ready = PrepareInventory(manager); !ready) {
        contextLease_ = AssetLease{};
        return Result<bool>::Failure(ready.Error());
    }

    if (auto ready = PrepareConversation(manager); !ready) {
        contextLease_ = AssetLease{};
        return Result<bool>::Failure(ready.Error());
    }

    if (auto created = viewport_.Create(); !created) {
        Log::Error(LogSandboxHud, "The game viewport UI could not be created: {Error}",
                   ErrorCodeName(created.Error()));
        return Result<bool>::Failure(created.Error());
    }

    AttachWebBrowsers(engine, screen);
    if (auto attached = subsystem->Attach(viewport_); !attached) {
        Log::Error(LogSandboxHud, "The game viewport UI could not be attached: {Error}",
                   ErrorCodeName(attached.Error()));
        contextLease_ = AssetLease{};
        return Result<bool>::Failure(attached.Error());
    }

    // 쿠킹 텍스처 아이콘을 그리는 해석기다(Hide가 뗀다).
    if (resolver_ != nullptr) {
        if (auto resolved = viewport_.App().SetAssetResolver(resolver_); !resolved) {
            subsystem->Detach();
            contextLease_ = AssetLease{};
            Log::Error(LogSandboxHud, "The game HUD asset resolver could not be set: {Error}",
                       ErrorCodeName(resolved.Error()));
            return Result<bool>::Failure(resolved.Error());
        }
    }

    // 화면 스택은 Element를 만들기 전에 그 플레이어 화면 입력에 등록한다(AddScreens 계약).
    if (auto registered = WithScreensOf(client, owner.player,
                                        [this](PlayerScreenUi& screens) noexcept {
                                            return screens.AddScreens(screens_,
                                                                      SandboxHudScreensLayer);
                                        });
        !registered) {
        (void)viewport_.App().SetAssetResolver(nullptr);
        subsystem->Detach();
        contextLease_ = AssetLease{};
        Log::Error(LogSandboxHud, "The game HUD screen stack could not be registered: {Error}",
                   ErrorCodeName(registered.Error()));
        return Result<bool>::Failure(registered.Error());
    }

    // UE AddToPlayerScreen처럼 첫 플레이어 화면에 붙이고 World가 사라지면 뗀다(기본 slot).
    GameViewportWidgetSlot slot;
    slot.world = owner.world;
    if (auto added = subsystem->AddWidgetForPlayer(instance.Value().Handle(), owner.player, slot);
        !added) {
        (void)viewport_.App().SetAssetResolver(nullptr);
        subsystem->Detach();
        contextLease_ = AssetLease{};
        Log::Error(LogSandboxHud, "The game HUD could not be added to the player screen: {Error}",
                   ErrorCodeName(added.Error()));
        return Result<bool>::Failure(added.Error());
    }

    hud_ = Move(instance.Value());
    subsystem_ = subsystem;
    client_ = &client;
    engine_ = &engine;
    player_ = owner.player;
    if (auto attached = AttachTextInput(); !attached) {
        Log::Error(LogSandboxHud, "The game HUD text input could not be prepared: {Error}",
                   ErrorCodeName(attached.Error()));
        Hide();
        return Result<bool>::Failure(attached.Error());
    }

    if (auto pushed = PushActionScreen(engine); !pushed) {
        Log::Error(LogSandboxHud, "The game HUD action screen could not be shown: {Error}",
                   ErrorCodeName(pushed.Error()));
        Hide();
        return Result<bool>::Failure(pushed.Error());
    }

    // UE AddToPlayerScreen만으로는 입력 모드가 바뀌지 않는다. Sandbox는 HUD와 게임을 같이 쓰므로
    // GameAndUi다 — GameOnly의 영구 capture면 첫 클릭이 커서를 가둔다.
    auto mode = WithPlayerScreens([](PlayerScreenUi& screens) noexcept {
        return screens.SetInputMode(InputModeGameAndUi{});
    });
    if (!mode) {
        Log::Error(LogSandboxHud, "The game HUD input mode could not be set: {Error}",
                   ErrorCodeName(mode.Error()));
        Hide();
        return Result<bool>::Failure(mode.Error());
    }

    // 보관 레이어·내용 그림자의 텍스처를 만든다(Hide가 뗀다).
    if (auto attached = viewport_.AttachRenderer(screen.UiRenderer()); !attached) {
        Log::Error(LogSandboxHud, "The game HUD surfaces could not be prepared: {Error}",
                   ErrorCodeName(attached.Error()));
        Hide();
        return Result<bool>::Failure(attached.Error());
    }

    AttachAccessibility();
    screen_ = &screen;
    screen.AttachGameViewport(&viewport_);
    Log::Info(LogSandboxHud, "Game HUD {Path} is shown", SandboxGameHudPath);
    return Result<bool>::Success(true);
}

void SandboxGameHud::Hide() noexcept {
    if (subsystem_ == nullptr) {
        return;
    }

    Log::Info(LogSandboxHud,
              "Game HUD paint cache: {Reused} branches reused in {Rebuilds} rebuilds",
              reusedBranches_, paintRebuilds_);
    paintRebuilds_ = 0;
    reusedBranches_ = 0;

    if (screen_ != nullptr) {
        screen_->AttachGameViewport(nullptr);
    }

    if (accessibility_) {
        accessibility_->Detach();
        accessibility_ = {};
    }

    DetachTextInput();
    viewport_.DetachRenderer();

    // 화면 동작 mapping은 플레이어 화면 입력에 남으므로 뗀다 — 남으면 같은 플레이어로 다시 Show할
    // 때 AddActionMapping이 AlreadyExists다. 붙이기 전에 실패했으면 NotFound다(할 일 없음).
    const bool inventory = inventory_.IsReady();
    const AssetId mapped[] = {
        jumpAction_,
        pauseAction_,
        inventory_.OpenAction(),
        inventory ? AssetId{inventory_sample::InventoryUseActionId} : AssetId{},
        inventory ? AssetId{inventory_sample::InventoryViewActionId} : AssetId{},
        conversation_.Kind() == SandboxConversationKind::Dialogue
            ? AssetId{conversation_sample::ConversationContinueActionId}
            : AssetId{}};
    for (const AssetId& action : mapped) {
        if (action.IsNull()) {
            continue;
        }

        auto removed = WithPlayerScreens([&action](PlayerScreenUi& screens) noexcept {
            return screens.RemoveActionMapping(Guid{}, action.value);
        });
        if (!removed && removed.Error() != ErrorCode::NotFound) {
            Log::Warning(LogSandboxHud, "A game HUD action mapping could not be removed: {Error}",
                         ErrorCodeName(removed.Error()));
        }
    }

    (void)viewport_.App().SetAssetResolver(nullptr);
    // Detach가 화면 스택 등록을 지운다(창을 떼면 등록이 모두 지워진다 — AddScreens).
    subsystem_->Detach();
    // 견본 화면들은 HUD 화면 스택 아래 객체라 HUD보다 먼저 놓는다.
    inventory_.Release(engine_->Objects());
    conversation_.Release(engine_->Objects());
    hud_.Reset();
    contextLease_ = AssetLease{};
    screen_ = nullptr;
    subsystem_ = nullptr;
    client_ = nullptr;
    engine_ = nullptr;
    player_ = {};
    screens_ = {};
    actionBar_ = {};
    actionScreen_ = {};
    jumpAction_ = {};
    pauseAction_ = {};
    context_ = {};
}

GameViewportUi* SandboxGameHud::Viewport() noexcept {
    return subsystem_ != nullptr ? &viewport_ : nullptr;
}

Result<void> SandboxGameHud::SetUiOnlyInput(bool uiOnly) noexcept {
    return WithPlayerScreens([uiOnly](PlayerScreenUi& screens) noexcept {
        return uiOnly ? screens.SetInputMode(InputModeUiOnly{})
                      : screens.SetInputMode(InputModeGameOnly{});
    });
}

Result<void> SandboxGameHud::SetGameAndUiInput() noexcept {
    return WithPlayerScreens([](PlayerScreenUi& screens) noexcept {
        return screens.SetInputMode(InputModeGameAndUi{});
    });
}

template <class Fn>
Result<void> SandboxGameHud::WithPlayerScreens(Fn&& fn) noexcept {
    if (subsystem_ == nullptr || client_ == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    return WithScreensOf(*client_, player_, fn);
}

template <class Fn>
Result<void> SandboxGameHud::WithScreensOf(GameInstanceClient& client, ObjectHandle player,
                                           Fn&& fn) noexcept {
    Result<void> result = Result<void>::Failure(ErrorCode::NotFound);
    auto borrowed = client.WithInstance([&](GameInstance& game) noexcept {
        return game.WithLocalPlayer(player, [&](LocalPlayer& local) noexcept {
            if (auto* screens = local.GetSubsystem<PlayerScreenUi>(); screens != nullptr) {
                result = fn(*screens);
            }
        });
    });
    return borrowed ? Move(result) : Result<void>::Failure(borrowed.Error());
}

Result<bool> SandboxGameHud::PrepareActions(Engine& engine, AssetManager& manager, ObjectHandle hud,
                                            bool required) noexcept {
    ObjectHandle screens;
    ObjectHandle bar;
    {
        ObjectRegistry& objects = engine.Objects();
        const ObjectAccessContext access = objects.OwnerAccess();
        ObjectAccessScope scope(access);
        auto widget = objects.Resolve<ui::UserWidget>(access, hud);
        auto tree =
            widget ? objects.Resolve<ui::WidgetTree>(access, widget.Value().Get().Value()->Tree())
                   : Result<Borrow<ui::WidgetTree>>::Failure(widget.Error());
        if (tree) {
            auto foundScreens =
                tree.Value().Get().Value()->FindWidget(objects, SandboxGameHudScreensName);
            auto foundBar =
                tree.Value().Get().Value()->FindWidget(objects, SandboxGameHudActionBarName);
            screens = foundScreens ? foundScreens.Value() : ObjectHandle{};
            bar = foundBar ? foundBar.Value() : ObjectHandle{};
        }
    }

    auto jump = manager.FindByPath(SandboxGameHudJumpActionPath);
    auto pause = manager.FindByPath(SandboxGameHudPauseActionPath);
    auto context = manager.FindByPath(SandboxGameHudContextPath);
    if (screens.IsNull() || bar.IsNull() || !jump || !pause || !context) {
        if (!required) {
            Log::Info(LogSandboxHud,
                      "The game HUD is not shown: the cook has a HUD without the action bar sample "
                      "(write it with ui-sample-content and cook again)");
            return Result<bool>::Success(false);
        }

        Log::Error(LogSandboxHud,
                   "The game HUD {Path} has no action bar sample (screens {Screens}, action bar "
                   "{Bar}, {Jump} {JumpFound}, {Pause} {PauseFound}, {Context} {ContextFound}) — "
                   "write it with ui-sample-content and cook again",
                   SandboxGameHudPath, !screens.IsNull(), !bar.IsNull(),
                   SandboxGameHudJumpActionPath, static_cast<bool>(jump),
                   SandboxGameHudPauseActionPath, static_cast<bool>(pause),
                   SandboxGameHudContextPath, static_cast<bool>(context));
        return Result<bool>::Failure(ErrorCode::NotFound);
    }

    // 화면이 PC에 넣는 context는 로드하지 않는다(Screen::SetInputMapping) — HUD가 상주시킨다.
    AssetRequest request;
    request.id = context.Value();
    request.expectedType = GeneratedType<input::InputContext>::Id();
    auto lease = manager.LoadBlocking(request, SandboxHudContextLoadSite);
    if (!lease) {
        Log::Error(LogSandboxHud, "The game HUD input context {Path} could not be loaded: {Error}",
                   SandboxGameHudContextPath, ErrorCodeName(lease.Error()));
        return Result<bool>::Failure(lease.Error());
    }

    screens_ = screens;
    actionBar_ = bar;
    jumpAction_ = jump.Value();
    pauseAction_ = pause.Value();
    context_ = context.Value();
    contextLease_ = Move(lease.Value());
    return Result<bool>::Success(true);
}

Result<void> SandboxGameHud::ApplyTextShaper(Engine& engine, ObjectHandle hud) noexcept {
    if (!shaper_) {
        return Result<void>::Success();
    }

    ObjectRegistry& objects = engine.Objects();
    const ObjectAccessContext access = objects.OwnerAccess();
    ObjectAccessScope scope(access);
    auto widget = objects.Resolve<ui::UserWidget>(access, hud);
    if (!widget) {
        return Result<void>::Failure(widget.Error());
    }

    auto tree =
        objects.ResolveForWrite<ui::WidgetTree>(access, widget.Value().Get().Value()->Tree());
    if (!tree) {
        return Result<void>::Failure(tree.Error());
    }

    tree.Value().Get().Value()->SetTextShaper(shaper_);
    return Result<void>::Success();
}

Result<void> SandboxGameHud::PrepareInventory(AssetManager& manager) noexcept {
    // 목록 엔트리의 이름·수량 글자는 글꼴 서비스가 있어야 만들어진다(TextLabelWidget NotReady).
    if (!shaper_) {
        if (inventoryRequired_) {
            Log::Error(LogSandboxHud, "--inventory needs text fonts, which are not loaded");
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        Log::Info(LogSandboxHud, "The sample inventory is not offered: no text fonts are loaded");
        return Result<void>::Success();
    }

    auto ready = inventory_.Prepare(manager, inventoryRequired_);
    return ready ? Result<void>::Success() : Result<void>::Failure(ready.Error());
}

Result<void> SandboxGameHud::PrepareConversation(AssetManager& manager) noexcept {
    if (conversationKind_ == SandboxConversationKind::None) {
        return Result<void>::Success();
    }

    if (!shaper_) {
        Log::Error(LogSandboxHud, "--conversation needs text fonts, which are not loaded");
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    return conversation_.Prepare(manager, conversationKind_);
}

Result<void> SandboxGameHud::PushActionScreen(Engine& engine) noexcept {
    {
        ObjectRegistry& objects = engine.Objects();
        const ObjectAccessContext access = objects.OwnerAccess();
        ObjectAccessScope scope(access);
        auto stack = objects.ResolveForWrite<ui::ScreenStackWidget>(access, screens_);
        if (!stack) {
            return Result<void>::Failure(stack.Error());
        }

        auto pushed =
            stack.Value().Get().Value()->PushScreen(ClassRef<ui::Screen>::Of<ui::Screen>());
        if (!pushed) {
            return Result<void>::Failure(pushed.Error());
        }

        actionScreen_ = pushed.Value();
        auto screen = objects.ResolveForWrite<ui::Screen>(access, actionScreen_);
        if (!screen) {
            return Result<void>::Failure(screen.Error());
        }

        // HUD는 게임과 같이 쓴다: 맞지 않은 누름은 게임에 간다(GameAndMenu).
        ui::Screen& value = *screen.Value().Get().Value();
        ui::ScreenInputConfig config;
        config.mode = ui::ScreenInputMode::GameAndMenu;
        value.SetInputConfig(config);
        if (auto mapped = value.SetInputMapping(context_, SandboxHudContextPriority); !mapped) {
            return mapped;
        }

        // 표시 전용이다: 거짓이면 HandleAction(기본 거짓)을 거쳐 누름이 게임에 간다.
        if (auto bound = value.BindAction(
                jumpAction_.value, Delegate<bool()>::CreateLambda([]() noexcept { return false; }));
            !bound) {
            return bound;
        }

        // 일시 정지(51.10절 UG6a 2항): 패드 Start가 같은 스택에 메뉴를 올린다. 면제 장치를 비워
        // key가 없는 키보드·터치 표시줄에서는 뺀다(UE 기본 면제는 마우스·터치 — 단추로 누를 수
        // 있게 남긴다. 견본은 키보드·마우스 메뉴 열기를 다루지 않는다).
        ui::ScreenActionDisplay pauseDisplay;
        pauseDisplay.exemptDevices = 0;
        if (auto bound = value.BindAction(
                pauseAction_.value,
                Delegate<bool()>::CreateLambda([this]() noexcept { return OpenPauseMenu(); }),
                pauseDisplay);
            !bound) {
            return bound;
        }

        // inventory 견본(53.7.5절 UH3e4): 패드 View·키보드 I가 같은 스택에 화면을 올린다.
        if (inventory_.IsReady()) {
            if (auto bound = value.BindAction(
                    inventory_.OpenAction().value,
                    Delegate<bool()>::CreateLambda([this]() noexcept { return OpenInventory(); }));
                !bound) {
                return bound;
            }
        }

        value.SetDisplayBackInActionBar(true);
    }

    return WithPlayerScreens([this](PlayerScreenUi& screens) noexcept {
        if (auto jump = screens.AddActionMapping({Guid{}, jumpAction_.value, 0}); !jump) {
            return jump;
        }

        if (auto pause = screens.AddActionMapping({Guid{}, pauseAction_.value, 0}); !pause) {
            return pause;
        }

        if (conversation_.Kind() == SandboxConversationKind::Dialogue) {
            if (auto next = screens.AddActionMapping(
                    {Guid{}, conversation_sample::ConversationContinueActionId, 0});
                !next) {
                return next;
            }
        }

        if (!inventory_.IsReady()) {
            return Result<void>::Success();
        }

        const Guid actions[] = {inventory_.OpenAction().value,
                                inventory_sample::InventoryUseActionId,
                                inventory_sample::InventoryViewActionId};
        for (const Guid& action : actions) {
            if (auto added = screens.AddActionMapping({Guid{}, action, 0}); !added) {
                return added;
            }
        }

        return Result<void>::Success();
    });
}

bool SandboxGameHud::OpenInventory() noexcept {
    if (engine_ == nullptr || screens_.IsNull()) {
        Log::Error(LogSandboxHud, "The inventory needs the shown game HUD");
        return false;
    }

    if (auto opened = inventory_.Open(engine_->Objects(), screens_); !opened) {
        Log::Error(LogSandboxHud, "The inventory could not be opened: {Error}",
                   ErrorCodeName(opened.Error()));
        return false;
    }

    return true;
}

template <class Fn>
Result<void> SandboxGameHud::WithWorld(Fn&& fn) noexcept {
    if (client_ == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    World* world = nullptr;
    auto borrowed = client_->WithInstance(
        [&world](GameInstance& game) noexcept { world = game.CurrentWorld(); });
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    return world != nullptr ? fn(*world) : Result<void>::Failure(ErrorCode::NotFound);
}

bool SandboxGameHud::OpenConversation() noexcept {
    auto opened = WithWorld([this](World& world) noexcept {
        return conversation_.Open(engine_->Objects(), screens_, world);
    });
    if (!opened) {
        Log::Error(LogSandboxHud, "The conversation sample could not be opened: {Error}",
                   ErrorCodeName(opened.Error()));
    }

    return static_cast<bool>(opened);
}

void SandboxGameHud::AttachAccessibility() noexcept {
    auto attached = ui::WindowAccessibility::Attach(allocator_, viewport_.App(), window_);
    if (!attached) {
        Log::Warning(LogSandboxHud, "Screen readers cannot read the game HUD: {Error}",
                     ErrorCodeName(attached.Error()));
        return;
    }

    accessibility_ = Move(attached.Value());
    if (auto user = viewport_.PlayerUser(player_)) {
        accessibility_->SetUser(user.Value());
    }
}

void SandboxGameHud::AttachWebBrowsers(Engine& engine, screen::ScreenHost& screen) noexcept {
    const auto* browsers = engine.Modules()->Services().Find<web::BrowserEngineRegistry>();
    if (browsers == nullptr || browsers->Engine() == nullptr) {
        return;
    }

    if (auto attached = ui::WebBrowserPresenter::Attach(viewport_.App(), allocator_,
                                                        *browsers->Engine(), screen.UiRenderer());
        !attached) {
        Log::Warning(LogSandboxHud, "The game HUD cannot show web pages: {Error}",
                     ErrorCodeName(attached.Error()));
    }
}

Result<void> SandboxGameHud::AttachTextInput() noexcept {
    if (!textInputEnabled_) {
        return Result<void>::Success();
    }

    auto made = SharedPtr<ui::WindowTextInput>::TryMake(allocator_, window_);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    textInput_ = Move(made.Value());
    return viewport_.App().SetTextInputService(textInput_);
}

void SandboxGameHud::DetachTextInput() noexcept {
    // 확정의 처리기가 Hide를 다시 부를 수 있으므로 먼저 옮긴다.
    const SharedPtr<ui::WindowTextInput> service = Move(textInput_);
    if (!service) {
        return;
    }

    (void)viewport_.App().SetTextInputService({});
    service->Detach();
}

void SandboxGameHud::UpdateAccessibility() noexcept {
    if (!accessibility_) {
        return;
    }

    accessibility_->SetEnabled(ui::ReadUiAccessibilityEnabled());
    // Update는 배치 앞에 온다. 앞 프레임의 배치를 내고, 요청은 이번 배치에 반영되게 그 뒤에 한다.
    accessibility_->Publish();
    accessibility_->RunRequests();
}

void SandboxGameHud::Update() noexcept {
    UpdateAccessibility();
    UpdateConversation();
    if (subsystem_ != nullptr) {
        const ui::UiFrameStatistics& frame = viewport_.Statistics();
        paintRebuilds_ += frame.Get(ui::UiStatistic::PaintRebuilds);
        reusedBranches_ += frame.Get(ui::UiStatistic::PaintReusedBranches);
    }
}

void SandboxGameHud::UpdateConversation() noexcept {
    if (conversation_.Kind() == SandboxConversationKind::None) {
        return;
    }

    // World를 바꾸는 중이면 볼 자막이 없다.
    (void)WithWorld([this](World& world) noexcept {
        conversation_.Update(world);
        return Result<void>::Success();
    });
}

bool SandboxGameHud::OpenPauseMenu() noexcept {
    if (engine_ == nullptr || screens_.IsNull()) {
        Log::Error(LogSandboxHud, "The pause menu needs the shown game HUD");
        return false;
    }

    ObjectRegistry& objects = engine_->Objects();
    const ObjectAccessContext access = objects.OwnerAccess();
    ObjectAccessScope scope(access);
    auto stack = objects.ResolveForWrite<ui::ScreenStackWidget>(access, screens_);
    auto pushed = stack ? stack.Value().Get().Value()->PushScreen(
                              ClassRef<ui::Screen>(ObjectTypeIdOf<SandboxPauseScreen>()))
                        : Result<ObjectHandle>::Failure(stack.Error());
    if (!pushed) {
        Log::Error(LogSandboxHud, "The pause menu could not be pushed on the HUD screens: {Error}",
                   ErrorCodeName(pushed.Error()));
        return false;
    }

    auto menu = objects.ResolveForWrite<SandboxPauseScreen>(access, pushed.Value());
    if (!menu) {
        Log::Error(LogSandboxHud, "The pushed pause menu could not be read: {Error}",
                   ErrorCodeName(menu.Error()));
        return false;
    }

    menu.Value().Get().Value()->SetStack(screens_);
    return true;
}

Result<SandboxGameHudActionBarState> SandboxGameHud::ActionBarState() noexcept {
    if (engine_ == nullptr || actionBar_.IsNull()) {
        return Result<SandboxGameHudActionBarState>::Failure(ErrorCode::NotReady);
    }

    SandboxGameHudActionBarState state;
    if (auto* icons = engine_->GetSubsystem<InputIconSubsystem>(); icons != nullptr) {
        state.showKeys = icons->ShowKeys();
        state.pendingIconSets = icons->PendingIconSets();
    }

    ObjectRegistry& objects = engine_->Objects();
    const ObjectAccessContext access = objects.OwnerAccess();
    ObjectAccessScope scope(access);
    auto bar = objects.Resolve<BoundActionBarWidget>(access, actionBar_);
    if (!bar) {
        return Result<SandboxGameHudActionBarState>::Failure(bar.Error());
    }

    const BoundActionBarWidget& value = *bar.Value().Get().Value();
    state.entries = value.ChildCount();
    auto stack = objects.Resolve<ui::ScreenStackWidget>(access, screens_);
    const ObjectHandle active =
        stack ? stack.Value().Get().Value()->ActiveScreen() : ObjectHandle{};
    if (!active.IsNull() && active == inventory_.Screen()) {
        state.expected = SandboxInventoryActionCount;
    } else if (!active.IsNull() && active == conversation_.Screen()) {
        state.expected = conversation_.ActionCount();
    } else {
        state.expected = SandboxGameHudActionCount + (inventory_.IsReady() ? usize{1} : usize{0});
    }

    for (usize index = 0; index < state.entries; ++index) {
        auto entry = value.EntryAt(objects, index);
        auto button = entry ? objects.Resolve<BoundActionButtonWidget>(access, entry.Value())
                            : Result<Borrow<BoundActionButtonWidget>>::Failure(entry.Error());
        auto tree =
            button ? objects.Resolve<ui::WidgetTree>(access, button.Value().Get().Value()->Tree())
                   : Result<Borrow<ui::WidgetTree>>::Failure(button.Error());
        auto found = tree
                         ? tree.Value().Get().Value()->FindWidget(objects, SandboxHudActionIconName)
                         : Result<ObjectHandle>::Failure(tree.Error());
        auto icon = found ? objects.Resolve<ActionIconWidget>(access, found.Value())
                          : Result<Borrow<ActionIconWidget>>::Failure(found.Error());
        if (icon && icon.Value().Get().Value()->IsIconShown()) {
            ++state.iconsShown;
        }
    }

    return Result<SandboxGameHudActionBarState>::Success(state);
}

} // namespace sandbox
