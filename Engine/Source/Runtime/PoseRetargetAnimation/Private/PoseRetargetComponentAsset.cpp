#include "PoseRetargetAnimationLog.h"
#include "PoseRetargetDebugSubsystem.h"
#include "RetargetVariantsShared.h"

#include <AssetRuntime/AssetManager.h>
#include <Core/Move.h>
#include <EngineAssets/ComponentAssetLoader.h>
#include <EngineAssets/ComponentAssetSlots.h>
#include <Meta/GeneratedType.h>
#include <Object/ObjectRegistry.h>
#include <Platform/Atomics.h>
#include <PoseRetarget/PoseRetarget.generated.h>
#include <PoseRetargetAnimation/PoseRetargetComponent.generated.h>
#include <PoseRetargetAnimation/PoseRetargetComponent.h>
#include <World/World.h>

// 노드의 것 대신 쓸 에셋을 읽고 프로필을 켠다(Docs/Design/PoseRetarget 5.3절).
namespace rocks {

namespace {

bool HasSameNames(Span<const Name> left, Span<const Name> right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize index = 0; index < left.Size(); ++index) {
        if (left[index] != right[index]) {
            return false;
        }
    }

    return true;
}

// lease의 에셋을 열고 profiles를 켠 사본을 찾는다. nullptr이면 isActiveByDefault인 것이다.
Result<SharedPtr<const RetargetTemplate>> FindVariant(AssetManager& manager,
                                                      const AssetLease& lease,
                                                      const detail::RetargetVariantsShared& shared,
                                                      const Span<const Name>* profiles) noexcept {
    using Found = Result<SharedPtr<const RetargetTemplate>>;
    Found found = Found::Failure(ErrorCode::NotReady);
    const auto opened = manager.With(lease, [&](ObjectHandle) noexcept {
        const ObjectAccessContext access = manager.Registry().OwnerAccess();
        found = profiles != nullptr ? shared.variants.Find(access, *profiles)
                                    : shared.variants.Find(access);
    });
    return opened ? Move(found) : Found::Failure(opened.Error());
}

} // namespace

// --- 에셋 ---

Result<void>
PoseRetargetComponent::SetRetarget(const SoftObjectRef<PoseRetarget>& retarget) noexcept {
    // 다시 읽는 일은 미루지 않고 여기서 한다.
    HoldEditEffect(EditEffect::Rebuild);
    auto assigned = AssignRetarget(retarget);
    ReleaseEditEffect(EditEffect::Rebuild);
    if (!assigned) {
        if (!(retarget_ == retarget)) {
            return assigned;
        }

        WarnFieldNotify(assigned.Error());
    }

    ReloadRetarget();
    return Result<void>::Success();
}

void PoseRetargetComponent::OnRetargetAssigned() noexcept {
    DeferEditEffect(EditEffect::Rebuild);
}

void PoseRetargetComponent::ApplyEditEffects(uint16 effects) noexcept {
    Component::ApplyEditEffects(effects);
    if ((effects & EditEffectBit(EditEffect::Rebuild)) != 0) {
        ReloadRetarget();
    }
}

bool PoseRetargetComponent::IsRetargetLoadPending() const noexcept {
    if (!HasWorld() || held_.IsNull()) {
        return false;
    }

    const auto* const loader = GetWorld().GetSubsystem<ComponentAssetLoader>();
    return loader != nullptr && loader->IsPending(Handle(), ComponentPoseRetargetAssetSlot);
}

void PoseRetargetComponent::ReloadRetarget() noexcept {
    if (profilesFor_ != retarget_.asset) {
        profiles_.Clear();
        choosesProfiles_ = false;
        profilesFor_ = retarget_.asset;
    }

    const bool isPart = retarget_.objectPath.ByteCount() != 0;
    if (!isActive_ || (held_ == retarget_.asset && !isPart)) {
        return;
    }

    ReleaseRetarget();
    if (isPart) {
        Log::Warning(LogPoseRetargetAnimation,
                     "Pose retarget {Asset} is not loaded: sub-object paths are not supported",
                     retarget_.asset);
    }

    if (isPart || retarget_.IsNull()) {
        input_.retarget = {};
        input_.retargetAsset = {};
        return;
    }

    RequestRetarget();
}

