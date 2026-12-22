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
    if (!provider_ || editingWorld == nullptr) {
        return;
    }

    auto* registry = editingWorld->GetSubsystem<LevelLightingRegistry>();
    if (registry == nullptr) {
        return;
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
    return provider_ && provider_->PendingCount() > 0;
}

} // namespace rocks::editor
