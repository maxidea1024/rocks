#include "AudioDeviceContext.h"

#include <Audio/Decibels.h>
#include <Platform/PlatformMath.h>

// 재생 페이드다(Docs/Design/AudioSystem 3.63.7절, UE FActiveSound::ComponentVolumeFader). 끝 시각은
// 재생 시계로 잡으므로 일시정지 동안 멈춘다. voice가 없는 재생도 끝 시각에 끝난다.
namespace rocks {

namespace engine_audio_detail {

namespace {

constexpr float HalfPi = 1.5707963267948966f;
// Logarithmic 곡선의 바닥(−80 dB)이다.
constexpr float LogarithmicFloor = 1.0e-4f;

} // namespace

void PlaybackFader::Set(float value) noexcept {
    from = value;
    target = value;
    frames = 0;
}

void PlaybackFader::StartFrom(float current, float value, uint64 frame, uint32 length,
                              AudioFadeCurve shape) noexcept {
    from = current;
    target = value;
    startFrame = frame;
    frames = length;
    curve = shape;
}

float PlaybackFader::At(uint64 frame) const noexcept {
    if (!IsRamping(frame)) {
        return target;
    }

    if (frame <= startFrame) {
        return from;
    }

    float t = static_cast<float>(frame - startFrame) / static_cast<float>(frames);
    switch (curve) {
    case AudioFadeCurve::Linear:
        break;
    case AudioFadeCurve::Logarithmic: {
        const float begin = audio::LinearToDecibels(from, LogarithmicFloor);
        const float end = audio::LinearToDecibels(target, LogarithmicFloor);
        return audio::DecibelsToLinear(begin + (end - begin) * t);
    }
    case AudioFadeCurve::SCurve:
        t = 0.5f * platform::PlatformMath::Sin(2.0f * HalfPi * t - HalfPi) + 0.5f;
        break;
    case AudioFadeCurve::Sine:
        t = platform::PlatformMath::Sin(HalfPi * t);
        break;
    }

    return from + (target - from) * t;
}

bool PlaybackFader::IsRamping(uint64 frame) const noexcept {
    return frames != 0 && frame < startFrame + frames;
}

bool PlaybackFader::IsRising(uint64 frame) const noexcept {
    return IsRamping(frame) && target > from;
}

} // namespace engine_audio_detail

void AudioDeviceContext::BeginFadeIn(Record& record, const ControlCommand& command,
                                     uint64 now) noexcept {
    record.fader.Set(1.0f);
    record.fadeInEndFrame = NoFadeFrame;
    record.fadeEndFrame = NoFadeFrame;
    if (!command.hasFade) {
        return;
    }

    const uint32 frames = SecondsToMixFrames(static_cast<double>(command.fade.seconds));
    if (frames == 0) {
        record.fader.Set(command.fade.level);
    } else {
        record.fader.StartFrom(0.0f, command.fade.level, now, frames, command.fade.curve);
    }

    // 길이가 0이어도 FadedIn은 온다.
    record.fadeInEndFrame = now + frames;
}

void AudioDeviceContext::RestartFadesAt(Record& record, uint64 frame) noexcept {
    // 확정을 기다린 시간은 페이드에 들어가지 않는다. 대기 중 바꾼 값은 목표에만 들어가 있다.
    record.volume.startFrame = frame;
    record.fader.startFrame = frame;
    if (record.fadeInEndFrame != NoFadeFrame) {
        record.fadeInEndFrame = frame + record.fader.frames;
    }
}

void AudioDeviceContext::ApplyFadePlayback(const ControlCommand& command, ControlBatch& batch,
                                           uint64 now) noexcept {
    Record* record = FindRecord(command.handle);
    // 정지 중이면 정지 fade가 이미 끝을 정했다. 정지한 뒤에 남은 꼬리는 줄일 수 있다.
    if (record == nullptr || (record->stopRequested && (!record->playsTail || record->tailCut))) {
        return;
    }

    const PlayFade& fade = command.fade;
    if (command.fadeOut && fade.level >= record->fader.target) {
        return;
    }

    const bool ends = command.fadeOut || fade.level == 0.0f;
    if (record->state == RecordState::BeatPending) {
        // 아직 소리가 없다. 내릴 것이 없으면 끝내고, 아니면 시작할 때의 목표만 바꾼다.
        if (ends) {
            EndWithoutVoice(command.handle.slot, PlaybackEndReason::Stopped, batch);
        } else if (record->fader.frames == 0) {
            record->fader.Set(fade.level);
        } else {
            record->fader.target = fade.level;
        }

        return;
    }

    const uint64 at = RecordNow(*record, now);
    const uint32 frames = SecondsToMixFrames(static_cast<double>(fade.seconds));
    record->fader.StartFrom(record->fader.At(at), fade.level, at, frames, fade.curve);
    record->paramsDirty = true;
    // 새 페이드가 시작 페이드를 대신한다.
    if (record->fadeInEndFrame != NoFadeFrame) {
        record->fadeInEndFrame = at;
    }

    if (ends && at + frames < record->fadeEndFrame) {
        record->fadeEndFrame = at + frames;
    }
}

void AudioDeviceContext::UpdateFades(ControlBatch& batch, uint64 now) noexcept {
    for (uint32 slot = 0; slot < records_.Size(); ++slot) {
        Record& record = records_[slot];
        if (record.state == RecordState::Inactive || record.state == RecordState::BeatPending ||
            (record.stopRequested && (!record.playsTail || record.tailCut))) {
            continue;
        }

        const uint64 at = RecordNow(record, now);
        if (at >= record.fadeInEndFrame && !record.stopRequested) {
            record.fadeInEndFrame = NoFadeFrame;
            Emit(batch, PlaybackHandle{slot, record.generation}, PlaybackEventKind::FadedIn,
                 PlaybackEndReason::None, now);
        }

        if (at < record.fadeEndFrame) {
            continue;
        }

        record.fadeEndFrame = NoFadeFrame;
        if (record.state == RecordState::Voiceless || record.state == RecordState::Virtual) {
            EndWithoutVoice(slot, PlaybackEndReason::Stopped, batch);
        } else {
            // 사용자의 정지와 같이 꼬리를 남긴다.
            RequestStop(record, audio::DefaultStopFadeFrames, PlaybackEndReason::Stopped,
                        audio::AudioStopTail::Play);
        }
    }
}

void AudioDeviceContext::NotifyVirtualization(ControlBatch& batch, uint64 now) noexcept {
    for (uint32 slot = 0; slot < records_.Size(); ++slot) {
        Record& record = records_[slot];
        const bool isVirtual = record.state == RecordState::Virtual;
        if (record.state == RecordState::Inactive || isVirtual == record.notifiedVirtual) {
            continue;
        }

        record.notifiedVirtual = isVirtual;
        Emit(batch, PlaybackHandle{slot, record.generation},
             isVirtual ? PlaybackEventKind::Virtualized : PlaybackEventKind::Realized,
             PlaybackEndReason::None, now);
    }
}

} // namespace rocks
