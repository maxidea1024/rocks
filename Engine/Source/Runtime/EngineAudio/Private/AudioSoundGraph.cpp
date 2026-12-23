#include "AudioChunkCache.h"
#include "AudioDeviceContext.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Platform/Atomics.h>
#include <Platform/Memory.h>
#include <SoundGraph/SoundGraphGeneratorFactory.h>

// SoundGraph 재생 파라미터의 제어 쪽이다(Docs/Design/AudioSystem 3.57.6·3.57.18절 — AU10f4b).
// 게임 쪽이 이름을 입력 번호로 바꿔 보낸다. 제어 쪽은 재생마다 마지막 값·보내지 못한 trigger를
// 캐시에 두고, voice(인스턴스)가 있으면 바로 인스턴스 값 칸·trigger 계수에 쓴다. voice를 받을 때
// (ApplyGraphStart) StartTime과 캐시를 적용한다.
namespace rocks {

namespace {

inline constexpr LogCategory LogAudioSoundGraph{"AudioSoundGraph"};
// Debug Log 노드 출력 카테고리다(3.57.44절 f7a2 — UE LogMetaSound Display).
inline constexpr LogCategory LogSoundGraphDebug{"SoundGraph"};
// Debug Log 한 줄의 label·값 byte 상한이다(넘치면 잘린다).
inline constexpr usize GraphLogMessageBytes = 256;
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