void PoseRetargetComponent::RequestRetarget() noexcept {
    auto* const loader = GetWorld().GetSubsystem<ComponentAssetLoader>();
    if (loader == nullptr || loader->Manager() == nullptr) {
        // 호스트 구성 문제라 프로세스에서 처음 한 번만 남긴다(EngineRuntime 33.4절).
        static uint32 reported = 0;
        if (platform::AtomicExchange(&reported, 1u) == 0) {
            Log::Warning(LogPoseRetargetAnimation,
                         "Pose retarget {Asset} is not loaded: the world has no "
                         "ComponentAssetLoader bound to an AssetManager",
                         retarget_.asset);
        }

        ApplyLoadedRetarget(AssetId{}, {});
        return;
    }

    held_ = retarget_.asset;
    ComponentAssetReady ready;
    const auto resident = loader->AcquireResident(Handle(), ComponentPoseRetargetAssetSlot, held_,
                                                  &OnRetargetReady, ready);
    ErrorCode error = resident ? ErrorCode::None : resident.Error();
    if (resident && resident.Value()) {
        const Span<const Name> profiles = profiles_.View();
        auto loaded = ReadRetarget(ready, choosesProfiles_ ? &profiles : nullptr);
        if (loaded) {
            ApplyLoadedRetarget(held_, Move(loaded.Value()));
            return;
        }

        error = loaded.Error();
    } else if (resident) {
        const auto requested = loader->Request(Handle(), ComponentPoseRetargetAssetSlot, held_,
                                               GeneratedType<PoseRetarget>::Id(), &OnRetargetReady);
        error = requested ? ErrorCode::None : requested.Error();
    }

    if (error != ErrorCode::None) {
        Log::Warning(LogPoseRetargetAnimation, "Pose retarget {Asset} failed to load: {Error}",
                     held_, ErrorCodeName(error));
        ApplyLoadedRetarget(held_, {});
    }
}

void PoseRetargetComponent::ReleaseRetarget() noexcept {
    held_ = AssetId{};
    variants_ = {};
    // OnUnregister에서는 World가 이미 등록 표지를 내렸으므로 World 연결로 판단한다.
    if (!HasWorld()) {
        return;
    }

    if (auto* const loader = GetWorld().GetSubsystem<ComponentAssetLoader>()) {
        loader->Release(Handle(), ComponentPoseRetargetAssetSlot);
    }
}

Result<PoseRetargetComponent::Loaded>
PoseRetargetComponent::ReadRetarget(const ComponentAssetReady& ready,
                                    const Span<const Name>* profiles) noexcept {
    using Read = Result<Loaded>;
    Loaded loaded;
    loaded.asset = ready.object;
    loaded.variants = ready.loader->FindShared<detail::RetargetVariantsShared>(ready);
    if (!loaded.variants) {
        auto made = SharedPtr<detail::RetargetVariantsShared>::TryMake(
            *ready.allocator, ready.manager->Registry(), ready.object, *ready.allocator);
        if (!made) {
            return Read::Failure(made.Error());
        }

        loaded.variants = made.Value();
        if (auto added = ready.loader->AddShared(ready, Move(made.Value())); !added) {
            Log::Warning(LogPoseRetargetAnimation, "Pose retarget {Asset} is not shared: {Error}",
                         ready.asset, ErrorCodeName(added.Error()));
        }
    }

    auto found = FindVariant(*ready.manager, *ready.lease, *loaded.variants, profiles);
    if (!found) {
        return Read::Failure(found.Error());
    }

    loaded.made = Move(found.Value());
    return Read::Success(Move(loaded));
}

