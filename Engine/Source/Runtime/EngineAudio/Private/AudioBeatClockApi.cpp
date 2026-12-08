#include "AudioBeatState.h"
#include "ControlBatch.h"

#include <Core/Move.h>
#include <Platform/Clock.h>
#include <Platform/Memory.h>
#include <Platform/PlatformMath.h>

// 박자 시계 게임 쪽 API다(Docs/Design/AudioSystem 3.52.3절 AU10a2). 검증하고 게임 쪽 표에 id·콜백을
// 두며, 명령은 이번 프레임 묶음(current_)에 싣는다. 결과는 돌아온 묶음에서 모아(CollectBeatEvents)
// 재생 결과 다음에 전달한다(DeliverBeatEvents).
namespace rocks {

using engine_audio_detail::BeatClockSnapshot;
using engine_audio_detail::BeatControlCommand;
using engine_audio_detail::BeatControlCommandType;
using engine_audio_detail::BeatEventRecord;
using engine_audio_detail::BeatQuantizedKind;

namespace {

constexpr double BeatApiNanosecondsPerSecond = 1e9;
constexpr double BeatApiMillisecondsPerSecond = 1000.0;
// 묶음 하나가 싣는 명령 이벤트 여유다(대기 명령마다 단계 몇 개).
constexpr uint32 BeatCommandEventsPerCommand = 4;

uint32 NextGeneration(uint32 generation) noexcept {
    const uint32 next = generation + 1;
    return next == 0 ? 1u : next;
}

AudioSceneId OwnerScene(AudioSceneId scene) noexcept {
    return scene.IsValid() ? scene : AudioSceneId{EngineSceneIndex, EngineSceneEpoch};
}

bool ValidBoundary(const audio::BeatBoundary& boundary) noexcept {
    return platform::PlatformMath::IsFinite(boundary.multiplier) &&
           boundary.multiplier <= audio::MaxBeatMultiplier;
}

} // namespace

Result<void> AudioEngineSubsystem::StartBeatState() noexcept {
    if (beat_ != nullptr) {
        return Result<void>::Success();
    }

    auto made = UniquePtr<BeatState>::TryMake(allocator_, allocator_);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    beat_ = Move(made.Value());
    if (!beat_->delivering.TryReserve(MaxBeatEventsPerBatch +
                                      MaxBeatCommands * BeatCommandEventsPerCommand)) {
        beat_.Reset();
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    return Result<void>::Success();
}

Result<BeatClockId>
AudioEngineSubsystem::CreateBeatClock(AudioSceneId scene,
                                      const BeatClockSettings& settings) noexcept {
    using Created = Result<BeatClockId>;
    if (!accepting_) {
        return Created::Failure(ErrorCode::ShuttingDown);
    }

    if (control_ == nullptr || drained_ || current_ == nullptr || device_ == nullptr) {
        return Created::Failure(ErrorCode::NotReady);
    }

    if (scene.IsValid() && !IsLiveScene(scene)) {
        return Created::Failure(ErrorCode::NotFound);
    }

    const uint32 rate = device_->Mixer().Config().sampleRate;
    const double framesPerTick = audio::FramesPerTickOf(settings.tempo, rate);
    if (settings.name.ByteCount() > MaxBeatClockNameBytes || !(framesPerTick > 0.0)) {
        return Created::Failure(ErrorCode::InvalidArgument);
    }

    audio::BeatSignatureInfo info;
    if (auto built = audio::BuildBeatSignature(settings.signature, info); !built) {
        return Created::Failure(built.Error());
    }

    if (auto started = StartBeatState(); !started) {
        return Created::Failure(started.Error());
    }

    const AudioSceneId owner = OwnerScene(scene);
    uint32 free = MaxBeatClocks;
    for (uint32 slot = 0; slot < MaxBeatClocks; ++slot) {
        const BeatState::Clock& clock = beat_->clocks[slot];
        if (!clock.live) {
            free = free == MaxBeatClocks ? slot : free;
            continue;
        }

        if (!settings.name.IsEmpty() && clock.scene.index == owner.index &&
            clock.scene.epoch == owner.epoch &&
            StringView(clock.name, clock.nameBytes) == settings.name) {
            return Created::Failure(ErrorCode::AlreadyExists);
        }
    }

    if (free == MaxBeatClocks) {
        return Created::Failure(ErrorCode::CapacityExceeded);
    }

    BeatState::Clock& clock = beat_->clocks[free];
    const uint32 generation = NextGeneration(clock.generation);
    BeatControlCommand command;
    command.type = BeatControlCommandType::Create;
    command.clock = BeatClockId{free, generation};
    command.scene = owner.index;
    command.sceneEpoch = owner.epoch;
    command.runWhilePaused = settings.runWhilePaused;
    command.nameBytes = static_cast<uint32>(settings.name.ByteCount());
    if (command.nameBytes != 0) {
        platform::MemoryCopy(command.name, settings.name.Data(), command.nameBytes);
    }

    command.tempo = settings.tempo;
    command.signature = settings.signature;
    if (auto pushed = current_->beatCommands.TryPushBack(command); !pushed) {
        return Created::Failure(pushed.Error());
    }

    clock = BeatState::Clock{};
    clock.live = true;
    clock.generation = generation;
    clock.scene = owner;
    clock.nameBytes = static_cast<uint32>(settings.name.ByteCount());
    if (clock.nameBytes != 0) {
        platform::MemoryCopy(clock.name, settings.name.Data(), clock.nameBytes);
    }

    clock.framesPerTick = framesPerTick;
    clock.signature = settings.signature;
    return Created::Success(command.clock);
}

Result<void> AudioEngineSubsystem::ValidateBeatPlay(const BeatPlay& beat) const noexcept {
    if (!beat.clock.IsValid() || !ValidBoundary(beat.boundary)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 재생은 낡은 시계로 조용히 시작하지 않는다(NotFound).
    if (beat_ == nullptr || beat.clock.slot >= MaxBeatClocks ||
        !beat_->clocks[beat.clock.slot].live ||
        beat_->clocks[beat.clock.slot].generation != beat.clock.generation) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    return Result<void>::Success();
}

Result<BeatCommandId>
AudioEngineSubsystem::ReserveBeatCommand(BeatClockId clock, BeatCommandCallback callback) noexcept {
    uint32 free = MaxBeatCommands;
    for (uint32 slot = 0; slot < MaxBeatCommands && free == MaxBeatCommands; ++slot) {
        free = beat_->commands[slot].live ? free : slot;
    }

    if (free == MaxBeatCommands) {
        return Result<BeatCommandId>::Failure(ErrorCode::CapacityExceeded);
    }

    BeatState::Command& entry = beat_->commands[free];
    entry.live = true;
    entry.generation = NextGeneration(entry.generation);
    entry.clock = clock;
    entry.callback = Move(callback);
    return Result<BeatCommandId>::Success(BeatCommandId{free, entry.generation});
}

void AudioEngineSubsystem::ReleaseBeatCommand(BeatCommandId command) noexcept {
    if (beat_ != nullptr && command.slot < MaxBeatCommands && beat_->commands[command.slot].live &&
        beat_->commands[command.slot].generation == command.generation) {
        beat_->commands[command.slot].live = false;
        beat_->commands[command.slot].callback = BeatCommandCallback{};
    }
}

Result<void> AudioEngineSubsystem::SendBeatClockCommand(BeatClockId clock,
                                                        BeatControlCommandType type,
                                                        bool cancelPending) noexcept {
    if (!clock.IsValid()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (!accepting_) {
        return Result<void>::Failure(ErrorCode::ShuttingDown);
    }

    if (beat_ == nullptr || clock.slot >= MaxBeatClocks || !beat_->clocks[clock.slot].live ||
        beat_->clocks[clock.slot].generation != clock.generation) {
        return Result<void>::Success();
    }

    if (current_ == nullptr || drained_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    BeatControlCommand command;
    command.type = type;
    command.clock = clock;
    command.cancelPending = cancelPending;
    return current_->beatCommands.TryPushBack(command);
}

Result<void> AudioEngineSubsystem::DestroyBeatClock(BeatClockId clock) noexcept {
    if (auto sent = SendBeatClockCommand(clock, BeatControlCommandType::Destroy, false); !sent) {
        return sent;
    }

    if (beat_ != nullptr && clock.slot < MaxBeatClocks && beat_->clocks[clock.slot].live &&
        beat_->clocks[clock.slot].generation == clock.generation) {
        // 구독은 지금 끊는다. 대기 명령 콜백은 제어 쪽 Canceled를 받은 뒤 놓는다.
        for (BeatState::Subscription& subscription : beat_->subscriptions) {
            if (subscription.live && subscription.clock == clock) {
                subscription.live = false;
                subscription.callback = BeatMetronomeCallback{};
            }
        }

        beat_->clocks[clock.slot].live = false;
    }

    return Result<void>::Success();
}

Result<void> AudioEngineSubsystem::StartBeatClock(BeatClockId clock) noexcept {
    return SendBeatClockCommand(clock, BeatControlCommandType::Start, false);
}

Result<void> AudioEngineSubsystem::PauseBeatClock(BeatClockId clock) noexcept {
    return SendBeatClockCommand(clock, BeatControlCommandType::Pause, false);
}

Result<void> AudioEngineSubsystem::ResumeBeatClock(BeatClockId clock) noexcept {
    return SendBeatClockCommand(clock, BeatControlCommandType::Resume, false);
}

Result<void> AudioEngineSubsystem::StopBeatClock(BeatClockId clock, bool cancelPending) noexcept {
    return SendBeatClockCommand(clock, BeatControlCommandType::Stop, cancelPending);
}

Result<void> AudioEngineSubsystem::SetBeatClockTimeSignature(
    BeatClockId clock, const audio::BeatTimeSignature& signature) noexcept {
    audio::BeatSignatureInfo info;
    if (auto built = audio::BuildBeatSignature(signature, info); !built) {
        return built;
    }

    if (!clock.IsValid()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (beat_ == nullptr || clock.slot >= MaxBeatClocks || !beat_->clocks[clock.slot].live ||
        beat_->clocks[clock.slot].generation != clock.generation) {
        return Result<void>::Success();
    }

    if (current_ == nullptr || drained_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    BeatControlCommand command;
    command.type = BeatControlCommandType::SetSignature;
    command.clock = clock;
    command.signature = signature;
    return current_->beatCommands.TryPushBack(command);
}

Result<BeatCommandId> AudioEngineSubsystem::QueueBeatCommand(
    BeatClockId clock, BeatQuantizedKind kind, const audio::BeatBoundary& boundary,
    const audio::BeatTempo* tempo, BeatClockId other, BeatCommandCallback callback) noexcept {
    using Queued = Result<BeatCommandId>;
    if (!clock.IsValid() || !ValidBoundary(boundary) ||
        (kind == BeatQuantizedKind::StartOther && !other.IsValid())) {
        return Queued::Failure(ErrorCode::InvalidArgument);
    }

    if (!accepting_) {
        return Queued::Failure(ErrorCode::ShuttingDown);
    }

    if (tempo != nullptr && device_ != nullptr &&
        !(audio::FramesPerTickOf(*tempo, device_->Mixer().Config().sampleRate) > 0.0)) {
        return Queued::Failure(ErrorCode::InvalidArgument);
    }

    if (beat_ == nullptr || clock.slot >= MaxBeatClocks || !beat_->clocks[clock.slot].live ||
        beat_->clocks[clock.slot].generation != clock.generation) {
        return Queued::Success(BeatCommandId{});
    }

    if (current_ == nullptr || drained_) {
        return Queued::Failure(ErrorCode::NotReady);
    }

    uint32 free = MaxBeatCommands;
    for (uint32 slot = 0; slot < MaxBeatCommands && free == MaxBeatCommands; ++slot) {
        free = beat_->commands[slot].live ? free : slot;
    }

    if (free == MaxBeatCommands) {
        return Queued::Failure(ErrorCode::CapacityExceeded);
    }

    BeatState::Command& entry = beat_->commands[free];
    const BeatCommandId id{free, NextGeneration(entry.generation)};
    BeatControlCommand command;
    command.type = BeatControlCommandType::Quantized;
    command.clock = clock;
    command.command = id;
    command.quantized = kind;
    command.boundary = boundary;
    command.other = other;
    if (tempo != nullptr) {
        command.tempo = *tempo;
    }

    if (auto pushed = current_->beatCommands.TryPushBack(command); !pushed) {
        return Queued::Failure(pushed.Error());
    }

    entry.live = true;
    entry.generation = id.generation;
    entry.clock = clock;
    entry.callback = Move(callback);
    return Queued::Success(id);
}

Result<BeatCommandId>
AudioEngineSubsystem::SetBeatClockTempo(BeatClockId clock, const audio::BeatTempo& tempo,
                                        const audio::BeatBoundary& boundary,
                                        BeatCommandCallback callback) noexcept {
    return QueueBeatCommand(clock, BeatQuantizedKind::TempoChange, boundary, &tempo, BeatClockId{},
                            Move(callback));
}

Result<BeatCommandId> AudioEngineSubsystem::ResetBeatClockTransport(
    BeatClockId clock, const audio::BeatBoundary& boundary, BeatCommandCallback callback) noexcept {
    return QueueBeatCommand(clock, BeatQuantizedKind::TransportReset, boundary, nullptr,
                            BeatClockId{}, Move(callback));
}

Result<BeatCommandId>
AudioEngineSubsystem::StartOtherBeatClock(BeatClockId clock, BeatClockId other,
                                          const audio::BeatBoundary& boundary,
                                          BeatCommandCallback callback) noexcept {
    return QueueBeatCommand(clock, BeatQuantizedKind::StartOther, boundary, nullptr, other,
                            Move(callback));
}

Result<BeatCommandId> AudioEngineSubsystem::NotifyAtBeat(BeatClockId clock,
                                                         const audio::BeatBoundary& boundary,
                                                         BeatCommandCallback callback) noexcept {
    return QueueBeatCommand(clock, BeatQuantizedKind::Notify, boundary, nullptr, BeatClockId{},
                            Move(callback));
}

Result<BeatSubscriptionId>
AudioEngineSubsystem::SubscribeBeatClock(BeatClockId clock, uint32 durationMask,
                                         const BeatOffset& anticipation,
                                         BeatMetronomeCallback callback) noexcept {
    using Subscribed = Result<BeatSubscriptionId>;
    const uint32 validMask = (1u << audio::BeatQuantizationCount) - 1;
    if (!clock.IsValid() || durationMask == 0 || (durationMask & ~validMask) != 0 ||
        !(anticipation.milliseconds >= 0.0) ||
        !platform::PlatformMath::IsFinite(anticipation.milliseconds)) {
        return Subscribed::Failure(ErrorCode::InvalidArgument);
    }

    if (!accepting_) {
        return Subscribed::Failure(ErrorCode::ShuttingDown);
    }

    if (beat_ == nullptr || clock.slot >= MaxBeatClocks || !beat_->clocks[clock.slot].live ||
        beat_->clocks[clock.slot].generation != clock.generation) {
        return Subscribed::Success(BeatSubscriptionId{});
    }

    if (current_ == nullptr || drained_) {
        return Subscribed::Failure(ErrorCode::NotReady);
    }

    uint32 free = MaxBeatSubscriptions;
    for (uint32 slot = 0; slot < MaxBeatSubscriptions && free == MaxBeatSubscriptions; ++slot) {
        free = beat_->subscriptions[slot].live ? free : slot;
    }

    if (free == MaxBeatSubscriptions) {
        return Subscribed::Failure(ErrorCode::CapacityExceeded);
    }

    BeatState::Subscription& entry = beat_->subscriptions[free];
    const BeatSubscriptionId id{free, NextGeneration(entry.generation)};
    BeatControlCommand command;
    command.type = BeatControlCommandType::Subscribe;
    command.clock = clock;
    command.subscription = id;
    command.durationMask = durationMask;
    command.anticipation = anticipation;
    if (auto pushed = current_->beatCommands.TryPushBack(command); !pushed) {
        return Subscribed::Failure(pushed.Error());
    }

    entry.live = true;
    entry.generation = id.generation;
    entry.clock = clock;
    entry.callback = Move(callback);
    return Subscribed::Success(id);
}

void AudioEngineSubsystem::UnsubscribeBeatClock(BeatSubscriptionId subscription) noexcept {
    if (beat_ == nullptr || !subscription.IsValid() || subscription.slot >= MaxBeatSubscriptions) {
        return;
    }

    BeatState::Subscription& entry = beat_->subscriptions[subscription.slot];
    if (!entry.live || entry.generation != subscription.generation) {
        return;
    }

    entry.live = false;
    entry.callback = BeatMetronomeCallback{};
    if (current_ != nullptr && !drained_) {
        BeatControlCommand command;
        command.type = BeatControlCommandType::Unsubscribe;
        command.subscription = subscription;
        (void)current_->beatCommands.TryPushBack(command);
    }
}

Result<BeatClockId> AudioEngineSubsystem::FindBeatClock(AudioSceneId scene,
                                                        StringView name) const noexcept {
    if (beat_ != nullptr && !name.IsEmpty()) {
        const AudioSceneId owner = OwnerScene(scene);
        for (uint32 slot = 0; slot < MaxBeatClocks; ++slot) {
            const BeatState::Clock& clock = beat_->clocks[slot];
            if (clock.live && clock.scene.index == owner.index &&
                clock.scene.epoch == owner.epoch &&
                StringView(clock.name, clock.nameBytes) == name) {
                return Result<BeatClockId>::Success(BeatClockId{slot, clock.generation});
            }
        }
    }

    return Result<BeatClockId>::Failure(ErrorCode::NotFound);
}

Result<BeatClockInfo> AudioEngineSubsystem::BeatClockInfoOf(BeatClockId clock) const noexcept {
    if (!clock.IsValid()) {
        return Result<BeatClockInfo>::Failure(ErrorCode::InvalidArgument);
    }

    if (beat_ == nullptr || clock.slot >= MaxBeatClocks || !beat_->clocks[clock.slot].live ||
        beat_->clocks[clock.slot].generation != clock.generation) {
        return Result<BeatClockInfo>::Failure(ErrorCode::NotFound);
    }

    const BeatState::Clock& entry = beat_->clocks[clock.slot];
    if (entry.haveSnapshot) {
        return Result<BeatClockInfo>::Success(entry.snapshot.info);
    }

    BeatClockInfo info;
    info.framesPerTick = entry.framesPerTick;
    info.signature = entry.signature;
    return Result<BeatClockInfo>::Success(info);
}

Result<double>
AudioEngineSubsystem::BeatDurationSeconds(BeatClockId clock,
                                          audio::BeatQuantization quantization) const noexcept {
    auto info = BeatClockInfoOf(clock);
    if (!info) {
        return Result<double>::Failure(info.Error());
    }

    audio::BeatSignatureInfo signature;
    if (auto built = audio::BuildBeatSignature(info.Value().signature, signature); !built) {
        return Result<double>::Failure(built.Error());
    }

    const uint32 rate = device_ != nullptr ? device_->Mixer().Config().sampleRate : 0;
    if (rate == 0) {
        return Result<double>::Failure(ErrorCode::NotReady);
    }

    return Result<double>::Success(audio::BeatQuantizationTicks(signature, quantization) *
                                   info.Value().framesPerTick / static_cast<double>(rate));
}

Result<float> AudioEngineSubsystem::BeatPhase(BeatClockId clock,
                                              audio::BeatQuantization quantization,
                                              float phaseOffset, double msOffset) const noexcept {
    if (quantization == audio::BeatQuantization::None) {
        return Result<float>::Failure(ErrorCode::InvalidArgument);
    }

    auto info = BeatClockInfoOf(clock);
    if (!info) {
        return Result<float>::Failure(info.Error());
    }

    audio::BeatSignatureInfo signature;
    if (auto built = audio::BuildBeatSignature(info.Value().signature, signature); !built) {
        return Result<float>::Failure(built.Error());
    }

    const BeatClockInfo& value = info.Value();
    const double length = audio::BeatQuantizationTicks(signature, quantization);
    const uint32 rate = device_ != nullptr ? device_->Mixer().Config().sampleRate : 0;
    if (!(length > 0.0) || !(value.framesPerTick > 0.0) || rate == 0) {
        return Result<float>::Failure(ErrorCode::NotReady);
    }

    // 들리는 추정 tick에 묶음 뒤 지난 게임 시간과 msOffset을 tick으로 더한다(실행 중일 때만).
    double ticks = value.audibleTicks - value.anchorTicks;
    if (value.state == BeatClockRunState::Running) {
        const BeatState::Clock& entry = beat_->clocks[clock.slot];
        // 외삽 기준은 제어 쪽이 frame을 읽은 시각이다(Thread 제어의 반환 지연을 빼지 않게).
        const uint64 now = platform::MonotonicNanoseconds();
        const uint64 base = entry.snapshot.controlNanoseconds;
        const double seconds = entry.haveSnapshot && now > base
                                   ? static_cast<double>(now - base) / BeatApiNanosecondsPerSecond
                                   : 0.0;
        ticks += (seconds + msOffset / BeatApiMillisecondsPerSecond) * static_cast<double>(rate) /
                 value.framesPerTick;
    }

    double phase = ticks / length + static_cast<double>(phaseOffset);
    if (quantization == audio::BeatQuantization::Beat && signature.pulseCount != 0) {
        // 복합 박자의 Beat는 pulse 격자 안 위치다.
        phase = static_cast<double>(audio::BeatTransportAt(signature, ticks).beatFraction) +
                static_cast<double>(phaseOffset);
    }

    phase -= platform::PlatformMath::Floor(phase);
    return Result<float>::Success(static_cast<float>(phase));
}

Result<void> AudioEngineSubsystem::DescribeBeatClocks(StringBuilderBase& out) const noexcept {
    uint32 live = 0;
    if (beat_ != nullptr) {
        for (uint32 slot = 0; slot < MaxBeatClocks; ++slot) {
            const BeatState::Clock& clock = beat_->clocks[slot];
            if (!clock.live) {
                continue;
            }

            ++live;
            const BeatClockInfo info = clock.haveSnapshot ? clock.snapshot.info : BeatClockInfo{};
            const char* state = info.state == BeatClockRunState::Running  ? "running"
                                : info.state == BeatClockRunState::Paused ? "paused"
                                                                          : "stopped";
            (void)out.TryAppendFormat(
                "beatclock {}:{} name={} state={} bpm={} signature={}/{} bar={} beat={} "
                "seconds={}\n",
                slot, clock.generation, StringView(clock.name, clock.nameBytes), StringView(state),
                info.beatsPerMinute, info.signature.beats,
                static_cast<uint32>(32.0 / audio::BeatNoteTicks(info.signature.beatType)),
                info.renderTransport.bars, info.renderTransport.beat, info.secondsSinceStart);
        }
    }

    uint32 pending = 0;
    if (beat_ != nullptr) {
        for (const BeatState::Command& command : beat_->commands) {
            pending += command.live ? 1u : 0u;
        }
    }

    return out.TryAppendFormat("{} beat clocks, {} pending beat commands\n", live, pending);
}

void AudioEngineSubsystem::CollectBeatEvents(ControlBatch& batch) noexcept {
    if (beat_ == nullptr) {
        return;
    }

    for (const BeatEventRecord& record : batch.beatEvents) {
        (void)beat_->delivering.TryPushBack(record);
    }

    const uint64 now = platform::MonotonicNanoseconds();
    for (uint32 slot = 0; slot < MaxBeatClocks; ++slot) {
        BeatState::Clock& clock = beat_->clocks[slot];
        const BeatClockSnapshot& snapshot = batch.beatClocks[slot];
        if (clock.live && snapshot.live && snapshot.id.generation == clock.generation) {
            clock.snapshot = snapshot;
            clock.haveSnapshot = true;
            clock.snapshotNanoseconds = now;
        }
    }
}

void AudioEngineSubsystem::DeliverBeatEvents() noexcept {
    if (beat_ == nullptr) {
        return;
    }

    // 전달 목록은 묶음 수거 때만 채운다(콜백이 박자 API를 불러도 이 목록은 바뀌지 않는다).
    for (const BeatEventRecord& record : beat_->delivering) {
        if (record.metronome) {
            const uint32 slot = record.tick.subscription.slot;
            if (slot < MaxBeatSubscriptions && beat_->subscriptions[slot].live &&
                beat_->subscriptions[slot].generation == record.tick.subscription.generation &&
                beat_->subscriptions[slot].callback) {
                beat_->subscriptions[slot].callback(record.tick);
            }

            continue;
        }

        const uint32 slot = record.command.command.slot;
        if (slot >= MaxBeatCommands || !beat_->commands[slot].live ||
            beat_->commands[slot].generation != record.command.command.generation) {
            continue;
        }

        const BeatCommandEventKind kind = record.command.kind;
        const bool terminal = kind == BeatCommandEventKind::Started ||
                              kind == BeatCommandEventKind::Canceled ||
                              kind == BeatCommandEventKind::FailedToQueue;
        if (terminal) {
            // 끝 단계는 칸을 먼저 놓고 부른다(콜백이 새 명령을 내도 칸이 있게).
            BeatCommandCallback callback = Move(beat_->commands[slot].callback);
            beat_->commands[slot].live = false;
            if (callback) {
                callback(record.command);
            }
        } else if (beat_->commands[slot].callback) {
            beat_->commands[slot].callback(record.command);
        }
    }

    beat_->delivering.Clear();
}

void AudioEngineSubsystem::RemoveBeatClocksOf(AudioSceneId scene) noexcept {
    if (beat_ == nullptr) {
        return;
    }

    // 콜백은 이 자리에서 끊는다(재생과 같다 — 3.35.4절). 제어 쪽은 RemoveScene이 지운다.
    for (BeatState::Clock& clock : beat_->clocks) {
        if (!clock.live || clock.scene.index != scene.index || clock.scene.epoch != scene.epoch) {
            continue;
        }

        const BeatClockId id{static_cast<uint32>(&clock - beat_->clocks), clock.generation};
        for (BeatState::Command& command : beat_->commands) {
            if (command.live && command.clock == id) {
                command.live = false;
                command.callback = BeatCommandCallback{};
            }
        }

        for (BeatState::Subscription& subscription : beat_->subscriptions) {
            if (subscription.live && subscription.clock == id) {
                subscription.live = false;
                subscription.callback = BeatMetronomeCallback{};
            }
        }

        clock.live = false;
    }
}

} // namespace rocks
