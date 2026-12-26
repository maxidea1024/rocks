#include "SoundCueRuntime.h"

#include "KeepCuePlace.h"

#include <AbilityCues/CuePlayContext.h>
#include <Audio/AudioMixerTypes.h>
#include <AudioAssets/SoundSourceRef.h>
#include <Core/Math/MathUtility.h>
#include <EngineAudio/AudioComponent.generated.h>
#include <EngineAudio/AudioComponent.h>
#include <EngineAudio/AudioEngineSubsystem.h>
#include <EngineAudio/AudioPlayback.h>
#include <EngineAudio/AudioWorldSubsystem.h>
#include <World/World.h>

namespace rocks::detail {

namespace {

// 끌 때 줄어드는 frame 수다. 딸깍 소리가 나지 않을 만큼은 줄인다.
uint32 FadeFramesOf(const AudioWorldSubsystem& audio, double seconds) noexcept {
    const AudioEngineSubsystem* const engine = audio.EngineAudio();
    const uint32 frames = engine != nullptr ? engine->MixFramesOf(seconds) : 0;
    return math::Max(frames, audio::DefaultStopFadeFrames);
}

// 소리 하나가 나지 않았을 뿐 잘못이 아닌지다. 장치가 없거나 동시에 낼 수 있는 수가 찼다.
bool IsJustSilent(ErrorCode error) noexcept {
    return error == ErrorCode::NotReady || error == ErrorCode::CapacityExceeded;
}

} // namespace

Result<void> SoundCueRuntime::Play(CuePlayContext& context) const noexcept {
    auto* const audio = context.GetWorld().GetSubsystem<AudioWorldSubsystem>();
    if (audio == nullptr || audio->EngineAudio() == nullptr) {
        return Result<void>::Success();
    }

    auto lease = context.LoadedAsset(sound_);
    if (!lease) {
        return Result<void>::Failure(lease.Error());
    }

    auto sound =
        audio->EngineAudio()->MakeLoadedPlayable(context.Assets(), lease.Value(), *allocator_);
    if (!sound) {
        return Result<void>::Failure(sound.Error());
    }

    if (sound.Value().Get()->looping && !context.IsLoop()) {
        return context.Refuse("a looping sound must be in the loop list");
    }

    const float volume = volume_.At(context.Magnitude());
    const float pitch = pitch_.At(context.Magnitude());
    return context.Place().parent.IsNull()
               ? PlayAtPlace(context, *audio, sound.Value(), volume, pitch)
               : PlayAttached(context, *audio, sound.Value(), volume, pitch);
}

Result<void> SoundCueRuntime::PlayAtPlace(CuePlayContext& context, AudioWorldSubsystem& audio,
                                          const SoundSourceRef& sound, float volume,
                                          float pitch) const noexcept {
    PlayOptions options;
    options.volume = volume;
    options.pitch = pitch;
    const Transform& at = context.Place().transform;
    auto played = audio.PlayAt(sound, at.translation, at.rotation, Move(options));
    if (!played) {
        return IsJustSilent(played.Error()) ? Result<void>::Success()
                                            : Result<void>::Failure(played.Error());
    }

    if (!context.IsLoop() || !played.Value().IsValid()) {
        return Result<void>::Success();
    }

    return context.StopWith(
        [playback = played.Value(), seconds = fadeOutSeconds_](World& world) noexcept {
            if (auto* const at = world.GetSubsystem<AudioWorldSubsystem>()) {
                (void)at->Stop(playback, FadeFramesOf(*at, seconds));
            }
        });
}

Result<void> SoundCueRuntime::PlayAttached(CuePlayContext& context, AudioWorldSubsystem& audio,
                                           const SoundSourceRef& sound, float volume,
                                           float pitch) const noexcept {
    const CuePlace& place = context.Place();
    SoundAttachOptions options;
    options.socket = place.socket;
    options.place = place.transform;
    options.volume = volume;
    options.pitch = pitch;
    auto spawned = audio.SpawnSoundAttached(place.parent, sound, options);
    if (!spawned) {
        return IsJustSilent(spawned.Error()) ? Result<void>::Success()
                                             : Result<void>::Failure(spawned.Error());
    }

    World& world = context.GetWorld();
    const ObjectHandle component = spawned.Value();
    auto kept = world.With<AudioComponent>(component, [&](AudioComponent& sounding) noexcept {
        return KeepCuePlace(sounding, place);
    });
    if (!kept) {
        (void)world.DestroyComponent(component);
        return kept;
    }

    if (!context.IsLoop()) {
        return Result<void>::Success();
    }

    return context.StopWith([component, seconds = fadeOutSeconds_](World& at) noexcept {
        const auto* const subsystem = at.GetSubsystem<AudioWorldSubsystem>();
        if (subsystem == nullptr) {
            return;
        }

        const uint32 frames = FadeFramesOf(*subsystem, seconds);
        // 다 줄어들면 autoDestroy가 컴포넌트를 없앤다.
        (void)at.With<AudioComponent>(
            component, [frames](AudioComponent& sounding) noexcept { sounding.Stop(frames); });
    });
}

} // namespace rocks::detail