void PoseRetargetComponent::OnRetargetReady(const ComponentAssetReady& ready) noexcept {
    // World를 빌린 동안에는 에셋을 열지 않으므로 켤 프로필을 먼저 꺼낸다.
    Array<Name> profiles(*ready.allocator);
    bool isWanted = false;
    bool chooses = false;
    ErrorCode error = ready.error;
    (void)ready.world->With<PoseRetargetComponent>(
        ready.component, [&](const PoseRetargetComponent& component) noexcept {
            isWanted = component.held_ == ready.asset;
            chooses = component.choosesProfiles_;
            const auto copied = profiles.TryAppend(component.profiles_.View());
            if (!copied && error == ErrorCode::None) {
                error = copied.Error();
            }
        });
    if (!isWanted) {
        return;
    }

    Loaded loaded;
    if (error == ErrorCode::None) {
        const Span<const Name> names = profiles.View();
        auto read = ReadRetarget(ready, chooses ? &names : nullptr);
        if (read) {
            loaded = Move(read.Value());
        } else {
            error = read.Error();
        }
    }

    if (error != ErrorCode::None && ready.refreshed) {
        // 새 판을 읽지 못했다. 옛 사본을 그대로 쓴다.
        ready.loader->KeepCurrentVersion(ready, error);
        return;
    }

    if (error != ErrorCode::None) {
        Log::Warning(LogPoseRetargetAnimation, "Pose retarget {Asset} failed to load: {Error}",
                     ready.asset, ErrorCodeName(error));
    }

    (void)ready.world->With<PoseRetargetComponent>(
        ready.component, [&](PoseRetargetComponent& component) noexcept {
            component.ApplyLoadedRetarget(ready.asset, Move(loaded));
        });
}

void PoseRetargetComponent::ApplyLoadedRetarget(const AssetId& asset, Loaded loaded) noexcept {
    if (held_ != asset) {
        return;
    }

    variants_ = Move(loaded.variants);
    input_.retarget = Move(loaded.made);
    input_.retargetAsset = loaded.asset;
}

// --- 프로필 ---

Result<void> PoseRetargetComponent::SetProfiles(Span<const Name> profiles) noexcept {
    return ChangeProfiles(&profiles);
}

Result<void> PoseRetargetComponent::ResetProfiles() noexcept {
    return ChangeProfiles(nullptr);
}

Result<void> PoseRetargetComponent::ChangeProfiles(const Span<const Name>* profiles) noexcept {
    if (retarget_.IsNull()) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    const bool chooses = profiles != nullptr;
    if (chooses == choosesProfiles_ && profilesFor_ == retarget_.asset &&
        (!chooses || HasSameNames(*profiles, profiles_.View()))) {
        return Result<void>::Success();
    }

    Array<Name> names(profiles_.GetAllocator());
    if (chooses) {
        if (auto copied = names.TryAppend(*profiles); !copied) {
            return copied;
        }
    }

    if (variants_) {
        const auto* const loader = GetWorld().GetSubsystem<ComponentAssetLoader>();
        const AssetLease* const lease =
            loader != nullptr ? loader->FindLease(Handle(), ComponentPoseRetargetAssetSlot)
                              : nullptr;
        if (lease == nullptr) {
            return Result<void>::Failure(ErrorCode::NotReady);
        }

        auto found = FindVariant(*loader->Manager(), *lease, *variants_, profiles);
        if (!found) {
            return Result<void>::Failure(found.Error());
        }

        input_.retarget = Move(found.Value());
    }

    profiles_ = Move(names);
    choosesProfiles_ = chooses;
    profilesFor_ = retarget_.asset;
    return Result<void>::Success();
}

// --- 등록 ---

Result<void> PoseRetargetComponent::OnRegister() noexcept {
    if (auto registered = Component::OnRegister(); !registered) {
        return registered;
    }

    isActive_ = true;
    if (auto* const debug = GetWorld().GetSubsystem<PoseRetargetDebugSubsystem>()) {
        debug->Add(Handle());
    }

    ReloadRetarget();
    return Result<void>::Success();
}

void PoseRetargetComponent::OnUnregister() noexcept {
    isActive_ = false;
    if (auto* const debug = GetWorld().GetSubsystem<PoseRetargetDebugSubsystem>()) {
        debug->Remove(Handle());
    }

    ReleaseRetarget();
    // 붙든 메시와 사본을 놓는다.
    input_ = {};
    Component::OnUnregister();
}

} // namespace rocks
