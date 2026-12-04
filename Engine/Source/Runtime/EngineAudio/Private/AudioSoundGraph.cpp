#include "AudioDeviceContext.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <SoundGraph/SoundGraphGeneratorFactory.h>

// SoundGraph 재생 파라미터의 제어 쪽이다(Docs/Design/AudioSystem 3.57.6·3.57.18절 — AU10f4b).
// 게임 쪽이 이름을 입력 번호로 바꿔 보낸다. 제어 쪽은 재생마다 마지막 값·보내지 못한 trigger를
// 캐시에 두고, voice(인스턴스)가 있으면 바로 인스턴스 값 칸·trigger 계수에 쓴다. voice를 받을 때
// (ApplyGraphStart) StartTime과 캐시를 적용한다.
namespace rocks {

namespace {

inline constexpr LogCategory LogAudioSoundGraph{"AudioSoundGraph"};
// 재생 하나가 쥘 수 있는 Clip·String·배열 파라미터 값 수다(3.57.31절).
inline constexpr usize MaxGraphValueHolds = 256;

} // namespace

void AudioDeviceContext::ApplySetGraphParameter(const ControlCommand& command) noexcept {
    Record* record = FindRecord(command.handle);
    if (record == nullptr) {
        return;
    }

    if (command.graphInput == soundgraph::NoSoundSlot) {
        ++stats_.graphParameterUnknown;
        return;
    }

    GraphParameterCache* cache = nullptr;
    for (GraphParameterCache& entry : graphCaches_) {
        cache = entry.handle == command.handle ? &entry : cache;
    }

    if (cache == nullptr) {
        if (!graphCaches_.TryPushBack(GraphParameterCache(allocator_))) {
            Log::Warning(LogAudioSoundGraph,
                         "Sound graph parameter cache is full; the value is dropped");
            return;
        }

        cache = &graphCaches_[graphCaches_.Size() - 1];
        cache->handle = command.handle;
    }

    GraphCachedValue* value = nullptr;
    for (GraphCachedValue& entry : cache->values) {
        value = entry.input == command.graphInput ? &entry : value;
    }

    if (value == nullptr) {
        GraphCachedValue added;
        added.input = command.graphInput;
        if (!cache->values.TryPushBack(added)) {
            Log::Warning(LogAudioSoundGraph,
                         "Sound graph parameter cache is full; the value is dropped");
            return;
        }

        value = &cache->values[cache->values.Size() - 1];
    }

    soundgraph::SoundGraphInstance* instance = record->graphInstance;
    if (command.graphTrigger) {
        // voice가 없으면: 시작 전이면 voice를 받을 때 내고, 가상화 동안이면 버린다(UE MPT 273–277 —
        // 3.57.8절).
        if (instance == nullptr) {
            value->pendingTriggers += record->everStarted ? 0u : 1u;
        } else if (!instance->Trigger(command.graphInput)) {
            ++value->pendingTriggers;
        }

        return;
    }

    value->value = command.graphValue;
    value->holder = command.graphHolder;
    value->hasValue = true;
    if (instance != nullptr) {
        if (value->holder) {
            SharedPtr<const soundgraph::SoundGraphParameterValue> held =
                HoldGraphValue(*record, value->holder);
            if (!held) {
                return;
            }

            value->value = held->Value();
            value->holder = Move(held);
        }

        PrepareGraphClips(*instance, value->value);
        (void)instance->SetValue(command.graphInput, value->value);
    }
}

void AudioDeviceContext::ApplyGraphStart(Record& record) noexcept {
    record.graphInstance = record.clip < clips_.Size() ? clips_[record.clip].graph : nullptr;
    soundgraph::SoundGraphInstance* instance = record.graphInstance;
    if (instance == nullptr) {
        return;
    }

    // 시작 위치는 그래프 입력 StartTime(초 — mix rate 기준)이다(3.57.8절).
    if (record.startFrame != 0) {
        const double seconds = static_cast<double>(record.startFrame) /
                               static_cast<double>(mixer_.Config().sampleRate);
        (void)instance->SetValue(soundgraph::SoundGraphStartTimeInput,
                                 soundgraph::SoundValue::Time(seconds));
    }

    const PlaybackHandle handle{static_cast<uint32>(&record - records_.Data()), record.generation};
    for (GraphParameterCache& cache : graphCaches_) {
        if (!(cache.handle == handle)) {
            continue;
        }

        for (GraphCachedValue& value : cache.values) {
            if (value.hasValue && value.holder) {
                SharedPtr<const soundgraph::SoundGraphParameterValue> held =
                    HoldGraphValue(record, value.holder);
                value.hasValue = static_cast<bool>(held);
                value.value = held ? held->Value() : value.value;
                value.holder = Move(held);
            }

            if (value.hasValue) {
                PrepareGraphClips(*instance, value.value);
                (void)instance->SetValue(value.input, value.value);
            }

            for (; value.pendingTriggers != 0; --value.pendingTriggers) {
                (void)instance->Trigger(value.input);
            }
        }
    }
}

SharedPtr<const soundgraph::SoundGraphParameterValue> AudioDeviceContext::HoldGraphValue(
    Record& record, const SharedPtr<const soundgraph::SoundGraphParameterValue>& holder) noexcept {
    usize held = 0;
    for (const GraphValueHold& hold : graphValueHolds_) {
        if (hold.clip != record.clip) {
            continue;
        }

        if (hold.value.Get() == holder.Get() || hold.value->SameContent(*holder)) {
            return hold.value;
        }

        ++held;
    }

    if (held >= MaxGraphValueHolds ||
        !graphValueHolds_.TryPushBack(GraphValueHold{record.clip, holder})) {
        ++stats_.graphParameterDropped;
        if (!record.graphHoldWarned) {
            record.graphHoldWarned = true;
            Log::Warning(LogAudioSoundGraph,
                         "Sound graph playback holds too many clip, string or array parameter "
                         "values ({Count}); the new value is dropped",
                         held);
        }

        return SharedPtr<const soundgraph::SoundGraphParameterValue>();
    }

    return holder;
}

void AudioDeviceContext::PrepareGraphClips(soundgraph::SoundGraphInstance& instance,
                                           const soundgraph::SoundValue& value) noexcept {
    const auto prepare = [&](const soundgraph::SoundGraphClip* clip) noexcept {
        if (clip == nullptr || !clip->stream || decoders_ == nullptr) {
            return;
        }

        if (auto prepared = instance.PrepareClipStream(*clip, *decoders_); !prepared) {
            ++stats_.graphClipUnsupported;
            Log::Warning(LogAudioSoundGraph,
                         "Sound graph clip decoder could not be prepared ({Error}); the clip "
                         "plays as silence",
                         ErrorCodeName(prepared.Error()));
        }
    };

    if (value.type == soundgraph::SoundPinType::Clip) {
        prepare(value.clipValue);
        return;
    }

    if (value.type == soundgraph::SoundPinType::ClipArray && value.arrayValue != nullptr) {
        for (uint32 index = 0; index < value.arrayValue->count; ++index) {
            prepare(soundgraph::SoundArrayElement(value.type, value.arrayValue->View(), index)
                        .clipValue);
        }
    }
}

void AudioDeviceContext::PrepareGraphProgramClips(
    soundgraph::SoundGraphInstance& instance) noexcept {
    for (const soundgraph::SoundGraphClip& clip : instance.Program().Clips()) {
        soundgraph::SoundValue value = soundgraph::SoundValue::Of(soundgraph::SoundPinType::Clip);
        value.clipValue = &clip;
        PrepareGraphClips(instance, value);
    }
}

void AudioDeviceContext::ReleaseGraphValueHolds(uint32 clip) noexcept {
    usize index = 0;
    while (index < graphValueHolds_.Size()) {
        if (graphValueHolds_[index].clip == clip) {
            (void)graphValueHolds_.TryRemoveAt(index);
            continue;
        }

        ++index;
    }
}

void AudioDeviceContext::PruneGraphCaches() noexcept {
    usize index = 0;
    while (index < graphCaches_.Size()) {
        if (FindRecord(graphCaches_[index].handle) != nullptr) {
            ++index;
            continue;
        }

        (void)graphCaches_.TryRemoveAt(index);
    }
}

void AudioDeviceContext::RemapGraphCache(const Record& record,
                                         const soundgraph::SoundGraphProgram& from,
                                         const soundgraph::SoundGraphProgram& to) noexcept {
    const PlaybackHandle handle{static_cast<uint32>(&record - records_.Data()), record.generation};
    for (GraphParameterCache& cache : graphCaches_) {
        if (!(cache.handle == handle)) {
            continue;
        }

        usize index = 0;
        while (index < cache.values.Size()) {
            GraphCachedValue& value = cache.values[index];
            const soundgraph::SoundGraphInput& input = from.Inputs()[value.input];
            const uint32 found = to.FindInput(input.name.View());
            // 같은 이름·타입의 사용자 입력만 남긴다. trigger는 다시 내지 않는다(3.57.10절).
            if (found != soundgraph::NoSoundSlot && found >= soundgraph::SoundGraphBuiltinInputs &&
                to.Inputs()[found].type == input.type && value.hasValue) {
                value.input = found;
                value.pendingTriggers = 0;
                ++index;
                continue;
            }

            (void)cache.values.TryRemoveAt(index);
        }
    }
}

void AudioDeviceContext::ApplyReplaceGraph(const ControlCommand& command, uint64 now) noexcept {
    (void)now;
    Record* record = FindRecord(command.handle);
    if (record == nullptr || !command.sound.IsValid() || !command.sound.Get()->generator) {
        return;
    }

    soundgraph::SoundGraphGeneratorFactory* graph =
        command.sound.Get()->generator.Get()->AsSoundGraph();
    const SoundSourceRef& current =
        record->graphReplacement.IsValid() ? record->graphReplacement : record->sound;
    soundgraph::SoundGraphGeneratorFactory* previous =
        current.Get()->generator ? current.Get()->generator.Get()->AsSoundGraph() : nullptr;
    if (graph == nullptr || previous == nullptr) {
        return;
    }

    const soundgraph::SoundGraphProgram& from = *previous->Program();
    const soundgraph::SoundGraphProgram& to = *graph->Program();
    if (record->graphInstance != nullptr) {
        ClipEntry& entry = clips_[record->clip];
        entry.graphGenerator->CollectRetired();
        if (entry.graphGenerator->LiveInstances() != 1) {
            ++stats_.graphReplaceFailures;
            Log::Warning(LogAudioSoundGraph,
                         "Sound graph replacement ignored: the previous replacement is still "
                         "fading");
            return;
        }

        auto made = graph->CreateInstance(allocator_, entry.graph->Environment(), this);
        if (!made) {
            ++stats_.graphReplaceFailures;
            Log::Warning(LogAudioSoundGraph,
                         "Sound graph replacement instance could not be created ({Error}); the "
                         "playback keeps its graph",
                         ErrorCodeName(made.Error()));
            return;
        }

        RemapGraphCache(*record, from, to);
        soundgraph::SoundGraphInstance* fresh = made.Value().Get();
        PrepareGraphProgramClips(*fresh);
        const PlaybackHandle handle = command.handle;
        for (const GraphParameterCache& cache : graphCaches_) {
            if (!(cache.handle == handle)) {
                continue;
            }

            for (const GraphCachedValue& value : cache.values) {
                PrepareGraphClips(*fresh, value.value);
                (void)fresh->SetValue(value.input, value.value);
            }
        }

        const auto fadeFrames = static_cast<uint32>(
            static_cast<double>(command.seconds) * static_cast<double>(mixer_.Config().sampleRate));
        if (auto offered = entry.graphGenerator->OfferReplacement(Move(made.Value()), fadeFrames);
            !offered) {
            ++stats_.graphReplaceFailures;
            Log::Warning(LogAudioSoundGraph, "Sound graph replacement was rejected ({Error})",
                         ErrorCodeName(offered.Error()));
            return;
        }

        entry.graph = fresh;
        record->graphInstance = fresh;
    } else {
        // voice가 없으면 다음 인스턴스부터 새 그래프다.
        RemapGraphCache(*record, from, to);
    }

    record->graphReplacement = command.sound;
    ++stats_.graphReplacements;
}

} // namespace rocks
