#include "../AiLog.h"

#include <Ai/BehaviorTree/BehaviorTree.generated.h>
#include <Ai/BehaviorTree/BehaviorTree.h>
#include <Ai/BehaviorTree/BehaviorTreeComponent.generated.h>
#include <Ai/BehaviorTree/BehaviorTreeComponent.h>
#include <AssetRuntime/AssetManager.h>
#include <Core/Move.h>
#include <EngineAssets/ComponentAssetLoader.h>
#include <EngineAssets/ComponentAssetSlots.h>
#include <EngineAudio/AudioEngineSubsystem.h>
#include <Meta/GeneratedType.h>
#include <Object/ObjectRegistry.h>
#include <Platform/Atomics.h>
#include <World/World.h>

// behavior tree 실행기의 기본 트리 에셋과 StartLogic이다(UE UBehaviorTreeComponent::
// DefaultBehaviorTreeAsset·StartLogic, UBehaviorTreeManager::LoadTree 캐시 — Docs/Design/AiRuntime
// 6.6절).
namespace rocks {

namespace {

// 기본 트리의 공유 template 묶음이다(EngineRuntime 33.5절 ERD81 — 같은 에셋 객체의 통지들이
// 나눈다, UE BehaviorTreeManager 캐시).
struct BehaviorTreeTemplateSetShared final : ComponentAssetShared {
    SharedPtr<const BehaviorTreeTemplateSet> templates;
};

// 통지의 에셋으로 공유 묶음을 찾거나 만든다(에셋 범위 — 33.4절). 오류: 묶음 만들기의 오류(원인
// 로그는 BuildBehaviorTreeTemplates가 남긴다), 에셋 열기 오류.
Result<SharedPtr<const BehaviorTreeTemplateSet>>
ReadSharedBehaviorTreeTemplates(const ComponentAssetReady& ready) noexcept {
    using Output = Result<SharedPtr<const BehaviorTreeTemplateSet>>;
    if (SharedPtr<const BehaviorTreeTemplateSetShared> found =
            ready.loader->FindShared<BehaviorTreeTemplateSetShared>(ready)) {
        return Output::Success(found->templates);
    }

    // 트리가 Hard로 가리키는 사운드의 데이터를 template이 재생 스냅숏을 만들기 전에 올린다
    // (Docs/Design/AudioSystem 3.60.4절). 실패해도 트리는 만든다 — 원인은 Subsystem이 남기고 그
    // 재생 노드만 실패한다.
    if (auto* audio = GetEngineSubsystem<AudioEngineSubsystem>(*ready.world)) {
        (void)audio->PrepareAudioData(*ready.manager, *ready.lease);
    }

    ErrorCode failure = ErrorCode::None;
    SharedPtr<const BehaviorTreeTemplateSet> templates;
    auto opened = ready.manager->With(*ready.lease, [&](ObjectHandle object) noexcept {
        ObjectRegistry& registry = ready.manager->Registry();
        auto built =
            BuildBehaviorTreeTemplates(registry, registry.OwnerAccess(), object, *ready.allocator);
        if (built) {
            templates = Move(built.Value());
        } else {
            failure = built.Error();
        }
    });
    if (!opened) {
        failure = opened.Error();
    }

    if (failure != ErrorCode::None) {
        return Output::Failure(failure);
    }

    auto shared = SharedPtr<BehaviorTreeTemplateSetShared>::TryMake(*ready.allocator);
    if (shared) {
        shared.Value()->templates = templates;
        if (auto added = ready.loader->AddShared(ready, Move(shared.Value())); !added) {
            Log::Warning(LogBehaviorTree, "Behavior tree {Asset} templates are not shared: {Error}",
                         ready.asset, ErrorCodeName(added.Error()));
        }
    } else {
        Log::Warning(LogBehaviorTree, "Behavior tree {Asset} templates are not shared: {Error}",
                     ready.asset, ErrorCodeName(shared.Error()));
    }

    return Output::Success(Move(templates));
}

} // namespace

Result<void> BehaviorTreeComponent::SetDefaultBehaviorTreeAsset(
    const SoftObjectRef<BehaviorTree>& asset) noexcept {
    return defaultBehaviorTreeAsset_.TryAssign(asset);
}

bool BehaviorTreeComponent::IsDefaultTreeLoadPending() const noexcept {
    if (!HasWorld() || !IsRegistered()) {
        return false;
    }

    const auto* loader = GetWorld().GetSubsystem<ComponentAssetLoader>();
    return loader != nullptr && loader->IsPending(Handle(), ComponentBehaviorTreeAssetSlot);
}

bool BehaviorTreeComponent::IsReadyToStart() const noexcept {
    return !IsDefaultTreeLoadPending();
}

void BehaviorTreeComponent::RequestDefaultTree() noexcept {
    auto* loader = GetWorld().GetSubsystem<ComponentAssetLoader>();
    if (loader == nullptr || loader->Manager() == nullptr) {
        // 호스트 구성 문제라 프로세스에서 처음 한 번만 남긴다(EngineRuntime 33.4절).
        static uint32 reported = 0;
        if (platform::AtomicExchange(&reported, 1u) == 0) {
            Log::Warning(
                LogBehaviorTree,
                "Behavior tree {Asset} is not loaded: the world has no ComponentAssetLoader "
                "bound to an AssetManager",
                defaultBehaviorTreeAsset_.asset);
        }

        return;
    }

    if (defaultBehaviorTreeAsset_.objectPath.ByteCount() != 0) {
        Log::Warning(LogBehaviorTree,
                     "Behavior tree {Asset} is not loaded: sub-object paths are not supported",
                     defaultBehaviorTreeAsset_.asset);
        return;
    }

    auto requested =
        loader->Request(Handle(), ComponentBehaviorTreeAssetSlot, defaultBehaviorTreeAsset_.asset,
                        GeneratedType<BehaviorTree>::Id(), &OnDefaultTreeReady);
    if (!requested) {
        Log::Warning(LogBehaviorTree, "Behavior tree {Asset} could not be requested: {Error}",
                     defaultBehaviorTreeAsset_.asset, ErrorCodeName(requested.Error()));
    }
}

void BehaviorTreeComponent::ReleaseDefaultTree() noexcept {
    // OnUnregister에서는 World가 이미 등록 표지를 내렸으므로 World 연결로 판단한다.
    if (!HasWorld()) {
        return;
    }

    if (auto* loader = GetWorld().GetSubsystem<ComponentAssetLoader>()) {
        loader->Release(Handle(), ComponentBehaviorTreeAssetSlot);
    }
}

void BehaviorTreeComponent::OnDefaultTreeReady(const ComponentAssetReady& ready) noexcept {
    // 1) 에셋 범위에서 공유 묶음을 찾거나 만든다(33.4·33.5절).
    ErrorCode error = ready.error;
    SharedPtr<const BehaviorTreeTemplateSet> templates;
    if (error == ErrorCode::None) {
        auto read = ReadSharedBehaviorTreeTemplates(ready);
        if (read) {
            templates = Move(read.Value());
        } else {
            error = read.Error();
        }
    }

    if (error != ErrorCode::None && ready.refreshed) {
        // 새 판을 읽지 못했다. 옛 트리를 그대로 쓴다.
        ready.loader->KeepCurrentVersion(ready, error);
        return;
    }

    // 2) 범위를 나와 World 범위에서 넣는다. component가 이미 사라졌으면 With가 실패한다(무동작).
    (void)ready.world->With<BehaviorTreeComponent>(
        ready.component, [&](BehaviorTreeComponent& component) noexcept {
            if (error != ErrorCode::None) {
                // 기본 묶음 없이 둔다(UE의 null 기본 에셋 — 33.4절 실패는 준비로 친다).
                Log::Warning(LogBehaviorTree, "Behavior tree {Asset} failed to load: {Error}",
                             ready.asset, ErrorCodeName(error));
                component.ApplyLoadedDefaultTree(ready.asset,
                                                 SharedPtr<const BehaviorTreeTemplateSet>());
                return;
            }

            component.ApplyLoadedDefaultTree(ready.asset, Move(templates));
        });
}

void BehaviorTreeComponent::ApplyLoadedDefaultTree(
    const AssetId& requested, SharedPtr<const BehaviorTreeTemplateSet> templates) noexcept {
    // 늦게 끝난 옛 요청이 바뀐 기본 에셋 자리에 들어가지 않게 대조한다(ERD64).
    if (defaultBehaviorTreeAsset_.asset != requested ||
        defaultBehaviorTreeAsset_.objectPath.ByteCount() != 0) {
        return;
    }

    defaultTemplates_ = Move(templates);
    if (startWaitsForDefaultTree_) {
        startWaitsForDefaultTree_ = false;
        StartLogic();
    }
}

void BehaviorTreeComponent::StartLogic() noexcept {
    // UE StartLogic 문구 그대로다.
    if (TreeHasBeenStarted()) {
        Log::Info(LogBehaviorTree, "StartLogic: Skipping, logic already started.");
        return;
    }

    if (!treeStartInfo_.IsSet() && defaultTemplates_) {
        treeStartInfo_.templates = defaultTemplates_;
        treeStartInfo_.mode = BtExecutionMode::Looped;
    }

    if (treeStartInfo_.IsSet()) {
        startWaitsForDefaultTree_ = false;
        treeStartInfo_.pendingInitialize = true;
        (void)ProcessPendingInitialize();
        return;
    }

    // UE에 없는 경우다(하드 참조) — 로드가 끝나면 ApplyLoadedDefaultTree가 다시 부른다.
    if (IsDefaultTreeLoadPending()) {
        startWaitsForDefaultTree_ = true;
        Log::Info(LogBehaviorTree, "Behavior tree start waits for the default tree asset");
        return;
    }

    Log::Info(LogBehaviorTree, "StartLogic: Could not find BehaviorTree asset to run.");
}

} // namespace rocks
