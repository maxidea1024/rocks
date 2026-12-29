#include "ShellLightingValidity.h"

#include <Core/Diagnostics/Log.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorFramework/EditorFrameworkLog.h>
#include <EditorFramework/Shell/ShellHostProfile.h>
#include <Ignis/IgnisValidityProvider.h>
#include <StaticLightingWorld/LevelLightingRegistry.h>
#include <StaticLightingWorld/LightingValidityProvider.h>
#include <TargetProfiles/TargetProfile.h>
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

void ShellLightingValidity::Start(EditorAssetSession& session,
                                  ShellHostProfile* hostProfile) noexcept {
    if (provider_ || !session.IsOpen()) {
        return;
    }

    IgnisValidityProvider::HostProfile read;
    if (hostProfile != nullptr) {
        hostProfile_ = hostProfile;
        read = IgnisValidityProvider::HostProfile::CreateRaw(this,
                                                             &ShellLightingValidity::HostProfile);
    }

    auto made =
        UniquePtr<IgnisValidityProvider>::TryMake(allocator_, session.Packages(), Move(read));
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

Result<const TargetProfile*> ShellLightingValidity::HostProfile() noexcept {
    if (profile_) {
        return Result<const TargetProfile*>::Success(profile_.Get());
    }

    if (hostProfile_ == nullptr) {
        return Result<const TargetProfile*>::Failure(ErrorCode::NotReady);
    }

    const bool reads =
        profileError_ == ErrorCode::None ||
        (IgnisValidityProvider::IsPassingFailure(profileError_) && ticks_ >= profileRetryAt_);
    if (!reads) {
        return Result<const TargetProfile*>::Failure(profileError_);
    }

    ++profileReads_;
    if (auto read = ReadProfile(); !read) {
        const bool passing = IgnisValidityProvider::IsPassingFailure(read.Error());
        // 끝없이 다시 읽으면 셸이 유휴로 가지 못하고 로그가 쌓인다.
        profileError_ =
            passing && profileReads_ >= MaxProfileReads ? ErrorCode::NotReady : read.Error();
        profileRetryAt_ = ticks_ + ProfileRetryTicks;
        return Result<const TargetProfile*>::Failure(profileError_);
    }

    profileError_ = ErrorCode::None;
    return Result<const TargetProfile*>::Success(profile_.Get());
}

Result<void> ShellLightingValidity::ReadProfile() noexcept {
    auto made = UniquePtr<TargetProfile>::TryMake(allocator_, allocator_);
    if (!made) {
        Log::Error(
            LogEditorFramework,
            "The host target profile could not be kept for the baked lighting validity check "
            "({Error})",
            ErrorCodeName(made.Error()));
        return Result<void>::Failure(made.Error());
    }

    if (auto read = hostProfile_->ReadProfile(*made.Value()); !read) {
        return read;
    }

    profile_ = Move(made.Value());
    return Result<void>::Success();
}

void ShellLightingValidity::Tick() noexcept {
    ++ticks_;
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
