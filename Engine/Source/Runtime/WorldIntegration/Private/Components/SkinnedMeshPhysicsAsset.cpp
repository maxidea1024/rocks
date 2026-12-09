#include <Core/Diagnostics/Log.h>
#include <EngineAssets/ComponentAssetLoader.h>
#include <Meta/GeneratedType.h>
#include <Platform/Atomics.h>
#include <PhysicsAssets/PhysicsAsset/PhysicsAsset.generated.h>
#include <World/ComponentValueChecks.h>
#include <WorldIntegration/Components/SkinnedMeshComponent.generated.h>
#include <WorldIntegration/Components/SkinnedMeshComponent.h>
#include <WorldIntegration/Physics/PhysicsAssetShared.h>

// physics asset override 로드와 GetPhysicsAsset이다(Docs/Design/PhysicsModule 9.3·9.5절 PH9d1 —
// UE USkinnedMeshComponent::PhysicsAssetOverride·SetPhysicsAsset·GetPhysicsAsset).
namespace rocks {

namespace {

constexpr LogCategory LogPhysicsAssetLoad{"WorldIntegration.PhysicsAssetLoad"};

// 로드 통지에서 공유 사본을 읽는다(에셋 범위 안 — 엔진 런타임 33.4절). 오류: 열기·읽기 오류
// (ReadPhysicsAssetShared — 다른 클래스면 TypeMismatch), 할당 실패. 공유 값 넣기 실패는 Warning 뒤
// 읽은 사본을 돌려준다.
Result<SharedPtr<const PhysicsAssetShared>>
ReadSharedPhysicsAsset(const ComponentAssetReady& ready) noexcept {
    using ReadResult = Result<SharedPtr<const PhysicsAssetShared>>;
    auto made = SharedPtr<PhysicsAssetShared>::TryMake(*ready.allocator, *ready.allocator);
    if (!made) {
        return ReadResult::Failure(made.Error());
    }

    ErrorCode error = ErrorCode::None;
    auto opened = ready.manager->With(*ready.lease, [&](ObjectHandle object) noexcept {
        ObjectRegistry& registry = ready.manager->Registry();
        if (auto read =
                ReadPhysicsAssetShared(registry, registry.OwnerAccess(), object, *made.Value());
            !read) {
            error = read.Error();
        }
    });
    if (!opened) {
        error = opened.Error();
    }

    if (error != ErrorCode::None) {
        return ReadResult::Failure(error);
    }

    if (auto added = ready.loader->AddShared(ready, made.Value()); !added) {
        Log::Warning(LogPhysicsAssetLoad, "Physics asset {Asset} load copy is not shared: {Error}",
                     ready.asset, ErrorCodeName(added.Error()));
    }

    return ReadResult::Success(SharedPtr<const PhysicsAssetShared>(Move(made.Value())));
}

} // namespace

Result<void> SkinnedMeshComponent::SetPhysicsAsset(const SoftObjectRef<PhysicsAsset>& asset,
                                                   bool forceReInit) noexcept {
    if (auto valid = asset.Validate(); !valid) {
        return valid;
    }

    if (physicsAssetOverride_ == asset && !forceReInit) {
        return Result<void>::Success();
    }

    if (!(physicsAssetOverride_ == asset)) {
        if (auto assigned = physicsAssetOverride_.TryAssign(asset); !assigned) {
            return assigned;
        }

        // 옛 요청을 놓고 사본을 지운 뒤 새 에셋을 요청한다(등록된 동안만 — 메시와 같다).
        ReleasePhysicsAssetLoad();
        loadedPhysicsAsset_.Reset();
        if (IsRegistered()) {
            RequestPhysicsAssetLoad();
        }
    }

    // UE SetPhysicsAsset: 물리 상태를 다시 만든다(override 로드를 기다리는 동안은 원하지 않는다 —
    // 값이 오면 ApplyLoadedPhysicsAsset이 다시 만든다).
    RecreatePhysicsForAsset();
    return Result<void>::Success();
}

const PhysicsAssetShared* SkinnedMeshComponent::GetPhysicsAsset() const noexcept {
    if (!physicsAssetOverride_.IsNull()) {
        // override가 있으면 그 사본뿐이다(로드 전·실패면 없음 — 메시 값으로 대신하지 않는다).
        return loadedPhysicsAsset_.Get();
    }

    return loaded_ ? loaded_->physicsAsset.Get() : nullptr;
}

Result<void>
SkinnedMeshComponent::ApplyLoadedPhysicsAsset(AssetId requested,
                                              SharedPtr<const PhysicsAssetShared> shared) noexcept {
    // 늦게 끝난 옛 요청이 새 override에 옛 사본을 붙이지 않게 지금 참조와 대조한다(메시와 같다).
    if (!shared || requested.IsNull() || physicsAssetOverride_.asset != requested ||
        physicsAssetOverride_.objectPath.ByteCount() != 0) {
        return component_checks::Invalid();
    }

    loadedPhysicsAsset_ = Move(shared);
    RecreatePhysicsForAsset();
    return Result<void>::Success();
}

bool SkinnedMeshComponent::IsPhysicsAssetLoadPending() const noexcept {
    if (!HasWorld() || !IsRegistered()) {
        return false;
    }

    const auto* loader = GetWorld().GetSubsystem<ComponentAssetLoader>();
    return loader != nullptr && loader->IsPending(Handle(), ComponentPhysicsAssetSlot);
}

void SkinnedMeshComponent::RequestPhysicsAssetLoad() noexcept {
    if (physicsAssetOverride_.IsNull()) {
        return;
    }

    auto* loader = GetWorld().GetSubsystem<ComponentAssetLoader>();
    if (loader == nullptr || loader->Manager() == nullptr) {
        // 호스트 구성 문제라 프로세스에서 처음 한 번만 남긴다(33.4절).
        static uint32 reported = 0;
        if (platform::AtomicExchange(&reported, 1u) == 0) {
            Log::Warning(LogPhysicsAssetLoad,
                         "Physics asset {Asset} is not loaded: the world has no "
                         "ComponentAssetLoader bound to an AssetManager",
                         physicsAssetOverride_.asset);
        }

        return;
    }

    if (physicsAssetOverride_.objectPath.ByteCount() != 0) {
        Log::Warning(LogPhysicsAssetLoad,
                     "Physics asset {Asset} is not loaded: sub-object paths are not supported",
                     physicsAssetOverride_.asset);
        return;
    }

    auto requested =
        loader->Request(Handle(), ComponentPhysicsAssetSlot, physicsAssetOverride_.asset,
                        GeneratedType<PhysicsAsset>::Id(), &OnPhysicsAssetReady);
    if (!requested) {
        Log::Warning(LogPhysicsAssetLoad, "Physics asset {Asset} could not be requested: {Error}",
                     physicsAssetOverride_.asset, ErrorCodeName(requested.Error()));
    }
}

void SkinnedMeshComponent::ReleasePhysicsAssetLoad() noexcept {
    // OnUnregister에서는 World가 이미 등록 표지를 내렸으므로 World 연결로 판단한다.
    if (!HasWorld()) {
        return;
    }

    if (auto* loader = GetWorld().GetSubsystem<ComponentAssetLoader>()) {
        loader->Release(Handle(), ComponentPhysicsAssetSlot);
    }
}

void SkinnedMeshComponent::RecreatePhysicsForAsset() noexcept {
    if (!IsRegistered()) {
        return;
    }

    if (auto recreated = RecreateSystemStateNow(SystemStateKind::Physics); !recreated) {
        Log::Warning(LogPhysicsAssetLoad,
                     "Skinned mesh component #{Slot} physics state was not recreated: {Error}",
                     Handle().slot, ErrorCodeName(recreated.Error()));
    }
}

void SkinnedMeshComponent::OnPhysicsAssetReady(const ComponentAssetReady& ready) noexcept {
    // 1) 같은 에셋 객체의 공유 사본을 찾고, 없으면 에셋 범위에서 읽어 넣는다(9.3절).
    ErrorCode error = ready.error;
    SharedPtr<const PhysicsAssetShared> shared;
    if (error == ErrorCode::None) {
        shared = ready.loader->FindShared<PhysicsAssetShared>(ready);
        if (!shared) {
            auto read = ReadSharedPhysicsAsset(ready);
            if (read) {
                shared = Move(read.Value());
            } else {
                error = read.Error();
            }
        }
    }

    // 2) 범위를 나와 World 범위에서 넣는다. 컴포넌트가 이미 사라졌으면 With가 실패한다(무동작).
    (void)ready.world->With<SkinnedMeshComponent>(
        ready.component, [&](SkinnedMeshComponent& component) noexcept {
            if (error != ErrorCode::None) {
                // 실패는 준비로 친다(사본 없이 시작 — 물리 상태가 없다).
                Log::Warning(LogPhysicsAssetLoad, "Physics asset {Asset} failed to load: {Error}",
                             ready.asset, ErrorCodeName(error));
                return;
            }

            if (auto applied = component.ApplyLoadedPhysicsAsset(ready.asset, shared); !applied) {
                // loader serial이 늦은 통지를 이미 거르므로 계약 위반이다.
                Log::Error(LogPhysicsAssetLoad,
                           "Physics asset {Asset} load copy was rejected: {Error}", ready.asset,
                           ErrorCodeName(applied.Error()));
            }
        });
}

} // namespace rocks
