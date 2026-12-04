#include "AudioDeviceContext.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>

// SoundGraph 재생 파라미터의 제어 쪽이다(Docs/Design/AudioSystem 3.57.6·3.57.18절 — AU10f4b).
// 게임 쪽이 이름을 입력 번호로 바꿔 보낸다. 제어 쪽은 재생마다 마지막 값·보내지 못한 trigger를
// 캐시에 두고, voice(인스턴스)가 있으면 바로 인스턴스 값 칸·trigger 계수에 쓴다. voice를 받을 때
// (ApplyGraphStart) StartTime과 캐시를 적용한다.
namespace rocks {

namespace {

inline constexpr LogCategory LogAudioSoundGraph{"AudioSoundGraph"};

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
    value->hasValue = true;
    if (instance != nullptr) {
        (void)instance->SetValue(command.graphInput, command.graphValue);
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
            if (value.hasValue) {
                (void)instance->SetValue(value.input, value.value);
            }

            for (; value.pendingTriggers != 0; --value.pendingTriggers) {
                (void)instance->Trigger(value.input);
            }
        }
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

} // namespace rocks
