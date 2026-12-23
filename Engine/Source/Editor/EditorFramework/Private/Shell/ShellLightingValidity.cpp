#include "ShellLightingValidity.h"

#include <Core/Diagnostics/Log.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorFramework/EditorFrameworkLog.h>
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

void ShellLightingValidity::UpdateWorld(World* editingWorld) noexcept {
    isLoading_ = false;
    if (!provider_ || editingWorld == nullptr) {
        drainingUpdates_ = 0;
        return;
    }

    auto* registry = editingWorld->GetSubsystem<LevelLightingRegistry>();
    if (registry == nullptr) {
        drainingUpdates_ = 0;
        return;
    }

    const LevelLightingRegistryStats stats = registry->Stats();
    // 묶이지 않은 등록부의 자료는 프레임이 돌아도 오지 않는다.
    isLoading_ = registry->Manager() != nullptr && stats.pending > stats.draining;
    if (stats.draining == 0) {
        drainingUpdates_ = 0;
    } else if (drainingUpdates_ <= MaxDrainingUpdates) {
        ++drainingUpdates_;
    }

    // 실패한 등록부는 다음 프레임에 다시 본다.
    auto updated = registry->UpdateValidity();
    if (!updated && !failing_) {
        Log::Warning(LogEditorFramework,
                     "The baked lighting validity could not be updated: {Error}",
                     ErrorCodeName(updated.Error()));
    }

    failing_ = !updated;
}

bool ShellLightingValidity::HasPendingWork() const noexcept {
    const bool isDraining = drainingUpdates_ > 0 && drainingUpdates_ <= MaxDrainingUpdates;
    return provider_ && (provider_->PendingCount() > 0 || isLoading_ || isDraining);
}

} // namespace rocks::editor
