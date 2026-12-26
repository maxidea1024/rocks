#include "ComponentAudioAssets.h"

#include <Base/Compiler.h>
#include <Platform/Atomics.h>
#include <World/Component.h>

// 컴포넌트의 오디오 에셋 요청이다(Docs/Design/AudioSystem 3.63.3·3.63.9절).
namespace rocks::engine_audio_detail {

bool CanHearSound(World& world) noexcept {
    const auto* audio = world.GetSubsystem<AudioWorldSubsystem>();
    const AudioEngineSubsystem* engine = audio != nullptr ? audio->EngineAudio() : nullptr;
    return engine != nullptr && engine->RunTraits().audioOutput;
}

bool ShowsSoundArea(const World& world) noexcept {
#if ROCKS_WITH_EDITOR_DATA
    return world.Kind() == WorldKind::Editor;
#else
    (void)world;
    return false;
#endif
}

namespace {

// 빈 참조가 아닌 에셋을 요청한다.
void RequestFromLoader(World& world, ObjectHandle owner, uint32 slot, const AssetId& asset,
                       StringView path, TypeId type, ComponentAssetReadyFn ready) noexcept {
    auto* loader = world.GetSubsystem<ComponentAssetLoader>();
    if (loader == nullptr || loader->Manager() == nullptr) {
        // 호스트 구성 문제라 프로세스에서 처음 한 번만 남긴다(EngineRuntime 33.4절).
        static uint32 reported = 0;
        if (platform::AtomicExchange(&reported, 1u) == 0) {
            Log::Warning(LogEngineAudio,
                         "Audio asset {Asset} is not loaded: the world has no "
                         "ComponentAssetLoader bound to an AssetManager",
                         asset);
        }

        return;
    }

    if (path.ByteCount() != 0) {
        Log::Warning(LogEngineAudio,
                     "Audio asset {Asset} is not loaded: sub-object paths are not supported",
                     asset);
        return;
    }

    if (auto requested = loader->Request(owner, slot, asset, type, ready); !requested) {
        Log::Warning(LogEngineAudio, "Audio asset {Asset} could not be requested ({Error})", asset,
                     ErrorCodeName(requested.Error()));
    }
}

} // namespace

void RequestAudioAsset(World& world, ObjectHandle owner, uint32 slot, const AssetId& asset,
                       StringView path, TypeId type, ComponentAssetReadyFn ready) noexcept {
    if (!asset.IsNull() && CanHearSound(world)) {
        RequestFromLoader(world, owner, slot, asset, path, type, ready);
    }
}

void RequestShownAudioAsset(World& world, ObjectHandle owner, uint32 slot, const AssetId& asset,
                            StringView path, TypeId type, ComponentAssetReadyFn ready) noexcept {
    if (!asset.IsNull() && (CanHearSound(world) || ShowsSoundArea(world))) {
        RequestFromLoader(world, owner, slot, asset, path, type, ready);
    }
}

void ReleaseAudioAsset(Component& component, uint32 slot) noexcept {
    // OnUnregister에서는 World가 이미 등록 표시를 내렸으므로 World 연결로 판단한다(33.3절 4).
    if (!component.HasWorld()) {
        return;
    }

    if (auto* loader = component.GetWorld().GetSubsystem<ComponentAssetLoader>()) {
        loader->Release(component.Handle(), slot);
    }
}

bool IsAudioAssetLoading(const Component& component, uint32 slot) noexcept {
    const auto* loader =
        component.HasWorld() ? component.GetWorld().GetSubsystem<ComponentAssetLoader>() : nullptr;
    return loader != nullptr && loader->IsPending(component.Handle(), slot);
}

void WarnAudioAssetFailed(const ComponentAssetReady& ready, ErrorCode error) noexcept {
    Log::Warning(LogEngineAudio, "Audio asset {Asset} failed to load ({Error})", ready.asset,
                 ErrorCodeName(error));
}

void WarnAudioAssetNotShared(const ComponentAssetReady& ready, ErrorCode error) noexcept {
    Log::Warning(LogEngineAudio, "Audio asset {Asset} is not shared between components ({Error})",
                 ready.asset, ErrorCodeName(error));
}

} // namespace rocks::engine_audio_detail