    // 감시를 다시 잇는다(clip 칸을 만들 때 이미 켰으면 기준값을 둔다 — 3.57.44절 f7a1b).
    if (ClipEntry& entry = clips_[record.clip]; entry.graphServices) {
        BindGraphWatches(record, *entry.graphServices, instance->Program(), false);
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

Result<UniquePtr<audio::AudioChunkSource>>
AudioDeviceContext::OpenClipChunks(Allocator& allocator,
                                   const SharedPtr<const SoundStreamData>& data) noexcept {
    using Opened = Result<UniquePtr<audio::AudioChunkSource>>;
    if (chunkCache_ == nullptr) {
        return Opened::Failure(ErrorCode::Unsupported);
    }

    auto made = UniquePtr<CachedAudioChunkSource>::TryMake(allocator, chunkCache_, data);
    if (!made) {
        return Opened::Failure(made.Error());
    }

    return Opened::Success(UniquePtr<audio::AudioChunkSource>(Move(made.Value())));
}

audio::AudioStreamService* AudioDeviceContext::ClipStreamService() noexcept {
    return streams_;
}

soundgraph::SoundGraphClipStreamCounters& AudioDeviceContext::ClipStreamCounters() noexcept {
    return graphStreamCounters_;
}

void AudioDeviceContext::ReportGraphStreamFailures() noexcept {
    const uint64 failures =
        platform::AtomicLoad<platform::MemoryOrder::Relaxed>(&graphStreamCounters_.failures);
    if (failures == reportedGraphStreamFailures_) {
        return;
    }

    Log::Warning(LogAudioSoundGraph,
                 "{Count} sound graph clip playback(s) ended because their stream could not be "
                 "read or decoded",
                 failures - reportedGraphStreamFailures_);
    reportedGraphStreamFailures_ = failures;
}

void AudioDeviceContext::PrepareGraphClips(soundgraph::SoundGraphInstance& instance,
                                           const soundgraph::SoundValue& value) noexcept {
    const auto prepare = [&](const soundgraph::SoundGraphClip* clip) noexcept {
        if (clip == nullptr || !clip->stream || decoders_ == nullptr) {
            return;
        }

        if (auto prepared = instance.PrepareClipStream(*clip, *decoders_, this); !prepared) {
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

        // 교체 재생의 신호 버스 patcher를 만든다(3.57.44절 f7d — 옛 인스턴스는 옛 patcher를 쥔다).
        auto freshPatcher = MakeGraphPatcher(*command.sound.Get());
        if (!freshPatcher) {
            ++stats_.graphReplaceFailures;
            Log::Warning(LogAudioSoundGraph,
                         "Sound graph replacement signal buses could not be prepared ({Error}); "
                         "the playback keeps its graph",
                         ErrorCodeName(freshPatcher.Error()));
            return;
        }

        // 교체 재생의 모듈레이터 칸을 새로 만든다(3.57.44절 f7c — 옛 인스턴스는 옛 칸을 쥐고,
        // 내놓기를 받으면 옛 ModulationSystem 칸을 놓는다).
        uint32 freshEntries[soundgraph::MaxSoundGraphModulators] = {};
        uint32 freshCount = 0;
        auto freshModulation =
            AcquireGraphModulation(*command.sound.Get(), freshEntries, freshCount);
        if (!freshModulation) {
            ++stats_.graphReplaceFailures;
            Log::Warning(LogAudioSoundGraph,
                         "Sound graph replacement modulators could not be acquired ({Error}); the "
                         "playback keeps its graph",
                         ErrorCodeName(freshModulation.Error()));
            return;
        }

        SharedPtr<soundgraph::SoundGraphModulation> previousModulation;
        SharedPtr<soundgraph::SoundGraphSignalPatcher> previousPatcher;
        if (entry.graphServices) {
            previousModulation = entry.graphServices->modulation;
            entry.graphServices->modulation = freshModulation.Value();
            previousPatcher = entry.graphServices->patcher;
            entry.graphServices->patcher = Move(freshPatcher.Value());
        }

        // 교체가 실패하면 옛 칸·patcher로 되돌린다.
        auto restoreModulation = [&]() noexcept {
            if (entry.graphServices) {
                entry.graphServices->modulation = previousModulation;
                entry.graphServices->patcher = previousPatcher;
            }

            ReleaseGraphModulators(freshEntries, freshCount);
        };

        // 교체 재생 스냅숏의 WaveTable bank 테이블로 만든다(3.57.47절 f10d3).
        auto made = graph->CreateInstance(allocator_, entry.graph->Environment(), this,
                                          command.sound.Get()->generatorWaveTableBanks);
        if (!made) {
            restoreModulation();
            ++stats_.graphReplaceFailures;
            Log::Warning(LogAudioSoundGraph,
                         "Sound graph replacement instance could not be created ({Error}); the "
                         "playback keeps its graph",
                         ErrorCodeName(made.Error()));
            return;
        }

        RemapGraphCache(*record, from, to);
        RemapGraphWatches(*record, from, to);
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

        // 감시 칸을 새 프로그램으로 겨눈다(내놓기 전에 — 페이드 중 옛 인스턴스는 그 칸을 쓰지
        // 않는다, 3.57.44절 f7a1b).
        if (entry.graphServices) {
            BindGraphWatches(*record, *entry.graphServices, fresh->Program(), false);
        }

        const auto fadeFrames = static_cast<uint32>(
            static_cast<double>(command.seconds) * static_cast<double>(mixer_.Config().sampleRate));
        if (auto offered = entry.graphGenerator->OfferReplacement(Move(made.Value()), fadeFrames);
            !offered) {
            restoreModulation();
            // 감시는 옛 프로그램으로 되돌린다.
            RemapGraphWatches(*record, to, from);
            if (entry.graphServices) {
                BindGraphWatches(*record, *entry.graphServices, entry.graph->Program(), false);
            }

            ++stats_.graphReplaceFailures;
            Log::Warning(LogAudioSoundGraph, "Sound graph replacement was rejected ({Error})",
                         ErrorCodeName(offered.Error()));
            return;
        }

        ReleaseGraphModulators(entry.graphModulatorEntries, entry.graphModulatorCount);
        entry.graphModulatorCount = freshCount;
        platform::MemoryCopy(entry.graphModulatorEntries, freshEntries, sizeof(freshEntries));
        entry.graph = fresh;
        record->graphInstance = fresh;
    } else {
        // voice가 없으면 다음 인스턴스부터 새 그래프다.
        RemapGraphCache(*record, from, to);
        RemapGraphWatches(*record, from, to);
    }

    record->graphReplacement = command.sound;
    ++stats_.graphReplacements;
}

Result<SharedPtr<soundgraph::SoundGraphModulation>>
AudioDeviceContext::AcquireGraphModulation(const SoundPlayable& playable,
                                           uint32 (&entries)[soundgraph::MaxSoundGraphModulators],
                                           uint32& count) noexcept {
    using Acquired = Result<SharedPtr<soundgraph::SoundGraphModulation>>;
    count = 0;
    const SoundGeneratorModulation* source = playable.generatorModulation.Get();
    if (source == nullptr) {
        return Acquired::Success(SharedPtr<soundgraph::SoundGraphModulation>{});
    }

    auto made = SharedPtr<soundgraph::SoundGraphModulation>::TryMake(allocator_);
    if (!made) {
        return Acquired::Failure(made.Error());
    }

    // 못 잡은 모듈레이터(테이블 가득 — ModulationSystem이 Dropped·Warning)는 값 1·기본
    // 매개변수다(UE).
    soundgraph::SoundGraphModulation& modulation = *made.Value();
    for (uint32 index = 0; index < source->modulatorCount; ++index) {
        const ControlModulatorRef& modulator = source->modulators[index];
        const uint32 entry = modulation_.Acquire(modulator);
        entries[index] = entry;
        soundgraph::SoundGraphModulatorCell& cell = modulation.modulators[index];
        cell.parameter = entry != engine_audio_detail::InvalidModulatorEntry
                             ? modulator.Get()->parameter
                             : audio::DefaultControlParameter(audio::ControlParameterKind::Linear);
        const float value = modulation_.Settings().enabled && modulation_.Readable(entry)
                                ? modulation_.ValueOf(entry)
                                : 1.0f;
        platform::MemoryCopy(&cell.valueBits, &value, sizeof(value));
    }

    modulation.modulatorCount = source->modulatorCount;
    count = source->modulatorCount;
    for (uint32 index = 0; index < source->parameterCount; ++index) {
        modulation.parameters[index] = source->parameters[index];
    }

    modulation.parameterCount = source->parameterCount;
    return Acquired::Success(Move(made.Value()));
}

void AudioDeviceContext::ReleaseGraphModulators(const uint32* entries, uint32 count) noexcept {
    for (uint32 index = 0; index < count; ++index) {
        modulation_.Release(entries[index]);
    }
}

// 잡은 모듈레이터의 정규값을 칸에 쓴다(읽을 수 없거나 모듈레이션이 꺼졌으면 1 — 3.57.44절 f7c).
void AudioDeviceContext::UpdateGraphModulation() noexcept {
    const bool enabled = modulation_.Settings().enabled;
    for (ClipEntry& entry : clips_) {
        if (entry.graphModulatorCount == 0 || !entry.graphServices ||
            !entry.graphServices->modulation) {
            continue;
        }

        soundgraph::SoundGraphModulation& modulation = *entry.graphServices->modulation;
        for (uint32 index = 0; index < entry.graphModulatorCount; ++index) {
            const uint32 slot = entry.graphModulatorEntries[index];
            const float value =
                enabled && modulation_.Readable(slot) ? modulation_.ValueOf(slot) : 1.0f;
            uint32 bits = 0;
            platform::MemoryCopy(&bits, &value, sizeof(value));
            platform::AtomicStore<platform::MemoryOrder::Release>(
                &modulation.modulators[index].valueBits, bits);
        }
    }
}

void AudioDeviceContext::ApplyGraphWatchCommand(const ControlCommand& command) noexcept {
    if (command.type == ControlCommandType::UnwatchGraphOutput) {
        usize index = 0;
        while (index < graphWatches_.Size()) {
            if (graphWatches_[index].watch == command.graphWatch) {
                (void)graphWatches_.TryRemoveAt(index);
                continue;
            }

            ++index;
        }

        return;
    }

    // 게임 쪽이 그 재생의 지금 그래프(교체 명령까지 적용한 것)로 이름을 출력 번호로 풀었다. 끝난
    // 재생이면 다음 묶음에 끝을 알린다.
    const Record* record = FindRecord(command.handle);
    GraphWatch watch;
    watch.handle = command.handle;
    watch.watch = command.graphWatch;
    watch.output = command.graphInput;
    watch.ended = record == nullptr;
    if (!graphWatches_.TryPushBack(watch)) {
        Log::Warning(LogAudioSoundGraph,
                     "Sound graph output watch list is full; the watch gets no values");
        return;
    }

    // voice가 있으면 지금 인스턴스 칸을 켠다(없으면 clip 칸을 만들 때 켠다).
    if (record != nullptr && record->graphInstance != nullptr) {
        if (ClipEntry& entry = clips_[record->clip]; entry.graphServices) {
            BindGraphWatch(graphWatches_[graphWatches_.Size() - 1], *entry.graphServices,
                           record->graphInstance->Program(), false);
        }
    }
}

// 감시 칸을 program으로 켜고 trigger 기준값을 잡는다. freshCells면 아직 렌더 전인 새 칸(기준
// 0)이고, 아니면 이미 같은 칸·프로그램에 묶였을 때 기준값을 둔다. 출력 번호가 프로그램 밖이면
// 끝이다.
void AudioDeviceContext::BindGraphWatch(GraphWatch& watch, soundgraph::SoundGraphServices& services,
                                        const soundgraph::SoundGraphProgram& program,
                                        bool freshCells) noexcept {
    if (watch.ended) {
        return;
    }

    if (watch.output >= program.ValueOutputs().Size()) {
        watch.ended = true;
        watch.services = nullptr;
        return;
    }

    if (!freshCells && watch.services == &services && watch.program == &program) {
        return;
    }

    soundgraph::SoundGraphWatchCell& cell = services.watches[watch.output];
    platform::AtomicStore<platform::MemoryOrder::Release>(&cell.program, &program);
    watch.triggersSeen =
        freshCells ? 0 : platform::AtomicLoad<platform::MemoryOrder::Acquire>(&cell.triggers);
    watch.services = &services;
    watch.program = &program;
}

void AudioDeviceContext::BindGraphWatches(const Record& record,
                                          soundgraph::SoundGraphServices& services,
                                          const soundgraph::SoundGraphProgram& program,
                                          bool freshCells) noexcept {
    const PlaybackHandle handle{static_cast<uint32>(&record - records_.Data()), record.generation};
    for (GraphWatch& watch : graphWatches_) {
        if (watch.handle == handle) {
            BindGraphWatch(watch, services, program, freshCells);
        }
    }
}

void AudioDeviceContext::RemapGraphWatches(const Record& record,
                                           const soundgraph::SoundGraphProgram& from,
                                           const soundgraph::SoundGraphProgram& to) noexcept {
    const PlaybackHandle handle{static_cast<uint32>(&record - records_.Data()), record.generation};
    for (GraphWatch& watch : graphWatches_) {
        if (!(watch.handle == handle) || watch.ended) {
            continue;
        }

        // 같은 이름·형식의 값 출력으로 다시 잇는다(파라미터 캐시와 같은 규칙 — 3.57.10절). 칸은
        // 다음 묶기에서 새 프로그램으로 켠다.
        watch.program = nullptr;
        if (watch.output >= from.ValueOutputs().Size()) {
            watch.ended = true;
            continue;
        }

        const soundgraph::SoundGraphValueOutput& output = from.ValueOutputs()[watch.output];
        const uint32 found = to.FindValueOutput(output.name.View());
        if (found == soundgraph::NoSoundSlot || to.ValueOutputs()[found].type != output.type) {
            watch.ended = true;
            continue;
        }

        watch.output = found;
    }
}

// label이 비면 값만, 아니면 "label 값"이다(UE는 빈 label에도 공백을 남긴다 — 고침).
void AudioDeviceContext::DrainGraphLogs(ClipEntry& entry) noexcept {
    soundgraph::SoundGraphServices& services = *entry.graphServices;
    const uint64 playback = entry.graphPlaybackId;
    soundgraph::SoundGraphLogRecord record;
    while (soundgraph::TryPopSoundGraphLog(services, record)) {
        char storage[GraphLogMessageBytes];
        FixedStringBuilder message{Span<char>(storage)};
        if (record.label != nullptr && !record.label->text.IsEmpty()) {
            message.Append(record.label->text.View()).Append(" ");
        }

        switch (record.type) {
        case soundgraph::SoundPinType::Bool:
            message.Append(record.bits != 0 ? "true" : "false");
            break;
        case soundgraph::SoundPinType::Float: {
            float value = 0.0f;
            platform::MemoryCopy(&value, &record.bits, sizeof(value));
            message.AppendFormat("{}", value);
            break;
        }
        case soundgraph::SoundPinType::Int: {
            int32 value = 0;
            platform::MemoryCopy(&value, &record.bits, sizeof(value));
            message.AppendFormat("{}", value);
            break;
        }
        default:
            message.Append(record.text != nullptr ? record.text->text.View() : StringView());
            break;
        }

        Log::Info(LogSoundGraphDebug, "[{Playback}] {Message}", playback, message.View());
    }

    const uint64 dropped =
        platform::AtomicLoad<platform::MemoryOrder::Relaxed>(&services.logDropped);
    stats_.graphLogDropped += dropped - entry.graphLogDroppedSeen;
    entry.graphLogDroppedSeen = dropped;
    const uint64 unblended =
        platform::AtomicLoad<platform::MemoryOrder::Relaxed>(&services.waveTableUnblended);
    if (unblended != entry.graphWaveTableUnblendedSeen) {
        const uint64 added = unblended - entry.graphWaveTableUnblendedSeen;
        stats_.graphWaveTableUnblended += added;
        entry.graphWaveTableUnblendedSeen = unblended;
        if (!entry.graphWaveTableWarned) {
            entry.graphWaveTableWarned = true;
            Log::Warning(LogAudioSoundGraph,
                         "[{Playback}] Get WaveTable From Bank used the floor entry: the bank is "
                         "larger than the node buffer (add the bank to the graph's bank table, "
                         "later cases are counted in graphWaveTableUnblended)",
                         playback);
        }
    }
}

void AudioDeviceContext::FillGraphWatches(ControlBatch& batch) noexcept {
    usize index = 0;
    while (index < graphWatches_.Size()) {
        GraphWatch& watch = graphWatches_[index];
        GraphWatchRecord out;
        out.watch = watch.watch;
        const Record* record = watch.ended ? nullptr : FindRecord(watch.handle);
        if (record == nullptr) {
            out.ended = true;
            (void)batch.graphWatches.TryPushBack(out);
            (void)graphWatches_.TryRemoveAt(index);
            continue;
        }

        // voice를 잃었으면 다음 voice까지 값이 없다(마지막 값은 게임 쪽에 남는다 — 칸은 clip 칸과
        // 함께 놓이므로 묶음을 푼다).
        if (record->graphInstance == nullptr) {
            watch.services = nullptr;
            watch.program = nullptr;
        }

        if (watch.services != nullptr && watch.program != nullptr) {
            const soundgraph::SoundGraphWatchCell& cell = watch.services->watches[watch.output];
            out.hasValue = platform::AtomicLoad<platform::MemoryOrder::Acquire>(&cell.blocks) != 0;
            out.bits = platform::AtomicLoad<platform::MemoryOrder::Acquire>(&cell.bits);
            const uint64 total =
                platform::AtomicLoad<platform::MemoryOrder::Acquire>(&cell.triggers);
            out.triggers = static_cast<uint32>(total - watch.triggersSeen);
            watch.triggersSeen = total;
        }

        (void)batch.graphWatches.TryPushBack(out);
        ++index;
    }
}

} // namespace rocks
