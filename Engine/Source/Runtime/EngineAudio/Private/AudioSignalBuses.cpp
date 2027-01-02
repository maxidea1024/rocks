#include "AudioDeviceContext.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>

// 엔진 신호 버스다(Docs/Design/AudioSystem 3.54.4절 AU10c3): 키마다 믹서 칸 하나(참조 수 — send를
// 가진 재생·원본 clip·follower·수동 시작), 재생 신호 send 해석과 라우팅, 신호 버스 원본 clip, 수동
// 시작·멈춤·재생 단위 send 명령, envelope follower hook.
namespace rocks {

namespace {

inline constexpr LogCategory LogAudioSignalBuses{"AudioSignalBuses"};

audio::AudioSignalFollowerSettings
FollowerSettings(audio::AudioSignalBusHandle bus,
                 const ControlEnvelopeFollowerValue& follower) noexcept {
    audio::AudioSignalFollowerSettings settings;
    settings.bus = bus;
    settings.attackSeconds = follower.attackSeconds;
    settings.releaseSeconds = follower.releaseSeconds;
    settings.gain = follower.gain;
    return settings;
}

} // namespace

uint32 AudioDeviceContext::FindSignalBusEntry(uint64 key) const noexcept {
    for (uint32 index = 0; index < signalBuses_.Size(); ++index) {
        if (signalBuses_[index].key == key && signalBuses_[index].refs != 0) {
            return index;
        }
    }

    return NoSignalBus;
}

uint32 AudioDeviceContext::AcquireSignalBusEntry(const SignalBusTarget& target) noexcept {
    if (!target.IsValid()) {
        return NoSignalBus;
    }

    const uint32 found = FindSignalBusEntry(target.key);
    if (found != NoSignalBus) {
        SignalBusEntry& entry = signalBuses_[found];
        // 채널은 처음 든 값을 둔다(UE ensure만 — 3.54.4절). 다르면 원인을 남긴다.
        if (entry.channels != target.channels) {
            ++signalBusChannelMismatches_;
            Log::Warning(
                LogAudioSignalBuses,
                "Signal bus {Key} was requested with {Requested} channels but keeps its first "
                "{Channels} channels",
                target.key, target.channels, entry.channels);
        }

        if (entry.asset.IsNull()) {
            entry.asset = target.asset;
        }

        ++entry.refs;
        return found;
    }

    for (uint32 index = 0; index < signalBuses_.Size(); ++index) {
        SignalBusEntry& entry = signalBuses_[index];
        if (entry.refs != 0) {
            continue;
        }

        auto handle = mixer_.AcquireSignalBus(target.channels);
        if (!handle) {
            break;
        }

        entry = SignalBusEntry{};
        entry.key = target.key;
        entry.channels = target.channels;
        entry.asset = target.asset;
        entry.handle = handle.Value();
        entry.refs = 1;
        return index;
    }

    ++signalBusDropped_;
    Log::Warning(LogAudioSignalBuses, "No free signal bus slot for {Key}; its sends are dropped",
                 target.key);
    return NoSignalBus;
}

void AudioDeviceContext::ReleaseSignalBusEntry(uint32 index) noexcept {
    if (index >= signalBuses_.Size() || signalBuses_[index].refs == 0) {
        return;
    }

    SignalBusEntry& entry = signalBuses_[index];
    if (--entry.refs != 0) {
        return;
    }

    // 원본 clip·follower는 그 전에 놓았다(참조를 쥐므로). 믹서가 놓지 못하면 계약 위반이다.
    const bool released = mixer_.ReleaseSignalBus(entry.handle).IsOk();
    ROCKS_ASSERT(released);
    (void)released;
    entry = SignalBusEntry{};
}

void AudioDeviceContext::ResolveRecordSignalSends(Record& record) noexcept {
    const SoundPlayable& playable = *record.sound.Get();
    SignalBusSendValue values[MaxSoundSignalBusSends];
    uint32 count = 0;
    bool merged[MaxSoundSignalBusSends] = {};
    for (uint32 index = 0; index < playable.signalBusSendCount; ++index) {
        values[count] = playable.signalBusSends[index];
        // 재생 단위 send는 같은 대상·지점이면 level만 바꾼다(UE FActiveSound::GetBusSends — AS
        // 752–780).
        for (uint32 override = 0; override < record.signalOverrideCount; ++override) {
            const PlaySignalBusSend& wanted = record.signalOverrides[override];
            if (wanted.bus.key == values[count].bus.key && wanted.stage == values[count].stage) {
                values[count].levelMethod = MixBusSendLevelMethod::Constant;
                values[count].level = math::Clamp(wanted.level, 0.0f, 1.0f);
                merged[override] = true;
            }
        }

        ++count;
    }

    uint64 dropped = 0;
    for (uint32 override = 0; override < record.signalOverrideCount; ++override) {
        if (merged[override]) {
            continue;
        }

        if (count >= MaxSoundSignalBusSends) {
            ++dropped;
            continue;
        }

        SignalBusSendValue& value = values[count++];
        value = SignalBusSendValue{};
        value.bus = record.signalOverrides[override].bus;
        value.stage = record.signalOverrides[override].stage;
        value.level = math::Clamp(record.signalOverrides[override].level, 0.0f, 1.0f);
    }

    if (dropped != 0) {
        signalBusDropped_ += dropped;
        Log::Warning(LogAudioSignalBuses,
                     "A playback has more than {Max} signal bus sends; {Count} are dropped",
                     MaxSoundSignalBusSends, dropped);
    }

    // 새 칸을 잡은 뒤 옛 것을 놓는다(같은 버스가 0을 거쳐 비지 않게).
    uint32 buses[MaxSoundSignalBusSends] = {};
    for (uint32 index = 0; index < count; ++index) {
        buses[index] = AcquireSignalBusEntry(values[index].bus);
    }

    ReleaseRecordSignalSends(record);
    record.signalSendCount = count;
    for (uint32 index = 0; index < count; ++index) {
        record.signalSends[index] = values[index];
        record.signalSendBuses[index] = buses[index];
    }
}

void AudioDeviceContext::ReleaseRecordSignalSends(Record& record) noexcept {
    for (uint32 index = 0; index < record.signalSendCount; ++index) {
        ReleaseSignalBusEntry(record.signalSendBuses[index]);
        record.signalSendBuses[index] = NoSignalBus;
    }

    record.signalSendCount = 0;
}

void AudioDeviceContext::AddSignalSends(const Record& record, audio::AudioVoiceRoute& route,
                                        float distance) noexcept {
    route.signalSendCount = 0;
    const bool enabled = record.sound.Get()->enableSignalBusSends;
    for (uint32 index = 0; index < record.signalSendCount; ++index) {
        const uint32 bus = record.signalSendBuses[index];
        if (bus == NoSignalBus || route.signalSendCount >= audio::MaxSignalBusSends) {
            continue;
        }

        const SignalBusSendValue& value = record.signalSends[index];
        // 같은 버스·지점이 둘이면(대상 해석이 겹침) 앞의 것을 둔다(믹서는 둘을 거부한다).
        bool duplicate = false;
        for (uint32 earlier = 0; earlier < route.signalSendCount; ++earlier) {
            duplicate = duplicate || (route.signalSends[earlier].bus == signalBuses_[bus].handle &&
                                      route.signalSends[earlier].stage == value.stage);
        }

        if (duplicate) {
            continue;
        }

        audio::AudioSignalSend& send = route.signalSends[route.signalSendCount++];
        send.bus = signalBuses_[bus].handle;
        send.stage = value.stage;
        // 끄면 level 0이다(send는 남는다 — UE MS 705–712, SV 427–437).
        send.level = enabled ? EvaluateSignalBusSendLevel(value, distance) : 0.0f;
        send.lowPassEnabled = value.lowPassEnabled;
        send.lowPassCutoffHz = value.lowPassHz;
        send.highPassEnabled = value.highPassEnabled;
        send.highPassCutoffHz = value.highPassHz;
    }
}

Result<uint32> AudioDeviceContext::AcquireSignalClip(const SoundPlayable& playable,
                                                     uint32 startFrame) noexcept {
    using Acquired = Result<uint32>;
    const uint32 bus = AcquireSignalBusEntry(playable.signalBus);
    if (bus == NoSignalBus) {
        return Acquired::Failure(ErrorCode::CapacityExceeded);
    }

    usize freeEntry = clips_.Size();
    for (usize index = 0; index < clips_.Size(); ++index) {
        if (!clips_[index].registered && !clips_[index].draining) {
            freeEntry = index;
            break;
        }
    }

    // 빈 항목이 없으면 용량 안에서 늘린다(PCM clip과 같은 표 — 미리 잡은 용량이라 할당하지 않는다).
    if (freeEntry == clips_.Size() &&
        (clips_.Size() >= clips_.Capacity() || !clips_.TryPushBack(ClipEntry{}))) {
        Log::Warning(LogAudioSignalBuses, "Signal bus {Key} source has no free clip entry",
                     playable.signalBus.key);
        ReleaseSignalBusEntry(bus);
        return Acquired::Failure(ErrorCode::CapacityExceeded);
    }

    // 남은 frame(무한이면 0)으로 연다 — voice를 잃었다 되찾으면 남은 길이부터다(3.54.4절).
    audio::AudioSignalClipDesc desc;
    desc.bus = signalBuses_[bus].handle;
    desc.channelCount = playable.signalChannels;
    desc.frameCount =
        playable.looping
            ? 0u
            : (startFrame < playable.FrameCount() ? playable.FrameCount() - startFrame : 1u);
    auto registered = mixer_.RegisterSignalClip(desc);
    if (!registered) {
        Log::Warning(LogAudioSignalBuses,
                     "Signal bus {Key} source could not register its clip: {Error}",
                     playable.signalBus.key, ErrorCodeName(registered.Error()));
        ReleaseSignalBusEntry(bus);
        return Acquired::Failure(registered.Error());
    }

    ClipEntry& entry = clips_[freeEntry];
    entry = ClipEntry{};
    entry.id = registered.Value();
    entry.registered = true;
    entry.users = 1;
    entry.signalBus = bus;
    return Acquired::Success(static_cast<uint32>(freeEntry));
}

void AudioDeviceContext::ApplySignalBusCommand(const ControlCommand& command,
                                               ControlBatch& batch) noexcept {
    switch (command.type) {
    case ControlCommandType::StartSignalBus: {
        // 수동 시작은 참조 하나를 잡는다(이미 수동이면 아무 일 없음 — UE SUB 43–46).
        const uint32 found = FindSignalBusEntry(command.signalBus.key);
        if (found != NoSignalBus && signalBuses_[found].manual) {
            return;
        }

        const uint32 entry = AcquireSignalBusEntry(command.signalBus);
        if (entry != NoSignalBus) {
            signalBuses_[entry].manual = true;
        }

        return;
    }
    case ControlCommandType::StopSignalBus: {
        const uint32 entry = FindSignalBusEntry(command.signalBus.key);
        if (entry == NoSignalBus || !signalBuses_[entry].manual) {
            return;
        }

        // 이 버스를 읽는 원본 재생은 끝난다(UE SM 1836–1846 — Rocks는 짧은 정지 fade).
        for (uint32 slot = 0; slot < records_.Size(); ++slot) {
            Record& record = records_[slot];
            if (record.state == RecordState::Inactive || !record.sound.Get()->signalSource ||
                record.sound.Get()->signalBus.key != command.signalBus.key) {
                continue;
            }

            if (record.state == RecordState::Voiceless || record.state == RecordState::Virtual ||
                record.state == RecordState::BeatPending) {
                EndWithoutVoice(slot, PlaybackEndReason::Stopped, batch);
            } else {
                RequestStop(record, command.fadeFrames, PlaybackEndReason::Stopped,
                            audio::AudioStopTail::Play);
            }
        }

        signalBuses_[entry].manual = false;
        ReleaseSignalBusEntry(entry);
        return;
    }
    case ControlCommandType::SetSignalBusSend: {
        Record* record = FindRecord(command.handle);
        if (record == nullptr || command.signalSendCount == 0) {
            return;
        }

        const PlaySignalBusSend& wanted = command.signalSends[0];
        bool updated = false;
        for (uint32 index = 0; index < record->signalOverrideCount; ++index) {
            PlaySignalBusSend& existing = record->signalOverrides[index];
            if (existing.bus.key == wanted.bus.key && existing.stage == wanted.stage) {
                existing.level = wanted.level;
                updated = true;
            }
        }

        if (!updated) {
            if (record->signalOverrideCount >= MaxSoundSignalBusSends) {
                ++signalBusDropped_;
                Log::Warning(LogAudioSignalBuses,
                             "A playback has more than {Max} signal bus send overrides",
                             MaxSoundSignalBusSends);
                return;
            }

            record->signalOverrides[record->signalOverrideCount++] = wanted;
        }

        ResolveRecordSignalSends(*record);
        record->routeDirty = true;
        return;
    }
    default:
        return;
    }
}

uint32
AudioDeviceContext::AcquireFollowerHook(void* context,
                                        const ControlEnvelopeFollowerValue& follower) noexcept {
    AudioDeviceContext& self = *static_cast<AudioDeviceContext*>(context);
    for (uint32 slot = 0; slot < self.signalFollowers_.Size(); ++slot) {
        SignalFollowerEntry& entry = self.signalFollowers_[slot];
        if (entry.used) {
            continue;
        }

        const uint32 bus = self.AcquireSignalBusEntry(follower.bus);
        if (bus == NoSignalBus) {
            return engine_audio_detail::InvalidModulatorEntry;
        }

        auto handle = self.mixer_.AcquireSignalFollower(
            FollowerSettings(self.signalBuses_[bus].handle, follower));
        if (!handle) {
            self.ReleaseSignalBusEntry(bus);
            break;
        }

        entry.used = true;
        entry.bus = bus;
        entry.handle = handle.Value();
        return slot;
    }

    // 칸이 없으면 값은 0(invert면 1)이다(3.54.4절).
    ++self.signalBusDropped_;
    Log::Warning(LogAudioSignalBuses, "No free envelope follower slot; the follower reads 0");
    return engine_audio_detail::InvalidModulatorEntry;
}

void AudioDeviceContext::UpdateFollowerHook(void* context, uint32 slot,
                                            const ControlEnvelopeFollowerValue& follower) noexcept {
    AudioDeviceContext& self = *static_cast<AudioDeviceContext*>(context);
    if (slot >= self.signalFollowers_.Size() || !self.signalFollowers_[slot].used) {
        return;
    }

    // 새 버스를 먼저 잡고 옛 것을 놓는다(같은 버스가 참조 0을 거치지 않게).
    SignalFollowerEntry& entry = self.signalFollowers_[slot];
    const uint32 bus = self.AcquireSignalBusEntry(follower.bus);
    if (bus == NoSignalBus) {
        return;
    }

    if (!self.mixer_.UpdateSignalFollower(
            entry.handle, FollowerSettings(self.signalBuses_[bus].handle, follower))) {
        self.ReleaseSignalBusEntry(bus);
        return;
    }

    const uint32 previous = entry.bus;
    entry.bus = bus;
    self.ReleaseSignalBusEntry(previous);
}

void AudioDeviceContext::ReleaseFollowerHook(void* context, uint32 slot) noexcept {
    AudioDeviceContext& self = *static_cast<AudioDeviceContext*>(context);
    if (slot >= self.signalFollowers_.Size() || !self.signalFollowers_[slot].used) {
        return;
    }

    SignalFollowerEntry& entry = self.signalFollowers_[slot];
    (void)self.mixer_.ReleaseSignalFollower(entry.handle);
    const uint32 bus = entry.bus;
    entry = SignalFollowerEntry{};
    self.ReleaseSignalBusEntry(bus);
}

float AudioDeviceContext::FollowerValueHook(void* context, uint32 slot) noexcept {
    const AudioDeviceContext& self = *static_cast<const AudioDeviceContext*>(context);
    if (slot >= self.signalFollowers_.Size() || !self.signalFollowers_[slot].used) {
        return 0.0f;
    }

    return self.mixer_.SignalFollowerValue(self.signalFollowers_[slot].handle);
}

} // namespace rocks
