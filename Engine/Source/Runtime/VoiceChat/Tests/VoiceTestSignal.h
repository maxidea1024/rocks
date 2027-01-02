#pragma once

#include <Core/Math/MathUtility.h>
#include <VoiceChat/VoicePacket.h>

// 음성 시험의 말소리 같은 신호다(Docs/Design/AudioSystem 3.69.9절): 높이가 흔들리는 배음에 모음처럼
// 바뀌는 공명과 강약을 준다. Opus는 말소리로 보는 소리에만 FEC를 싣는다 — 일정한 사인에는 없다.
namespace rocks::voicechat::testcodec {

class SpeechSignal {
public:
    float Next() noexcept {
        const double time = static_cast<double>(position_++) / VoiceSampleRate;
        const double pitch = 130.0 + 25.0 * math::Sin(time * 7.0);
        phase_ += pitch / VoiceSampleRate;
        phase_ -= phase_ >= 1.0 ? 1.0 : 0.0;
        const double formant = 700.0 + 350.0 * math::Sin(time * 11.0);
        double sample = 0.0;
        for (uint32 harmonic = 1; harmonic <= 24; ++harmonic) {
            const double distance = (pitch * harmonic - formant) / 250.0;
            sample +=
                math::Sin(phase_ * harmonic * math::TwoPi<double>) / (1.0 + distance * distance);
        }

        return static_cast<float>(sample * 0.12 * (0.55 + 0.45 * math::Sin(time * 25.0)));
    }

private:
    uint64 position_ = 0;
    double phase_ = 0.0;
};

} // namespace rocks::voicechat::testcodec
