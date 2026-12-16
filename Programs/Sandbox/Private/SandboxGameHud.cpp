#include "SandboxGameHud.h"

#include "ScreenHost.h"

#include <AssetRuntime/AssetManager.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Engine/Engine.h>
#include <EngineAssets/EngineAssetsSubsystem.h>
#include <Gameplay/GameInstance.generated.h>
#include <Gameplay/GameInstance.h>
#include <Gameplay/GameInstanceClient.h>
#include <UiWidget/Core/UserWidget.generated.h>
#include <UiWidget/Core/WidgetAsset.generated.h>
#include <UiWidget/Core/WidgetAsset.h>
#include <Gameplay/LocalPlayer.generated.h>
#include <Gameplay/LocalPlayer.h>
#include <UiWorld/GameViewportUiSubsystem.h>
#include <UiWorld/PlayerScreenUi.h>

namespace sandbox {

namespace {

inline constexpr LogCategory LogSandboxHud{"Sandbox.Hud"};

// HUD 동기 로드 위치 이름이다(AssetManager::LoadBlocking site).
constexpr const char SandboxHudLoadSite[] = "Sandbox HUD";

// 첫 LocalPlayer와 지금 World다(없으면 빈 handle·null).
struct SandboxHudOwner {
    ObjectHandle player;
    World* world = nullptr;
};

} // namespace

SandboxGameHud::SandboxGameHud(Allocator& allocator, platform::Window& window) noexcept
    : allocator_(allocator), host_(window), viewport_(allocator, host_) {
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

    AssetRequest request;
    request.id = id.Value();
    request.expectedType = GeneratedType<ui::WidgetAsset>::Id();
    auto lease = manager.LoadBlocking(request, SandboxHudLoadSite);
    if (!lease) {
        Log::Error(LogSandboxHud, "The game HUD {Path} could not be loaded: {Error}",
                   SandboxGameHudPath, ErrorCodeName(lease.Error()));
        return Result<bool>::Failure(lease.Error());
    }

    // 에셋 Registry 범위에서 Compile한다. template이 객체 그래프 byte를 복사해 쥐므로 lease는 이
    // 함수 끝에서 놓아도 된다.
    Result<ui::WidgetTemplate> compiled = Result<ui::WidgetTemplate>::Failure(ErrorCode::NotFound);
    auto opened = manager.With(lease.Value(), [&](ObjectHandle object) noexcept {
        ObjectRegistry& registry = manager.Registry();
        auto asset = registry.Resolve<ui::WidgetAsset>(registry.OwnerAccess(), object);
        compiled = asset ? asset.Value().Get().Value()->Compile(registry, allocator_)
                         : Result<ui::WidgetTemplate>::Failure(asset.Error());
    });
    if (!opened || !compiled) {
        const ErrorCode error = !opened ? opened.Error() : compiled.Error();
        Log::Error(LogSandboxHud, "The game HUD {Path} could not be compiled: {Error}",
                   SandboxGameHudPath, ErrorCodeName(error));
        return Result<bool>::Failure(error);
    }

    ObjectRegistry& objects = engine.Objects();
    Result<RootRef<ui::UserWidget>> instance =
        Result<RootRef<ui::UserWidget>>::Failure(ErrorCode::NotReady);
    {
        ObjectAccessScope scope(objects.OwnerAccess());
        instance = compiled.Value().Instantiate(objects);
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

    if (auto created = viewport_.Create(); !created) {
        Log::Error(LogSandboxHud, "The game viewport UI could not be created: {Error}",
                   ErrorCodeName(created.Error()));
        return Result<bool>::Failure(created.Error());
    }

    if (auto attached = subsystem->Attach(viewport_); !attached) {
        Log::Error(LogSandboxHud, "The game viewport UI could not be attached: {Error}",
                   ErrorCodeName(attached.Error()));
        return Result<bool>::Failure(attached.Error());
    }

    // UE AddToPlayerScreen처럼 첫 플레이어 화면에 붙이고 World가 사라지면 뗀다(기본 slot).
    GameViewportWidgetSlot slot;
    slot.world = owner.world;
    if (auto added = subsystem->AddWidgetForPlayer(instance.Value().Handle(), owner.player, slot);
        !added) {
        subsystem->Detach();
        Log::Error(LogSandboxHud, "The game HUD could not be added to the player screen: {Error}",
                   ErrorCodeName(added.Error()));
        return Result<bool>::Failure(added.Error());
    }

    hud_ = Move(instance.Value());
    subsystem_ = subsystem;
    client_ = &client;
    player_ = owner.player;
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

    screen_ = &screen;
    screen.AttachGameViewport(&viewport_);
    Log::Info(LogSandboxHud, "Game HUD {Path} is shown", SandboxGameHudPath);
    return Result<bool>::Success(true);
}

void SandboxGameHud::Hide() noexcept {
    if (subsystem_ == nullptr) {
        return;
    }

    if (screen_ != nullptr) {
        screen_->AttachGameViewport(nullptr);
    }

    subsystem_->Detach();
    hud_.Reset();
    screen_ = nullptr;
    subsystem_ = nullptr;
    client_ = nullptr;
    player_ = {};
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

template <class Fn>
Result<void> SandboxGameHud::WithPlayerScreens(Fn&& fn) noexcept {
    if (subsystem_ == nullptr || client_ == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    Result<void> result = Result<void>::Failure(ErrorCode::NotFound);
    auto borrowed = client_->WithInstance([&](GameInstance& game) noexcept {
        return game.WithLocalPlayer(player_, [&](LocalPlayer& local) noexcept {
            if (auto* screens = local.GetSubsystem<PlayerScreenUi>(); screens != nullptr) {
                result = fn(*screens);
            }
        });
    });
    return borrowed ? Move(result) : Result<void>::Failure(borrowed.Error());
}

} // namespace sandbox
