#pragma once

#include <Base/Types.h>

// SoundGraph 노드 공용 원형 지연선이다(Docs/Design/AudioSystem 3.57.40절 — UE Audio::FDelay).
// Delay·Stereo Delay·Flanger·Grain Delay가 함께 쓴다.
//
// - 칸 수는 int(최대 s × fs) + 1이다(UE). 표본은 노드 상태 안 호출자 메모리에 둔다(무할당).
// - 한 표본은 Write(입력 fade-in 이득) → Read(지연 frame) → Advance다. 지연 0은 방금 쓴 표본이고,
//   읽기는 lerp(buf[r], buf[r − 1], 소수부)다(UE Read).
// - 쓰기 전에 Read하면 UE Read()(되먹임 원천)와 같다.
//
// 사용 예:
//   DelayLine line;
//   InitDelayLine(line, samples, DelayLineCapacity(2.0, 48000));
//   SetDelayLineFrames(line, 480.0);
//   const float out = ProcessDelayLine(line, samples, in);
namespace rocks::soundgraph::nodes {

// 최대 지연 범위(초 — UE Max Delay Time 생성자 값 [0.001, 1000])다.
inline constexpr float MinDelayLineSeconds = 0.001f;
inline constexpr float MaxDelayLineSeconds = 1000.0f;
// UE au.DSP.DelayResetFadeLengthSamples 기본값이다.
inline constexpr int32 DelayLineResetFadeFrames = 64;

struct DelayLine {
    uint32 capacity = 0;
    uint32 write = 0;
    // 지연(frame — 소수 허용, [0, capacity − 1])이다.
    double delay = 0.0;
    // 입력 fade-in(Reset 뒤 — UE InputAttenuation: −1 − 1/N에서 frame마다 +1/N, 이득 max(값, 0)).
    float inputAttenuation = 1.0f;
    float inputStep = 0.0f;
};

// 최대 지연(초 — 0 이하면 fallbackSeconds)을 범위로 자른 값이다.
inline float DelayLineMaxSeconds(float requested, float fallbackSeconds) noexcept {
    const float seconds = requested > 0.0f ? requested : fallbackSeconds;
    return seconds < MinDelayLineSeconds
               ? MinDelayLineSeconds
               : (seconds > MaxDelayLineSeconds ? MaxDelayLineSeconds : seconds);
}

inline uint32 DelayLineCapacity(double seconds, uint32 rate) noexcept {
    return static_cast<uint32>(seconds * static_cast<double>(rate)) + 1u;
}

inline void ClearDelayLine(DelayLine& line, float* samples) noexcept {
    for (uint32 index = 0; index < line.capacity; ++index) {
        samples[index] = 0.0f;
    }

    line.write = 0;
    line.inputStep = 0.0f;
    line.inputAttenuation = 1.0f;
}

inline void InitDelayLine(DelayLine& line, float* samples, uint32 capacity) noexcept {
    line = DelayLine{};
    line.capacity = capacity;
    ClearDelayLine(line, samples);
}

inline double ClampDelayLineFrames(const DelayLine& line, double frames) noexcept {
    const auto limit = static_cast<double>(line.capacity - 1);
    return frames < 0.0 ? 0.0 : (frames > limit ? limit : frames);
}

inline void SetDelayLineFrames(DelayLine& line, double frames) noexcept {
    line.delay = ClampDelayLineFrames(line, frames);
}

inline void SetDelayLineSeconds(DelayLine& line, double seconds, uint32 rate) noexcept {
    SetDelayLineFrames(line, seconds * static_cast<double>(rate));
}

// 쓰기 칸(write)에서 frames만큼 앞을 읽는다.
inline float ReadDelayLine(const DelayLine& line, const float* samples, double frames) noexcept {
    const double delay = ClampDelayLineFrames(line, frames);
    const auto whole = static_cast<uint32>(delay);
    const auto fraction = static_cast<float>(delay - static_cast<double>(whole));
    const uint32 read = (line.write + line.capacity - whole) % line.capacity;
    const uint32 older = (read + line.capacity - 1) % line.capacity;
    return samples[read] + (samples[older] - samples[read]) * fraction;
}

inline void WriteDelayLine(DelayLine& line, float* samples, float input) noexcept {
    float gain = 1.0f;
    if (line.inputStep > 0.0f) {
        line.inputAttenuation += line.inputStep;
        if (line.inputAttenuation >= 1.0f) {
            line.inputAttenuation = 1.0f;
            line.inputStep = 0.0f;
        }

        gain = line.inputAttenuation > 0.0f ? line.inputAttenuation : 0.0f;
    }

    samples[line.write] = input * gain;
}

inline void AdvanceDelayLine(DelayLine& line) noexcept {
    line.write = (line.write + 1) % line.capacity;
}

// 한 표본: 쓰고 지금 지연만큼 읽은 뒤 전진한다(UE ProcessAudioSample).
inline float ProcessDelayLine(DelayLine& line, float* samples, float input) noexcept {
    WriteDelayLine(line, samples, input);
    const float value = ReadDelayLine(line, samples, line.delay);
    AdvanceDelayLine(line);
    return value;
}

// UE ResetWithFade: 읽을 다음 N(= min(64, 지연 − 1))개를 0으로 줄이고 나머지 지연선을 비운 뒤
// 입력을 N frame 막았다가 올린다. N < 2면 바로 비운다.
inline void ResetDelayLineWithFade(DelayLine& line, float* samples) noexcept {
    const int32 fade = static_cast<int32>(line.delay) - 1 < DelayLineResetFadeFrames
                           ? static_cast<int32>(line.delay) - 1
                           : DelayLineResetFadeFrames;
    if (fade < 2) {
        ClearDelayLine(line, samples);
        return;
    }

    const auto whole = static_cast<uint32>(line.delay);
    const uint32 read = (line.write + line.capacity - whole) % line.capacity;
    for (uint32 offset = 0; offset < whole; ++offset) {
        const uint32 index = (read + offset) % line.capacity;
        samples[index] = offset < static_cast<uint32>(fade)
                             ? samples[index] * (1.0f - static_cast<float>(offset + 1) /
                                                            static_cast<float>(fade))
                             : 0.0f;
    }

    line.inputStep = 1.0f / static_cast<float>(fade);
    line.inputAttenuation = -1.0f - line.inputStep;
}

} // namespace rocks::soundgraph::nodes
