#include <EngineAudio/AudioEngineSubsystem.h>

#include "ControlBatch.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Platform/Memory.h>

// SoundGraph 출력 감시의 게임 쪽이다(Docs/Design/AudioSystem 3.57.44절 f7a1b). 이름은 재생의 지금
// 그래프로 값 출력 번호로 풀어 보내고, 제어 쪽이 묶음마다 돌려준 마지막 값·trigger 수를 표에 둔다.
namespace rocks {

namespace {

inline constexpr LogCategory LogAudioGraphWatch{"AudioGraphWatch"};

// 감시할 수 있는 값 출력 형식이다(String·배열·Clip은 아니다).
bool IsWatchableGraphOutput(soundgraph::SoundPinType type) noexcept {
    return type == soundgraph::SoundPinType::Float || type == soundgraph::SoundPinType::Int ||
           type == soundgraph::SoundPinType::Bool || type == soundgraph::SoundPinType::Time ||
           type == soundgraph::SoundPinType::Trigger;
}

// 감시 칸 64비트 표현을 그 형식 값으로 푼다(SoundGraphWatchCell.bits — Trigger는 값 없음).
soundgraph::SoundValue DecodeGraphWatchBits(soundgraph::SoundPinType type, uint64 bits) noexcept {
    switch (type) {
    case soundgraph::SoundPinType::Float: {
        float value = 0.0f;
        platform::MemoryCopy(&value, &bits, sizeof(value));
        return soundgraph::SoundValue::Float(value);
    }
    case soundgraph::SoundPinType::Int: {
        int32 value = 0;
        platform::MemoryCopy(&value, &bits, sizeof(value));
        return soundgraph::SoundValue::Int(value);
    }
    case soundgraph::SoundPinType::Bool:
        return soundgraph::SoundValue::Bool(bits != 0);
    case soundgraph::SoundPinType::Time: {
        double value = 0.0;
        platform::MemoryCopy(&value, &bits, sizeof(value));
        return soundgraph::SoundValue::Time(value);
    }
    default:
        return soundgraph::SoundValue::Of(type);
    }
}

} // namespace

Result<GraphOutputWatch> AudioEngineSubsystem::WatchGraphOutput(PlaybackHandle handle,
                                                                StringView name) noexcept {
    using Watched = Result<GraphOutputWatch>;
    if (!handle.IsValid()) {
        return Watched::Failure(ErrorCode::InvalidArgument);
    }

    const GamePlayback* playback = FindLive(handle);
    if (playback == nullptr || playback->status == PlaybackStatus::Ignored ||
        playback->status == PlaybackStatus::Finished || drained_ || !playback->graph) {
        return Watched::Failure(ErrorCode::NotFound);
    }

    const uint32 output = playback->graph->FindValueOutput(name);
    if (output == soundgraph::NoSoundSlot) {
        return Watched::Failure(ErrorCode::NotFound);
    }

    const soundgraph::SoundPinType type = playback->graph->ValueOutputs()[output].type;
    if (!IsWatchableGraphOutput(type)) {
        return Watched::Failure(ErrorCode::Unsupported);
    }

    auto slot = static_cast<uint32>(graphWatches_.Size());
    for (uint32 index = 0; index < graphWatches_.Size(); ++index) {
        if (!graphWatches_[index].live) {
            slot = index;
            break;
        }
    }

    if (slot == graphWatches_.Size()) {
        if (slot >= MaxGraphOutputWatches) {
            return Watched::Failure(ErrorCode::CapacityExceeded);
        }

        if (!graphWatches_.TryPushBack(GameGraphWatch{})) {
            return Watched::Failure(ErrorCode::OutOfMemory);
        }
    }

    GameGraphWatch& entry = graphWatches_[slot];
    const GraphOutputWatch watch{slot, entry.generation};
    ControlCommand command;
    command.type = ControlCommandType::WatchGraphOutput;
    command.handle = handle;
    command.graphInput = output;
    command.graphProgram = playback->graph.Get();
    command.graphWatch = watch;
    if (!current_->commands.TryPushBack(Move(command))) {
        return Watched::Failure(ErrorCode::OutOfMemory);
    }

    entry.live = true;
    entry.type = type;
    entry.reading = GraphOutputReading{};
    entry.reading.value = soundgraph::SoundValue::Of(type);
    return Watched::Success(watch);
}

void AudioEngineSubsystem::UnwatchGraphOutput(GraphOutputWatch watch) noexcept {
    GameGraphWatch* entry = FindGraphWatch(watch);
    if (entry == nullptr) {
        return;
    }

    entry->live = false;
    entry->generation = entry->generation + 1 != 0 ? entry->generation + 1 : 1;
    if (drained_ || current_ == nullptr) {
        return;
    }

    ControlCommand command;
    command.type = ControlCommandType::UnwatchGraphOutput;
    command.graphWatch = watch;
    if (!current_->commands.TryPushBack(Move(command))) {
        // 제어 쪽 감시는 재생이 끝날 때까지 남는다(돌려준 값은 낡은 generation이라 버린다).
        Log::Warning(LogAudioGraphWatch,
                     "Sound graph output unwatch could not be queued; the control side keeps "
                     "the watch until the playback ends");
    }
}

Result<GraphOutputReading>
AudioEngineSubsystem::GraphOutputWatchValue(GraphOutputWatch watch) const noexcept {
    const GameGraphWatch* entry = FindGraphWatch(watch);
    if (entry == nullptr) {
        return Result<GraphOutputReading>::Failure(ErrorCode::InvalidArgument);
    }

    return Result<GraphOutputReading>::Success(entry->reading);
}

AudioEngineSubsystem::GameGraphWatch*
AudioEngineSubsystem::FindGraphWatch(GraphOutputWatch watch) noexcept {
    if (!watch.IsValid() || watch.slot >= graphWatches_.Size()) {
        return nullptr;
    }

    GameGraphWatch& entry = graphWatches_[watch.slot];
    return entry.live && entry.generation == watch.generation ? &entry : nullptr;
}

const AudioEngineSubsystem::GameGraphWatch*
AudioEngineSubsystem::FindGraphWatch(GraphOutputWatch watch) const noexcept {
    if (!watch.IsValid() || watch.slot >= graphWatches_.Size()) {
        return nullptr;
    }

    const GameGraphWatch& entry = graphWatches_[watch.slot];
    return entry.live && entry.generation == watch.generation ? &entry : nullptr;
}

void AudioEngineSubsystem::ResetGraphWatchTriggers() noexcept {
    for (GameGraphWatch& entry : graphWatches_) {
        entry.reading.triggers = 0;
    }
}

void AudioEngineSubsystem::CollectGraphWatches(const ControlBatch& batch) noexcept {
    for (const GraphWatchRecord& record : batch.graphWatches) {
        GameGraphWatch* entry = FindGraphWatch(record.watch);
        if (entry == nullptr) {
            continue;
        }

        if (record.ended) {
            entry->reading.active = false;
            continue;
        }

        if (record.hasValue) {
            entry->reading.hasValue = true;
            if (entry->type != soundgraph::SoundPinType::Trigger) {
                entry->reading.value = DecodeGraphWatchBits(entry->type, record.bits);
            }
        }

        entry->reading.triggers += record.triggers;
    }
}

} // namespace rocks
