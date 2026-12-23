#include "../AudioAssetsValidation.h"

#include <AudioAssets/AudioObjectKey.h>
#include <AudioAssets/Modulation/ControlEnvelopeFollower.h>
#include <AudioAssets/Modulation/ControlEnvelopeFollower.generated.h>
#include <AudioAssets/Modulation/ControlGenerator.generated.h>
#include <AudioAssets/Modulation/ControlModulator.generated.h>
#include <AudioAssets/SignalBus/SignalBus.h>
#include <AudioAssets/SignalBus/SignalBus.generated.h>
#include <AudioAssets/SignalBus/SignalBusSend.h>
#include <AudioAssets/SignalBus/SignalBusSend.generated.h>
#include <AudioAssets/SignalBus/SignalBusSound.h>
#include <AudioAssets/SignalBus/SignalBusSound.generated.h>
#include <AudioAssets/SoundSource.generated.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Text/String.h>
#include <Object/ObjectRegistry.h>

// 신호 버스 에셋·send 평탄화·신호 버스 사운드·envelope follower 생성기다(Docs/Design/AudioSystem
// 3.54.2절 AU10c2).
namespace rocks {

namespace {

inline constexpr LogCategory LogSignalBusAssets{"SignalBusAssets"};

constexpr uint32 SignalBusChannelCounts[] = {1, 2, 4, 6, 8};

bool IsSignalStageWithin(audio::AudioSignalStage stage) noexcept {
    return static_cast<uint32>(stage) <=
           static_cast<uint32>(audio::AudioSignalStage::PostAttenuation);
}

bool IsSignalSendFilterHz(float hz) noexcept {
    return audio_assets_detail::IsFiniteWithin(hz, MinMixBusSendFilterHz, MaxMixBusSendFilterHz);
}

// 한 대상의 send 값을 만든다(곡선은 거리 곡선 방법일 때만 평탄화).
Result<void> MakeSignalSendValue(const SignalBusSend& send, audio::AudioSignalStage stage,
                                 SignalBusTarget target, SignalBusSendValue& out,
                                 Allocator& allocator, ObjectRegistry& registry,
                                 const ObjectAccessContext& access) noexcept {
    out = SignalBusSendValue{};
    out.bus = target;
    out.stage = stage;
    out.levelMethod = send.levelMethod;
    out.level = send.level;
    out.minLevel = send.minLevel;
    out.maxLevel = send.maxLevel;
    out.minDistance = send.minDistance;
    out.maxDistance = send.maxDistance;
    out.lowPassEnabled = send.lowPassEnabled;
    out.lowPassHz = send.lowPassHz;
    out.highPassEnabled = send.highPassEnabled;
    out.highPassHz = send.highPassHz;
    if (send.levelMethod == MixBusSendLevelMethod::DistanceCurve) {
        if (auto flattened = audio_assets_detail::FlattenCurve(send.levelCurve, allocator, registry,
                                                               access, out.levelCurve);
            !flattened) {
            return flattened;
        }
    }

    return ValidateSignalBusSendValue(out);
}

} // namespace

bool IsSignalBusChannelCount(uint32 channels) noexcept {
    for (const uint32 count : SignalBusChannelCounts) {
        if (count == channels) {
            return true;
        }
    }

    return false;
}

uint32 SignalBusChannelCount(SignalBusChannels channels) noexcept {
    const uint32 index = static_cast<uint32>(channels);
    return index < sizeof(SignalBusChannelCounts) / sizeof(SignalBusChannelCounts[0])
               ? SignalBusChannelCounts[index]
               : 0u;
}

Result<void> ValidateSignalBusSendValue(const SignalBusSendValue& send) noexcept {
    if (!send.bus.IsValid() || !IsSignalBusChannelCount(send.bus.channels) ||
        !IsSignalStageWithin(send.stage) ||
        static_cast<uint32>(send.levelMethod) >
            static_cast<uint32>(MixBusSendLevelMethod::DistanceCurve) ||
        !audio_assets_detail::IsNonNegativeFinite(send.level) ||
        !audio_assets_detail::IsNonNegativeFinite(send.minLevel) ||
        !audio_assets_detail::IsNonNegativeFinite(send.maxLevel) ||
        !audio_assets_detail::IsNonNegativeFinite(send.minDistance) ||
        !audio_assets_detail::IsNonNegativeFinite(send.maxDistance) ||
        (send.lowPassEnabled && !IsSignalSendFilterHz(send.lowPassHz)) ||
        (send.highPassEnabled && !IsSignalSendFilterHz(send.highPassHz)) ||
        (send.levelMethod == MixBusSendLevelMethod::DistanceCurve && !send.levelCurve)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return Result<void>::Success();
}

float EvaluateSignalBusSendLevel(const SignalBusSendValue& send, float distance) noexcept {
    if (send.levelMethod == MixBusSendLevelMethod::Constant) {
        return math::Clamp(send.level, 0.0f, 1.0f);
    }

    const float span = math::Max(send.maxDistance - send.minDistance, 1.0f);
    const float alpha = math::Clamp((distance - send.minDistance) / span, 0.0f, 1.0f);
    float level = 0.0f;
    if (send.levelMethod == MixBusSendLevelMethod::DistanceLinear) {
        level = send.minLevel + (send.maxLevel - send.minLevel) * alpha;
    } else {
        level = send.levelCurve ? send.levelCurve->Evaluate(alpha) : 0.0f;
    }

    return math::IsFinite(level) ? math::Clamp(level, 0.0f, 1.0f) : 0.0f;
}

SignalBusTarget SignalBus::Target() const noexcept {
    return SignalBusTarget{AudioObjectKey(*this), SignalBusChannelCount(channels), Id()};
}

Result<SignalBusRef> SignalBus::MakeRef(Allocator& allocator, ObjectRegistry& registry,
                                        const ObjectAccessContext& access) const noexcept {
    using Made = Result<SignalBusRef>;
    const SignalBusTarget target = Target();
    if (!target.IsValid()) {
        return Made::Failure(ErrorCode::InvalidArgument);
    }

    auto made = SharedPtr<SignalBusData>::TryMake(allocator);
    if (!made) {
        return Made::Failure(made.Error());
    }

    SignalBusData& data = *made.Value().Get();
    data.bus = target;
    String name(allocator);
    if (registry.GetName(access, Handle(), name)) {
        const StringView clipped = name.View().LeftBytesAtCodePoint(MaxSignalBusNameBytes);
        for (usize index = 0; index < clipped.ByteCount(); ++index) {
            data.name[index] = clipped.Data()[index];
        }

        data.nameBytes = static_cast<uint32>(clipped.ByteCount());
    }

    return Made::Success(made.Value());
}

Result<void> AppendSignalBusSendValues(const SignalBusSend& send, audio::AudioSignalStage stage,
                                       SignalBusSendValue* out, uint32 capacity, uint32& count,
                                       Allocator& allocator, ObjectRegistry& registry,
                                       const ObjectAccessContext& access) noexcept {
    SignalBusTarget targets[2];
    uint32 targetCount = 0;
    if (!send.signalBus.Handle().IsNull()) {
        auto resolved = registry.Resolve<SignalBus>(access, send.signalBus.Handle());
        if (!resolved || !resolved.Value().Get()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        targets[targetCount++] = resolved.Value().Get().Value()->Target();
    }

    if (!send.sound.Handle().IsNull()) {
        auto resolved = registry.Resolve<SignalBusSound>(access, send.sound.Handle());
        if (!resolved || !resolved.Value().Get()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        auto target = resolved.Value().Get().Value()->ReadTarget(registry, access);
        if (!target) {
            return Result<void>::Failure(target.Error());
        }

        // 같은 버스를 두 번 셈하지 않는다(사운드가 그 SignalBus를 읽을 때).
        if (targetCount == 0 || targets[0].key != target.Value().key) {
            targets[targetCount++] = target.Value();
        }
    }

    if (targetCount == 0) {
        // 에디터에서 막 더한 칸이다(원인을 남긴다).
        Log::Warning(LogSignalBusAssets, "A signal bus send has no target; it is skipped");
        return Result<void>::Success();
    }

    for (uint32 index = 0; index < targetCount; ++index) {
        if (count >= capacity) {
            return Result<void>::Failure(ErrorCode::CapacityExceeded);
        }

        if (auto made = MakeSignalSendValue(send, stage, targets[index], out[count], allocator,
                                            registry, access);
            !made) {
            return made;
        }

        ++count;
    }

    return Result<void>::Success();
}

Result<SignalBusTarget>
SignalBusSound::ReadTarget(ObjectRegistry& registry,
                           const ObjectAccessContext& access) const noexcept {
    using Made = Result<SignalBusTarget>;
    if (signalBus.Handle().IsNull()) {
        // 자동 버스: 이 객체 키, 채널 = busChannels(UE AudioMixerSource.cpp:467–474).
        return Made::Success(SignalBusTarget{
            AudioObjectKey(*this), busChannels == SignalBusSoundChannels::Stereo ? 2u : 1u, Id()});
    }

    auto resolved = registry.Resolve<SignalBus>(access, signalBus.Handle());
    if (!resolved || !resolved.Value().Get()) {
        return Made::Failure(ErrorCode::InvalidArgument);
    }

    return Made::Success(resolved.Value().Get().Value()->Target());
}

Result<void> SignalBusSound::FillPlayable(SoundPlayable& playable) const noexcept {
    if (!math::IsFinite(duration) || duration < 0.0f ||
        static_cast<uint32>(busChannels) > static_cast<uint32>(SignalBusSoundChannels::Stereo)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 원본(신호 버스)은 FillPlayableReferences가 채운다. duration 0만 loop다(UE SoundSourceBus
    // Init).
    playable.signalSource = true;
    playable.signalChannels = busChannels == SignalBusSoundChannels::Stereo ? 2u : 1u;
    playable.signalDuration = duration;
    playable.looping = duration == 0.0f;
    return Result<void>::Success();
}

Result<void>
SignalBusSound::FillPlayableReferences(SoundPlayable& playable, Allocator& allocator,
                                       ObjectRegistry& registry,
                                       const ObjectAccessContext& access) const noexcept {
    (void)allocator;
    auto target = ReadTarget(registry, access);
    if (!target) {
        return Result<void>::Failure(target.Error());
    }

    playable.signalBus = target.Value();
    return Result<void>::Success();
}

Result<void>
ControlEnvelopeFollower::FillModulator(ControlModulatorData& out, Allocator& allocator,
                                       ObjectRegistry& registry,
                                       const ObjectAccessContext& access) const noexcept {
    (void)allocator;
    out.kind = ControlModulatorKind::EnvelopeFollower;
    out.bypass = bypass;
    out.follower.gain = gain;
    out.follower.attackSeconds = attackTime;
    out.follower.releaseSeconds = releaseTime;
    out.follower.invert = invert;
    if (!signalBus.Handle().IsNull()) {
        auto resolved = registry.Resolve<SignalBus>(access, signalBus.Handle());
        if (!resolved || !resolved.Value().Get()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        out.follower.bus = resolved.Value().Get().Value()->Target();
    }

    return Result<void>::Success();
}

} // namespace rocks
