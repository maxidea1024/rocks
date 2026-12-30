#include "ComponentAudioAssets.h"

#include <AudioAssets/Modulation/ControlModulator.generated.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <EngineAssets/ComponentAssetSlots.h>
#include <EngineAudio/AudioComponent.generated.h>
#include <EngineAudio/AudioWorldSubsystem.h>
#include <EngineAudio/ComponentModulationSettings.generated.h>

// AudioComponent의 저장된 모듈레이션 대상이다(Docs/Design/AudioSystem 3.63.15절 AU11g3).
// 모듈레이터가 모두 로드되면 재생 값 하나로 짠다. 코드로 정한 값이 있으면 그것을 쓴다.
namespace rocks {

using engine_audio_detail::IsAudioAssetLoading;
using engine_audio_detail::ReadSharedValue;
using engine_audio_detail::ReleaseAudioAsset;
using engine_audio_detail::RequestAudioAsset;

namespace {

constexpr uint32 ModulatorSlotFirst = ComponentSoundModulatorAssetSlotFirst;
constexpr uint32 ModulatorSlotCount = ComponentSoundModulatorAssetSlotCount;
static_assert(ModulatorSlotCount == audio::ControlDestinationCount * MaxDestinationModulators,
              "each modulator of a component needs its own asset slot");

// ComponentModulationDestination::modulators의 MaxElements는 리터럴이라 여기서 맞춰 본다.
static_assert(MaxDestinationModulators == 8, "update MaxElements of the modulators field");

uint32 UsedModulators(const ComponentModulationDestination& destination) noexcept {
    return static_cast<uint32>(
        math::Min(destination.modulators.Size(), static_cast<usize>(MaxDestinationModulators)));
}

} // namespace

const ComponentModulationDestination&
ComponentModulationSettings::Destination(uint32 index) const noexcept {
    const ComponentModulationDestination* const destinations[] = {&volume, &pitch, &highPass,
                                                                  &lowPass};
    static_assert(sizeof(destinations) / sizeof(destinations[0]) == audio::ControlDestinationCount,
                  "one entry per control destination");
    return *destinations[index];
}

ModulationRouting ComponentModulationSettings::Routing(uint32 index) const noexcept {
    const ModulationRouting routings[] = {volumeRouting, pitchRouting, highPassRouting,
                                          lowPassRouting};
    return routings[index];
}

Result<ComponentModulationSettings>
ComponentModulationSettings::TryClone(Allocator& allocator) const noexcept {
    using Made = Result<ComponentModulationSettings>;
    ComponentModulationSettings copy(allocator);
    copy.volumeRouting = volumeRouting;
    copy.pitchRouting = pitchRouting;
    copy.highPassRouting = highPassRouting;
    copy.lowPassRouting = lowPassRouting;
    ComponentModulationDestination* const targets[] = {&copy.volume, &copy.pitch, &copy.highPass,
                                                       &copy.lowPass};
    for (uint32 index = 0; index < audio::ControlDestinationCount; ++index) {
        const ComponentModulationDestination& source = Destination(index);
        targets[index]->value = source.value;
        for (const SoftObjectRef<ControlModulator>& modulator : source.modulators) {
            auto cloned = modulator.TryClone(allocator);
            if (!cloned) {
                return Made::Failure(cloned.Error());
            }

            if (auto added = targets[index]->modulators.TryPushBack(Move(cloned.Value())); !added) {
                return Made::Failure(added.Error());
            }
        }
    }

    return Made::Success(Move(copy));
}

Result<void>
AudioComponent::SetModulationSettings(const ComponentModulationSettings& settings) noexcept {
    for (uint32 index = 0; index < audio::ControlDestinationCount; ++index) {
        if (settings.Destination(index).modulators.Size() > MaxDestinationModulators) {
            return Result<void>::Failure(ErrorCode::CapacityExceeded);
        }
    }

    auto copy = settings.TryClone(*allocator_);
    if (!copy) {
        return Result<void>::Failure(copy.Error());
    }

    modulationSettings_ = Move(copy.Value());
    RestartModulationLoad();
    return Result<void>::Success();
}

bool AudioComponent::AreModulatorsLoading() const noexcept {
    if (loadedModulators_.IsEmpty()) {
        return false;
    }

    for (uint32 index = 0; index < ModulatorSlotCount; ++index) {
        if (IsAudioAssetLoading(*this, ModulatorSlotFirst + index)) {
            return true;
        }
    }

    return false;
}

bool AudioComponent::KeepsModulators() const noexcept {
    for (uint32 index = 0; index < audio::ControlDestinationCount; ++index) {
        const ComponentModulationDestination& destination = modulationSettings_.Destination(index);
        if (loadedModulators_.IsEmpty()) {
            if (!destination.modulators.IsEmpty()) {
                return false;
            }

            continue;
        }

        const uint32 used = UsedModulators(destination);
        for (uint32 entry = 0; entry < MaxDestinationModulators; ++entry) {
            const AssetId wanted = entry < used ? destination.modulators[entry].asset : AssetId{};
            if (loadedModulators_[index * MaxDestinationModulators + entry].asset != wanted) {
                return false;
            }
        }
    }

    return true;
}

void AudioComponent::RequestModulators() noexcept {
    bool any = false;
    for (uint32 index = 0; index < audio::ControlDestinationCount; ++index) {
        const ComponentModulationDestination& destination = modulationSettings_.Destination(index);
        any = any || !destination.modulators.IsEmpty();
        if (destination.modulators.Size() > MaxDestinationModulators) {
            Log::Warning(LogEngineAudio,
                         "Audio component #{Slot} lists {Count} modulators for a destination; only "
                         "the first {Limit} are used",
                         Handle().slot, destination.modulators.Size(), MaxDestinationModulators);
        }
    }

    if (!any) {
        return;
    }

    if (auto sized = loadedModulators_.TryResize(ModulatorSlotCount); !sized) {
        Log::Warning(LogEngineAudio,
                     "Audio component #{Slot} could not load its modulators ({Error})",
                     Handle().slot, ErrorCodeName(sized.Error()));
        return;
    }

    for (uint32 index = 0; index < audio::ControlDestinationCount; ++index) {
        const ComponentModulationDestination& destination = modulationSettings_.Destination(index);
        for (uint32 entry = 0; entry < UsedModulators(destination); ++entry) {
            const uint32 slot = index * MaxDestinationModulators + entry;
            loadedModulators_[slot].asset = destination.modulators[entry].asset;
            RequestAudioAsset(*this, ModulatorSlotFirst + slot, destination.modulators[entry],
                              &OnModulatorReady);
        }
    }
}

void AudioComponent::DropModulators() noexcept {
    if (loadedModulators_.IsEmpty()) {
        return;
    }

    for (uint32 index = 0; index < ModulatorSlotCount; ++index) {
        ReleaseAudioAsset(*this, ModulatorSlotFirst + index);
    }

    loadedModulators_.Clear();
}

void AudioComponent::RestartModulationLoad() noexcept {
    if (!IsRegistered()) {
        DropModulators();
    } else if (!KeepsModulators()) {
        DropModulators();
        RequestModulators();
    }

    BuildSavedModulation();
    PlayAfterLoad();
}

void AudioComponent::ApplyLoadedModulator(const ComponentAssetReady& ready,
                                          ControlModulatorRef modulator) noexcept {
    const uint32 slot = ready.slot - ModulatorSlotFirst;
    if (slot < loadedModulators_.Size() && loadedModulators_[slot].asset == ready.asset) {
        loadedModulators_[slot].modulator = Move(modulator);
    }

    BuildSavedModulation();
}

void AudioComponent::BuildSavedModulation() noexcept {
    // 로드하는 동안에는 옛 값을 쓴다.
    if (AreModulatorsLoading()) {
        return;
    }

    const bool hadValue = static_cast<bool>(savedModulation_);
    SoundModulationValue value;
    bool used = false;
    for (uint32 index = 0; index < audio::ControlDestinationCount; ++index) {
        const ComponentModulationDestination& source = modulationSettings_.Destination(index);
        SoundModulationDestinationValue& target = value.destinations[index];
        target.value = source.value;
        target.routing = modulationSettings_.Routing(index);
        used = used || target.routing != ModulationRouting::Inherit;
        for (uint32 entry = 0; entry < UsedModulators(source) && !loadedModulators_.IsEmpty();
             ++entry) {
            const ControlModulatorRef& modulator =
                loadedModulators_[index * MaxDestinationModulators + entry].modulator;
            if (modulator) {
                (void)target.modulators.AddUnique(modulator);
            }
        }
    }

    savedModulation_.Reset();
    if (used) {
        if (auto valid = ValidateSoundModulationValue(value); !valid) {
            Log::Warning(LogEngineAudio,
                         "Audio component #{Slot} has invalid modulation settings; they are "
                         "ignored ({Error})",
                         Handle().slot, ErrorCodeName(valid.Error()));
            used = false;
        } else {
            savedModulation_ = value;
        }
    }

    if (used || hadValue) {
        SendSavedModulation();
    }
}

void AudioComponent::SendSavedModulation() noexcept {
    AudioWorldSubsystem* audio = Subsystem();
    // 코드로 정한 값이 있으면 저장된 값은 쓰지 않는다.
    if (audio == nullptr || modulation_ || !HasActivePlayback()) {
        return;
    }

    const SoundModulationValue value =
        savedModulation_ ? savedModulation_.Value() : SoundModulationValue{};
    for (uint32 index = 0; index < audio::ControlDestinationCount; ++index) {
        const SoundModulationDestinationValue& destination = value.destinations[index];
        const Span<const ControlModulatorRef> modulators(destination.modulators.items,
                                                         destination.modulators.count);
        auto sent =
            audio->SetModulationRouting(playback_, static_cast<audio::ControlDestination>(index),
                                        modulators, destination.routing);
        if (!sent) {
            Log::Warning(LogEngineAudio,
                         "Audio component #{Slot} could not change the modulation of its playing "
                         "sound ({Error})",
                         Handle().slot, ErrorCodeName(sent.Error()));
        }
    }
}

} // namespace rocks
