#include "SkyCarrierViewport.h"

#include "ScreenHost.h"

#include <Engine/Engine.h>
#include <UiWorld/GameViewportUiSubsystem.h>

namespace sandbox {

SkyCarrierViewport::SkyCarrierViewport(Allocator& allocator, platform::Window& window) noexcept
    : host_(window), viewport_(allocator, host_) {
}

SkyCarrierViewport::~SkyCarrierViewport() noexcept {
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

} // namespace sandbox
