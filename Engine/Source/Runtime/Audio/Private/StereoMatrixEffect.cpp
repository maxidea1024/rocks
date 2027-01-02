#include "StereoMatrixEffect.h"

#include <Audio/MidSide.h>
#include <Core/Assert.h>
#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>

// 왼쪽과 오른쪽을 섞는 효과다(Docs/Design/AudioSystem 3.72.4절 — UE
// SourceEffectMidSideSpreader.cpp· SourceEffectPanner.cpp).
namespace rocks::audio {

namespace {

constexpr uint32 StereoChannels = 2;
// 1초를 이 값으로 나눈 시간(20 ms) 동안 새 값으로 옮긴다(UE는 바로 바꿔 딱 소리가 난다 — 07장).
constexpr uint32 MatrixRampDivisor = 50;

} // namespace

StereoMatrixEffect::StereoMatrixEffect(uint32 sampleRate, uint32 channels,
                                       const AudioEffectParams& params) noexcept
    : kind_(params.kind), target_(MakeMatrix(params)), rampFrames_(sampleRate / MatrixRampDivisor),
      channels_(channels) {
    Reset();
}

StereoMatrixEffect::Matrix
StereoMatrixEffect::MakeMatrix(const AudioEffectParams& params) noexcept {
    if (params.kind == AudioEffectKind::Panner) {
        // spread 1은 그대로, 0은 둘을 같게 섞고, −1은 좌우를 바꾼다.
        const double spread = 0.5 * (1.0 + params.panner.spread) * MidSideHalfPi;
        const double pan = 0.5 * (1.0 - params.panner.pan) * MidSideHalfPi;
        const double own = platform::PlatformMath::Sin(spread);
        const double other = platform::PlatformMath::Cos(spread);
        const double left = platform::PlatformMath::Sin(pan);
        const double right = platform::PlatformMath::Cos(pan);
        return {{static_cast<float>(left * own), static_cast<float>(left * other),
                 static_cast<float>(right * other), static_cast<float>(right * own)}};
    }

    const MidSideSpreaderEffectParams& spreader = params.midSideSpreader;
    const MidSideGains scale = MakeMidSideGains(spreader.spread, spreader.equalPower);
    // 입력이 좌우면 mid = L + R, side = L − R이다(UE EncodeMidSide).
    const double encode = spreader.input == StereoChannelMode::LeftRight ? 1.0 : 0.0;
    const double matrix[GainCount] = {scale.mid, scale.mid * encode, scale.side * encode,
                                      encode != 0.0 ? -scale.side : scale.side};
    if (spreader.output == StereoChannelMode::MidSide) {
        return {{static_cast<float>(matrix[0]), static_cast<float>(matrix[1]),
                 static_cast<float>(matrix[2]), static_cast<float>(matrix[3])}};
    }

    // L = (M + S)/2, R = (M − S)/2다(UE DecodeMidSide).
    return {{static_cast<float>(0.5 * (matrix[0] + matrix[2])),
             static_cast<float>(0.5 * (matrix[1] + matrix[3])),
             static_cast<float>(0.5 * (matrix[0] - matrix[2])),
             static_cast<float>(0.5 * (matrix[1] - matrix[3]))}};
}

void StereoMatrixEffect::SetParameters(const AudioEffectParams& params) noexcept {
    ROCKS_ASSERT(params.kind == kind_);
    target_ = MakeMatrix(params);
    remaining_ = rampFrames_;
    for (uint32 index = 0; index < GainCount; ++index) {
        step_.gains[index] =
            (target_.gains[index] - current_.gains[index]) / static_cast<float>(rampFrames_);
    }
}

void StereoMatrixEffect::Process(const PlanarConstView& input, const PlanarConstView* key,
                                 const PlanarView& output) noexcept {
    (void)key;
    ROCKS_ASSERT(input.channelCount == channels_ && output.channelCount == channels_ &&
                 input.frameCount == output.frameCount);
    if (channels_ != StereoChannels) {
        for (uint32 channel = 0; channel < channels_; ++channel) {
            for (uint32 frame = 0; frame < output.frameCount; ++frame) {
                output.channels[channel][frame] = input.channels[channel][frame];
            }
        }

        return;
    }

    for (uint32 frame = 0; frame < output.frameCount; ++frame) {
        if (remaining_ != 0) {
            --remaining_;
            for (uint32 index = 0; index < GainCount; ++index) {
                current_.gains[index] = remaining_ == 0
                                            ? target_.gains[index]
                                            : current_.gains[index] + step_.gains[index];
            }
        }

        const float left = input.channels[0][frame];
        const float right = input.channels[1][frame];
        output.channels[0][frame] = current_.gains[0] * left + current_.gains[1] * right;
        output.channels[1][frame] = current_.gains[2] * left + current_.gains[3] * right;
    }
}

void StereoMatrixEffect::Reset() noexcept {
    current_ = target_;
    remaining_ = 0;
}

} // namespace rocks::audio
