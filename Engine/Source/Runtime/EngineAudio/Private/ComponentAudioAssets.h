#pragma once

#include "AudioEngineSettingsInternal.h"

#include <AssetRuntime/AssetManager.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Move.h>
#include <EngineAssets/ComponentAssetLoader.h>
#include <EngineAudio/AudioEngineSubsystem.h>
#include <EngineAudio/AudioWorldSubsystem.h>
#include <Object/SoftObjectRef.h>
#include <World/World.h>

// 컴포넌트의 오디오 에셋 참조를 읽는 공통 부분이다(Docs/Design/AudioSystem 3.63.3·3.63.9절 —
// AudioComponent와 ReverbZoneComponent가 쓴다).
namespace rocks::engine_audio_detail {

// 이 World에서 소리가 날 수 있는가다(엔진 오디오가 있고 출력하는 실행 — 아니면 로드하지 않는다).
bool CanHearSound(World& world) noexcept;

// owner(컴포넌트, 또는 World 설정이면 WorldSettings Actor)의 slot에 에셋을 요청한다. 빈 참조와
// 소리를 내지 않는 실행이면 할 일이 없다. 요청하지 못하면 Warning을 남긴다.
void RequestAudioAsset(World& world, ObjectHandle owner, uint32 slot, const AssetId& asset,
                       StringView path, TypeId type, ComponentAssetReadyFn ready) noexcept;

template <class T>
void RequestAudioAsset(Component& component, uint32 slot, const SoftObjectRef<T>& asset,
                       ComponentAssetReadyFn ready) noexcept {
    if (component.HasWorld()) {
        RequestAudioAsset(component.GetWorld(), component.Handle(), slot, asset.asset,
                          asset.objectPath.View(), GeneratedType<T>::Id(), ready);
    }
}

void ReleaseAudioAsset(Component& component, uint32 slot) noexcept;
bool IsAudioAssetLoading(const Component& component, uint32 slot) noexcept;
// 로드 실패 Warning이다.
void WarnAudioAssetFailed(const ComponentAssetReady& ready, ErrorCode error) noexcept;

// 새 판을 읽지 못했으면 지금 값을 그대로 두고 참이다(EngineRuntime 33.3절 6). 첫 통지면 거짓이다.
template <class Value>
bool KeepsCurrentAudioAsset(const ComponentAssetReady& ready, const Result<Value>& read) noexcept {
    if (read || !ready.refreshed) {
        return false;
    }

    ready.loader->KeepCurrentVersion(ready, read.Error());
    return true;
}

// 같은 에셋을 쓰는 컴포넌트가 나누는 재생 값이다(EngineRuntime 33.5절).
template <class Value>
struct SharedAudioAssetValue final : ComponentAssetShared {
    Value value;
};

void WarnAudioAssetNotShared(const ComponentAssetReady& ready, ErrorCode error) noexcept;

// 준비된 에셋의 재생 값이다: 나눠 쓰는 값이 있으면 그것, 없으면 make(engine, manager, lease)로
// 만들어 나눈다.
template <class Value, class Make>
Result<Value> ReadSharedValue(const ComponentAssetReady& ready, Make make) noexcept {
    using Shared = SharedAudioAssetValue<Value>;
    if (ready.error != ErrorCode::None) {
        return Result<Value>::Failure(ready.error);
    }

    if (SharedPtr<const Shared> found = ready.loader->FindShared<Shared>(ready)) {
        return Result<Value>::Success(found->value);
    }

    const auto* audio = ready.world->GetSubsystem<AudioWorldSubsystem>();
    AudioEngineSubsystem* engine = audio != nullptr ? audio->EngineAudio() : nullptr;
    if (engine == nullptr) {
        return Result<Value>::Failure(ErrorCode::NotReady);
    }

    Result<Value> made = make(*engine, *ready.manager, *ready.lease);
    if (!made) {
        return made;
    }

    // 나누지 못해도 이 컴포넌트는 쓸 수 있다.
    auto shared = SharedPtr<Shared>::TryMake(*ready.allocator);
    auto added = Result<void>::Failure(ErrorCode::OutOfMemory);
    if (shared) {
        shared.Value()->value = made.Value();
        added = ready.loader->AddShared(ready, Move(shared.Value()));
    }

    if (!added) {
        WarnAudioAssetNotShared(ready, added.Error());
    }

    return made;
}

} // namespace rocks::engine_audio_detail
