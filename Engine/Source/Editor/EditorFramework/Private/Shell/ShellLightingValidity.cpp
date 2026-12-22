#include "ShellLightingValidity.h"
#include "ShellTryout.h"

#include <Core/Diagnostics/Log.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorBackend/Tryout/TryoutSession.h>
#include <EditorFramework/EditorFrameworkLog.h>
#include <Engine/Engine.h>
#include <Ignis/IgnisValidityProvider.h>
#include <StaticLightingWorld/LevelLightingRegistry.h>
#include <StaticLightingWorld/LightingValidityProvider.h>
#include <World/World.h>

namespace rocks::editor {

ShellLightingValidity::ShellLightingValidity(Allocator& allocator) noexcept
    : allocator_(allocator) {
}

ShellLightingValidity::~ShellLightingValidity() {
    if (provider_) {
        (void)SetLightingValidityProvider(previous_);
    }
}

void ShellLightingValidity::Start(EditorAssetSession& session) noexcept {
    if (provider_ || !session.IsOpen()) {
        return;
    }

    auto made = UniquePtr<IgnisValidityProvider>::TryMake(allocator_, session.Packages());
    if (!made) {
        Log::Error(LogEditorFramework,
                   "The baked lighting validity check could not start ({Error}); outdated baked "
                   "lighting is shown as valid",
                   ErrorCodeName(made.Error()));
        return;
    }

    provider_ = Move(made.Value());
    previous_ = SetLightingValidityProvider(provider_.Get());
}

void ShellLightingValidity::Tick() noexcept {
    if (provider_) {
        provider_->Update();
    }
}

void ShellLightingValidity::UpdateWorlds(World* editingWorld, const ShellTryout& tryout) noexcept {
    if (!provider_) {
        return;
    }

    ErrorCode error = ErrorCode::None;
    const auto update = [&error](World* world) noexcept {
        if (world == nullptr) {
            return;
        }

        if (auto updated = UpdateWorld(*world); !updated) {
            error = updated.Error();
        }
    };

    update(editingWorld);
    const TryoutSession* session = tryout.IsTicking() ? nullptr : tryout.Session();
    const Engine* engine = session != nullptr ? session->GetEngine() : nullptr;
    if (engine != nullptr) {
        for (usize index = 0; index < engine->WorldCount(); ++index) {
            update(engine->WorldAt(index));
        }
    }

    // 실패한 등록부는 다음 프레임에 다시 본다.
    const bool failed = error != ErrorCode::None;
    if (failed && !failing_) {
        Log::Warning(LogEditorFramework,
                     "The baked lighting validity could not be updated: {Error}",
                     ErrorCodeName(error));
    }

    failing_ = failed;
}

bool ShellLightingValidity::HasPendingWork() const noexcept {
    return provider_ && provider_->PendingCount() > 0;
}

Result<void> ShellLightingValidity::UpdateWorld(World& world) noexcept {
    auto* registry = world.GetSubsystem<LevelLightingRegistry>();
    return registry != nullptr ? registry->UpdateValidity() : Result<void>::Success();
}

} // namespace rocks::editor
