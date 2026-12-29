#include "SkyCarrierViewport.h"

#include "ScreenHost.h"
#include "SkyCarrierHudText.h"
#include "SkyCarrierSpawn.h"
#include "SkyCarrierTour.h"

#include <Core/Diagnostics/Log.h>
#include <Engine/Engine.h>
#include <EngineAssets/ComponentAssetLoader.h>
#include <Gameplay/GameInstance.generated.h>
#include <Gameplay/GameInstance.h>
#include <Gameplay/GameInstanceClient.h>
#include <Gameplay/LocalPlayer.generated.h>
#include <Gameplay/LocalPlayer.h>
#include <Platform/Clock.h>
#include <UiWorld/GameViewportUiSubsystem.h>
#include <UiWorld/PlayerScreenUi.h>
#include <World/World.h>

namespace sandbox {

namespace {

inline constexpr LogCategory LogSkyCarrierViewport{"Sandbox.SkyCarrierViewport"};

// 마우스를 이만큼 움직이지 않으면 커서와 톱니를 치운다.
constexpr uint64 IdleNanoseconds = 3'000'000'000ull;

} // namespace

SkyCarrierViewport::SkyCarrierViewport(Allocator& allocator, platform::Window& window) noexcept
    : allocator_(allocator), window_(window), host_(window), viewport_(allocator, host_) {
}

SkyCarrierViewport::~SkyCarrierViewport() noexcept {
    check_.Reset();
    start_.Reset();
    menu_.Reset();
    graphics_.Reset();
    if (screen_ != nullptr) {
        screen_->AttachGameViewport(nullptr);
    }

    (void)viewport_.App().SetAssetResolver(nullptr);
    if (subsystem_ != nullptr) {
        subsystem_->Detach();
    }
}

Result<void> SkyCarrierViewport::Show(Engine& engine, screen::ScreenHost& screen,
                                      ui::UiAssetResolver* resolver) noexcept {
    auto* subsystem = engine.GetSubsystem<GameViewportUiSubsystem>();
    if (subsystem == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (auto created = viewport_.Create(); !created) {
        return created;
    }

    if (auto attached = subsystem->Attach(viewport_); !attached) {
        return attached;
    }

    subsystem_ = subsystem;
    if (auto resolved = viewport_.App().SetAssetResolver(resolver); !resolved) {
        return resolved;
    }

    screen.AttachGameViewport(&viewport_);
    screen_ = &screen;
    return Result<void>::Success();
}

Result<AssetId> SkyCarrierViewport::FindLetters(GameInstanceClient& client) noexcept {
    AssetId letters;
    auto borrowed = client.WithInstance([&letters](GameInstance& game) noexcept {
        World* const world = game.CurrentWorld();
        const auto* assets =
            world != nullptr ? world->GetSubsystem<ComponentAssetLoader>() : nullptr;
        if (assets != nullptr && assets->Manager() != nullptr) {
            letters = sky_carrier::FindAsset(*assets->Manager(), SkyCarrierLettersPath);
        }
    });
    if (!borrowed) {
        return Result<AssetId>::Failure(borrowed.Error());
    }

    return letters.IsNull() ? Result<AssetId>::Failure(ErrorCode::NotFound)
                            : Result<AssetId>::Success(letters);
}

Result<void> SkyCarrierViewport::AddGraphics(Engine& engine, GameInstanceClient& client,
                                             bool remember,
                                             const SkyCarrierGraphicsStart& start) noexcept {
    if (screen_ == nullptr || !viewport_.FullScreenLayer()) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    const auto letters = FindLetters(client);
    if (!letters) {
        return Result<void>::Failure(letters.Error());
    }

    auto graphics = UniquePtr<SkyCarrierGraphics>::TryMake(allocator_, allocator_, engine, client,
                                                           window_, *screen_, start);
    if (!graphics) {
        return Result<void>::Failure(graphics.Error());
    }

    auto menu = UniquePtr<SkyCarrierGraphicsMenu>::TryMake(allocator_, allocator_,
                                                           *graphics.Value(), *screen_);
    if (!menu) {
        return Result<void>::Failure(menu.Error());
    }

    if (auto built = menu.Value()->Build(*viewport_.FullScreenLayer(), letters.Value()); !built) {
        return built;
    }

    client_ = &client;
    graphics_ = Move(graphics.Value());
    menu_ = Move(menu.Value());
    remember_ = remember;
    if (remember) {
        graphics_->Load();
    }

    movedAt_ = platform::MonotonicNanoseconds();
    ApplyInputMode();
    return Result<void>::Success();
}

Result<void> SkyCarrierViewport::AddStart(GameInstanceClient& client) noexcept {
    if (screen_ == nullptr || !viewport_.FullScreenLayer()) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    const auto letters = FindLetters(client);
    if (!letters) {
        return Result<void>::Failure(letters.Error());
    }

    auto start = UniquePtr<SkyCarrierStartScreen>::TryMake(allocator_, allocator_);
    if (!start) {
        return Result<void>::Failure(start.Error());
    }

    if (auto built = start.Value()->Build(*viewport_.FullScreenLayer(), letters.Value()); !built) {
        return built;
    }

    client_ = &client;
    start_ = Move(start.Value());
    ApplyInputMode();
    return Result<void>::Success();
}

Result<void> SkyCarrierViewport::ChooseGraphics(StringView choice) noexcept {
    if (!graphics_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    const auto options = SkyCarrierGraphicsOptions();
    for (usize option = 0; option < options.Size(); ++option) {
        const StringView label(options[option].label);
        const usize split = label.ByteCount();
        if (!choice.StartsWith(label, StringComparison::CaseSensitive) ||
            split >= choice.ByteCount() || choice.Data()[split] != '=') {
            continue;
        }

        const StringView value = choice.SliceBytes(split + 1, choice.ByteCount() - split - 1);
        const auto choices = options[option].choices;
        for (usize index = 0; index < choices.Size(); ++index) {
            if (value == StringView(choices[index].label)) {
                graphics_->Select(option, index);
                return Result<void>::Success();
            }
        }
    }

    Log::Error(LogSkyCarrierViewport, "There is no graphics option {Choice}", choice);
    return Result<void>::Failure(ErrorCode::NotFound);
}

void SkyCarrierViewport::OpenGraphics(SkyCarrierGraphicsTab tab) noexcept {
    if (menu_) {
        menu_->ShowTab(tab);
        menu_->SetOpen(true);
    }
}

Result<void> SkyCarrierViewport::StartGraphicsCheck() noexcept {
    if (!graphics_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    auto check = UniquePtr<SkyCarrierGraphicsCheck>::TryMake(allocator_, *graphics_);
    if (!check) {
        return Result<void>::Failure(check.Error());
    }

    check_ = Move(check.Value());
    return Result<void>::Success();
}

void SkyCarrierViewport::SaveGraphics() const noexcept {
    if (graphics_ && remember_) {
        // 적용하지 않은 초안은 저장하지 않는다.
        graphics_->Discard();
        graphics_->Save();
    }
}

void SkyCarrierViewport::HandleKeys(Span<const input::InputEvent> events) noexcept {
    for (const input::InputEvent& event : events) {
        if (event.type == input::InputEventType::MouseMove) {
            movedAt_ = platform::MonotonicNanoseconds();
        }

        if (event.type != input::InputEventType::KeyDown || event.repeat) {
            continue;
        }

        const bool open = menu_ && menu_->IsOpen();
        if (start_ && !open &&
            (event.key == input::Key::Enter || event.key == input::Key::NumpadEnter ||
             event.key == input::Key::Space)) {
            start_->Press();
        }

        if (!menu_) {
            continue;
        }

        if (event.key == input::Key::F10) {
            menu_->SetOpen(!menu_->IsOpen());
        } else if (event.key == input::Key::Escape) {
            menu_->SetOpen(false);
        }
    }
}

void SkyCarrierViewport::StartTour() noexcept {
    const auto borrowed = client_->WithInstance([](GameInstance& game) noexcept {
        if (World* const world = game.CurrentWorld(); world != nullptr) {
            ReleaseSkyCarrierTour(*world);
        }
    });
    if (!borrowed) {
        Log::Error(LogSkyCarrierViewport, "The tour could not be started: {Error}",
                   ErrorCodeName(borrowed.Error()));
    }

    // 시작한 뒤에는 커서와 톱니를 바로 치운다.
    movedAt_ = 0;
    start_->Hide();
    start_.Reset();
}

void SkyCarrierViewport::UpdateIdle() noexcept {
    const bool idle = !menu_->IsOpen() && !start_ &&
                      platform::MonotonicNanoseconds() - movedAt_ >= IdleNanoseconds;
    if (idle != idle_) {
        idle_ = idle;
        menu_->SetGearShown(!idle);
    }
}

void SkyCarrierViewport::Update() noexcept {
    if (start_ && start_->IsPressed()) {
        StartTour();
    }

    if (menu_) {
        menu_->Update();
        UpdateIdle();
    }

    if (menu_ || start_) {
        ApplyInputMode();
    }

    if (check_) {
        (void)check_->Update();
    }
}

void SkyCarrierViewport::ApplyInputMode() noexcept {
    const bool open = menu_ && menu_->IsOpen();
    if (modeSet_ && modeOpen_ == open && modeIdle_ == idle_) {
        return;
    }

    Result<void> applied = Result<void>::Failure(ErrorCode::NotFound);
    auto borrowed = client_->WithInstance([this, &applied, open](GameInstance& game) noexcept {
        return game.WithLocalPlayer(game.LocalPlayerAt(0), [&](LocalPlayer& local) noexcept {
            if (auto* screens = local.GetSubsystem<PlayerScreenUi>(); screens != nullptr) {
                screens->SetShowMouseCursor(!idle_);
                applied = open ? screens->SetInputMode(InputModeUiOnly{})
                               : screens->SetInputMode(InputModeGameAndUi{});
            }
        });
    });
    const ErrorCode error = !borrowed  ? borrowed.Error()
                            : !applied ? applied.Error()
                                       : ErrorCode::None;
    // 실패해도 다시 묻지 않는다: 프레임마다 같은 로그가 쌓인다.
    modeSet_ = true;
    modeOpen_ = open;
    modeIdle_ = idle_;
    if (error != ErrorCode::None) {
        Log::Error(LogSkyCarrierViewport,
                   "The input mode of the demo screens could not be set: {Error}",
                   ErrorCodeName(error));
    }
}

} // namespace sandbox
