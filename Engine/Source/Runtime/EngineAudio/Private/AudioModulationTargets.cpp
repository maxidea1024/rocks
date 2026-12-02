#include "AudioDeviceContext.h"
#include "AudioModulationRouting.h"

#include <Audio/Decibels.h>
#include <AudioAssets/MixBusTypes.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>

// 모듈레이션 대상 적용이다(Docs/Design/AudioSystem 3.53.4절 AU10b4): 재생 routing(재생·사운드·분류
// 층 — UE FWaveInstance::CalculateInheritedModulationSettingsAndValue), 재생
// 값(볼륨·pitch·LPF·HPF), 재생 중 routing 바꾸기, 출력 버스 세 볼륨.
namespace rocks {

namespace {

inline constexpr LogCategory LogAudioModulationTargets{"AudioModulationTargets"};

constexpr float SemitonesPerOctave = 12.0f;

// 모듈레이터 목록을 합집합에 더한다(넘치면 빼고 센다).
void AddTargetModulators(ControlModulatorList& out, const ControlModulatorList& source,
                         uint64& dropped) noexcept {
    for (uint32 index = 0; index < source.count; ++index) {
        if (!out.AddUnique(source.items[index])) {
            ++dropped;
        }
    }
}

} // namespace

AudioDeviceContext::ResolvedDestination
AudioDeviceContext::ResolveDestination(const Record& record, audio::ControlDestination destination,
                                       uint64& dropped) const noexcept {
    // 분류 층은 잎(사슬 0번)이다(UE는 재생 분류만 본다 — Audio.cpp:251–255).
    const SoundCategoryChain* chain = record.category.Get();
    const SoundModulationDestinationValue* category =
        chain != nullptr && chain->depth != 0 ? &chain->links[0].modulation[destination] : nullptr;
    const engine_audio_detail::ModulationRoutingResult routed =
        engine_audio_detail::ResolveModulationRouting(
            record.hasPlaybackModulation ? &record.playbackModulation[destination] : nullptr,
            record.sound.Get()->modulation[destination], category, destination);
    dropped += routed.dropped;
    ResolvedDestination resolved;
    resolved.baseUnit = routed.baseUnit;
    resolved.modulators = routed.modulators;
    return resolved;
}

void AudioDeviceContext::AcquireRecordModulation(Record& record) noexcept {
    RecordModulation next;
    uint64 dropped = 0;
    for (uint32 index = 0; index < audio::ControlDestinationCount; ++index) {
        const auto destination = static_cast<audio::ControlDestination>(index);
        const ResolvedDestination resolved = ResolveDestination(record, destination, dropped);
        next.baseUnit[index] = resolved.baseUnit;
        for (uint32 item = 0; item < resolved.modulators.count; ++item) {
            const uint32 entry = modulation_.Acquire(resolved.modulators.items[item]);
            if (entry != engine_audio_detail::InvalidModulatorEntry) {
                next.entries[index][next.counts[index]++] = entry;
            }
        }

        next.active = next.active || next.counts[index] != 0 ||
                      resolved.baseUnit != DefaultModulationDestinationValue(destination);
    }

    if (dropped != 0) {
        modulationRoutingDropped_ += dropped;
        Log::Warning(LogAudioModulationTargets,
                     "A playback's modulation routing has more than {Max} modulators for a "
                     "destination; {Count} are dropped",
                     MaxDestinationModulators, dropped);
    }

    // 새 참조를 잡은 뒤 옛 것을 놓는다(같은 칸이 0을 거쳐 처음으로 돌아가지 않게).
    ReleaseRecordModulation(record);
    record.modulation = next;
    ComputeRecordModulation(record);
}

void AudioDeviceContext::ReleaseRecordModulation(Record& record) noexcept {
    for (uint32 index = 0; index < audio::ControlDestinationCount; ++index) {
        for (uint32 item = 0; item < record.modulation.counts[index]; ++item) {
            modulation_.Release(record.modulation.entries[index][item]);
        }

        record.modulation.counts[index] = 0;
    }

    record.modulation.active = false;
}

bool AudioDeviceContext::ComputeRecordModulation(Record& record) noexcept {
    RecordModulation& state = record.modulation;
    state.version = modulation_.ValuesVersion();
    float values[audio::ControlDestinationCount] = {};
    for (uint32 index = 0; index < audio::ControlDestinationCount; ++index) {
        const auto destination = static_cast<audio::ControlDestination>(index);
        const audio::ControlParameterValues parameter =
            audio::EngineDestinationParameter(destination);
        const float normalized = modulation_.EvaluateDestination(
            parameter, state.baseUnit[index], state.entries[index], state.counts[index]);
        values[index] = destination == audio::ControlDestination::Volume
                            ? normalized
                            : audio::ControlNormalizedToUnit(parameter, normalized);
    }

    const float volume = values[static_cast<uint32>(audio::ControlDestination::Volume)];
    const float pitch = static_cast<float>(platform::PlatformMath::Pow(
        2.0, static_cast<double>(values[static_cast<uint32>(audio::ControlDestination::Pitch)]) /
                 SemitonesPerOctave));
    const float highPass = values[static_cast<uint32>(audio::ControlDestination::HighPass)];
    const float lowPass = values[static_cast<uint32>(audio::ControlDestination::LowPass)];
    const bool changed = volume != state.volume || pitch != state.pitch ||
                         highPass != state.highPassHz || lowPass != state.lowPassHz;
    state.volume = volume;
    state.pitch = pitch;
    state.highPassHz = highPass;
    state.lowPassHz = lowPass;
    return changed;
}

void AudioDeviceContext::UpdateModulationTargets() noexcept {
    for (Record& record : records_) {
        if (record.state == RecordState::Inactive || !record.modulation.active ||
            record.modulation.version == modulation_.ValuesVersion()) {
            continue;
        }

        if (ComputeRecordModulation(record)) {
            record.paramsDirty = true;
        }
    }
}

void AudioDeviceContext::ApplySetModulationRouting(const ControlCommand& command) noexcept {
    Record* record = FindRecord(command.handle);
    if (record == nullptr) {
        return;
    }

    if (!record->hasPlaybackModulation) {
        record->playbackModulation = SoundModulationValue{};
        record->hasPlaybackModulation = true;
    }

    SoundModulationDestinationValue& target =
        record->playbackModulation[command.modulationDestination];
    const SoundModulationDestinationValue& source =
        command.modulation[command.modulationDestination];
    switch (command.modulationEdit) {
    case ModulationRoutingEdit::Set:
        // 모듈레이터와 routing을 바꾼다(UE SetModulationRouting — 값은 그대로).
        target.modulators = source.modulators;
        target.routing = source.routing;
        break;
    case ModulationRoutingEdit::Add: {
        // 덧붙이고 Union으로 바꾼다(UE AddModulationRouting).
        uint64 dropped = 0;
        AddTargetModulators(target.modulators, source.modulators, dropped);
        modulationRoutingDropped_ += dropped;
        target.routing = ModulationRouting::Union;
        break;
    }
    case ModulationRoutingEdit::Remove: {
        // 차집합이다(UE RemoveModulationRouting — routing은 그대로).
        ControlModulatorList kept;
        for (uint32 index = 0; index < target.modulators.count; ++index) {
            const ControlModulatorRef& item = target.modulators.items[index];
            if (!source.modulators.Contains(item->key)) {
                (void)kept.AddUnique(item);
            }
        }

        target.modulators = kept;
        break;
    }
    }

    AcquireRecordModulation(*record);
    record->paramsDirty = true;
}

float AudioDeviceContext::ModulatedEstimateScale(const Record& record) const noexcept {
    // UE au.Concurrency.IncludeVolumeModulation: 0 끔, 1 one-shot만, 2
    // 모두(ActiveSound.cpp:1264–1275).
    const uint8 include = modulation_.Settings().includeVolumeInConcurrency;
    if (!record.modulation.active || include == 0 ||
        (include == 1 && record.sound.Get()->looping)) {
        return 1.0f;
    }

    return record.modulation.volume;
}

void AudioDeviceContext::AcquireBusModulation(BusModulation& modulation,
                                              const MixBusLinkValue& value) noexcept {
    BusModulation next;
    const ControlModulatorList* lists[] = {&value.outputVolumeModulators, &value.wetLevelModulators,
                                           &value.dryLevelModulators};
    for (uint32 target = 0; target < BusModulationTargets; ++target) {
        for (uint32 item = 0; item < lists[target]->count; ++item) {
            const uint32 entry = modulation_.Acquire(lists[target]->items[item]);
            if (entry != engine_audio_detail::InvalidModulatorEntry) {
                next.entries[target][next.counts[target]++] = entry;
            }
        }
    }

    ReleaseBusModulation(modulation);
    modulation = next;
}

void AudioDeviceContext::ReleaseBusModulation(BusModulation& modulation) noexcept {
    for (uint32 target = 0; target < BusModulationTargets; ++target) {
        for (uint32 item = 0; item < modulation.counts[target]; ++item) {
            modulation_.Release(modulation.entries[target][item]);
        }

        modulation.counts[target] = 0;
    }
}

float AudioDeviceContext::ModulatedBusGain(const BusModulation& modulation, uint32 target,
                                           float linear) const noexcept {
    if (modulation.counts[target] == 0) {
        return linear;
    }

    // Volume 대상(UE AudioMixerSubmix.cpp:381–390 — 기본 dB를 정규화해 모듈레이터와 곱한다).
    const audio::ControlParameterValues parameter =
        audio::EngineDestinationParameter(audio::ControlDestination::Volume);
    // 기본 dB는 UE처럼 [MinMixBusLevelDb, 0]으로 자른다(AudioMixerSubmix.cpp:388–390 — 바닥 아래는
    // 바닥, 증폭은 0 dB).
    const float floorLinear = audio::DecibelsToLinear(MinMixBusLevelDb);
    const float baseDb =
        math::Clamp(audio::LinearToDecibels(linear, floorLinear), MinMixBusLevelDb, 0.0f);
    return modulation_.EvaluateDestination(parameter, baseDb, modulation.entries[target],
                                           modulation.counts[target]);
}

} // namespace rocks
