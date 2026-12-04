#include <Audio/EnvelopeDetector.h>

// 엔벌로프 감지기다(Docs/Design/AudioSystem 3.57.39절).
namespace rocks::audio {

namespace {

// UE FEnvelopeFollower 시간 상수(analog·digital)와 ms 단위다.
constexpr double EnvelopeAnalogTimeConstant = 1.00239343;
constexpr double EnvelopeDigitalTimeConstant = 4.60517019;
constexpr double EnvelopeMillisecondsPerSecond = 1000.0;

} // namespace

float EnvelopeTimeCoefficient(float milliseconds, uint32 sampleRate, bool analog) noexcept {
    if (milliseconds <= 0.0f || sampleRate == 0) {
        return 0.0f;
    }

    const double timeConstant = analog ? EnvelopeAnalogTimeConstant : EnvelopeDigitalTimeConstant;
    return static_cast<float>(platform::PlatformMath::Exp(
        -EnvelopeMillisecondsPerSecond * timeConstant /
        (static_cast<double>(milliseconds) * static_cast<double>(sampleRate))));
}

EnvelopeDetector MakeEnvelopeDetector(uint32 sampleRate, float attackMs, float releaseMs,
                                      EnvelopePeakMode mode, bool analog, float windowMs) noexcept {
    EnvelopeDetector detector;
    detector.attack = EnvelopeTimeCoefficient(attackMs, sampleRate, analog);
    detector.release = EnvelopeTimeCoefficient(releaseMs, sampleRate, analog);
    detector.mode = mode;
    detector.windowAlpha =
        windowMs > 0.0f && sampleRate != 0
            ? static_cast<float>(platform::PlatformMath::Exp(
                  -EnvelopeMillisecondsPerSecond /
                  (static_cast<double>(sampleRate) * static_cast<double>(windowMs))))
            : 0.0f;
    detector.windowBeta = 1.0f - detector.windowAlpha;
    return detector;
}

} // namespace rocks::audio
