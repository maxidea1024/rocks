#include <Core/Math/MathUtility.h>
#include <Core/Math/PerlinNoise.h>
#include <Gameplay/Camera/Shakes/OscillatorCameraShakePattern.h>
#include <Platform/PlatformMath.h>

// Wave·Perlin shake 패턴이다(Docs/Design/EngineRuntime 37.8.2절 — UE EngineCameras
// WaveOscillatorCameraShakePattern.cpp·PerlinNoiseCameraShakePattern.cpp·
// SimpleCameraShakePattern.cpp).
namespace rocks {

namespace {

constexpr double ShakeTwoPi = 6.283185307179586;
// Perlin 처음 offset 난수 상한(UE RandHelper(255) — [0, 254])이다.
constexpr uint32 PerlinOffsetBound = 255;

enum ShakeChannel : uint32 {
    ShakeX,
    ShakeY,
    ShakeZ,
    ShakePitch,
    ShakeYaw,
    ShakeRoll,
    ShakeFov
};

const CameraShakeOscillator& ChannelOscillator(const CameraShakePatternSettings& settings,
                                               uint32 channel) noexcept {
    switch (channel) {
    case ShakeX:
        return settings.x;
    case ShakeY:
        return settings.y;
    case ShakeZ:
        return settings.z;
    case ShakePitch:
        return settings.pitch;
    case ShakeYaw:
        return settings.yaw;
    case ShakeRoll:
        return settings.roll;
    default:
        return settings.fov;
    }
}

} // namespace

CameraShakeInfo OscillatorCameraShakePattern::Info() const noexcept {
    // UE USimpleCameraShakePattern::GetShakePatternInfoImpl: 0 이하면 무한.
    CameraShakeInfo info;
    if (settings_.duration > 0.0) {
        info.durationType = CameraShakeDurationType::Fixed;
        info.duration = settings_.duration;
    } else {
        info.durationType = CameraShakeDurationType::Infinite;
    }

    info.blendIn = settings_.blendInTime;
    info.blendOut = settings_.blendOutTime;
    return info;
}

void OscillatorCameraShakePattern::Start(const CameraShakePatternStartParams& params) noexcept {
    state_.Start(Info(), params.overrideDuration, params.duration);
    if (params.restarting) {
        return;
    }

    // UE: Wave는 진동자 initialOffset(Random [0, 2π)·Zero), Perlin은 모든 칸 정수 [0, 254].
    for (uint32 channel = 0; channel < ChannelCount; ++channel) {
        double offset = 0.0;
        if (settings_.kind == CameraShakePatternKind::PerlinNoise) {
            offset = static_cast<double>(params.random.NextUInt32Below(PerlinOffsetBound));
        } else if (ChannelOscillator(settings_, channel).initialOffset ==
                   WaveOscillatorOffset::Random) {
            offset = params.random.NextDouble01() * ShakeTwoPi;
        }

        initialOffsets_[channel] = offset;
        offsets_[channel] = offset;
    }
}

void OscillatorCameraShakePattern::Oscillate(double deltaSeconds,
                                             CameraShakePatternUpdateResult& result) noexcept {
    const bool wave = settings_.kind == CameraShakePatternKind::WaveOscillator;
    double values[ChannelCount] = {};
    for (uint32 channel = 0; channel < ChannelCount; ++channel) {
        const bool location = channel <= ShakeZ;
        const bool fov = channel == ShakeFov;
        const double amplitudeScale = fov        ? 1.0
                                      : location ? settings_.locationAmplitudeMultiplier
                                                 : settings_.rotationAmplitudeMultiplier;
        const double frequencyScale = fov        ? 1.0
                                      : location ? settings_.locationFrequencyMultiplier
                                                 : settings_.rotationFrequencyMultiplier;
        const CameraShakeOscillator& oscillator = ChannelOscillator(settings_, channel);
        const double amplitude = oscillator.amplitude * amplitudeScale;
        // UE: 진폭이 0이면 위상도 멈춘다.
        if (amplitude == 0.0) {
            continue;
        }

        offsets_[channel] +=
            deltaSeconds * oscillator.frequency * frequencyScale * (wave ? ShakeTwoPi : 1.0);
        values[channel] = amplitude * (wave ? platform::PlatformMath::Sin(offsets_[channel])
                                            : static_cast<double>(math::PerlinNoise1D(
                                                  static_cast<float>(offsets_[channel]))));
    }

    result.location = Vec3d(values[ShakeX], values[ShakeY], values[ShakeZ]);
    result.rotation = Rotator<double>(values[ShakePitch], values[ShakeYaw], values[ShakeRoll]);
    result.fov = values[ShakeFov];
}

void OscillatorCameraShakePattern::Update(const CameraShakePatternUpdateParams& params,
                                          CameraShakePatternUpdateResult& result) noexcept {
    Oscillate(params.deltaSeconds, result);
    result.ApplyScale(state_.Update(params.deltaSeconds));
}

void OscillatorCameraShakePattern::Scrub(const CameraShakePatternUpdateParams& params,
                                         CameraShakePatternUpdateResult& result) noexcept {
    // UE: 처음 offset으로 돌아가 절대 시간만큼 한 번에 간다.
    for (uint32 channel = 0; channel < ChannelCount; ++channel) {
        offsets_[channel] = initialOffsets_[channel];
    }

    Oscillate(params.deltaSeconds, result);
    result.ApplyScale(state_.Scrub(params.deltaSeconds));
}

bool OscillatorCameraShakePattern::IsFinished() const noexcept {
    return !state_.IsPlaying();
}

void OscillatorCameraShakePattern::Stop(bool immediately) noexcept {
    state_.Stop(immediately);
}

void OscillatorCameraShakePattern::Teardown() noexcept {
    state_ = CameraShakeState();
}

} // namespace rocks
