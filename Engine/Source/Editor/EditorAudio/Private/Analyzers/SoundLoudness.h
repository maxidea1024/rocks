#pragma once

#include "SoundTruePeak.h"

#include <Core/Containers/Array.h>
#include <Core/Optional.h>
#include <Core/Result.h>

namespace rocks::editor {

// 이보다 작은 소리는 이 값으로 본다(LUFS). BS.1770의 절대 gate다.
inline constexpr float MinLoudness = -70.0f;

// 잰 값이다. 아직 잴 만큼 듣지 못했으면 비었다.
struct SoundLoudnessValues {
    // 최근 400 ms와 3초의 크기다(LUFS).
    Optional<float> momentary;
    Optional<float> shortTerm;
    // 잰 동안 전체의 크기다. 조용한 구간은 뺀다(LUFS).
    Optional<float> integrated;
    // 크기가 변하는 폭이다(LU).
    Optional<float> range;
    // 채널 가운데 가장 큰 표본 사이 최대다(dBTP).
    Optional<float> truePeak;
    // integrated, range, truePeak를 잰 시간이다.
    float measuredSeconds = 0.0f;
};

// 사람이 느끼는 크기를 잰다(Docs/Design/AudioSystem 3.60c.6절 — ITU-R BS.1770-4, EBU Tech 3341·
// 3342, UE Audio::FLKFSAnalyzer). 표본율과 채널 배치(1·2·4·6·8)를 가리지 않는다. 메모리는 재는
// 시간과 상관없이 일정하다. 한 스레드에서만 쓴다.
//
// integrated, range, truePeak는 Begin부터 Finish까지 잰다. momentary와 shortTerm은 늘 잰다.
//
// 사용 예:
//   (void)loudness.Reset(2, 48000);
//   loudness.Begin();
//   loudness.Process(channels, frames);
//   if (const auto& value = loudness.Values().integrated; value) { ... }
class SoundLoudness final {
public:
    explicit SoundLoudness(Allocator& allocator) noexcept;

    // 무음에서 다시 시작한다. 재는 중이 아니다. 오류: 할당 실패(이때 채널이 없다).
    Result<void> Reset(uint32 channels, uint32 sampleRate) noexcept;
    // 채널이 없는 상태로 돌아간다. 값도 지운다.
    void Clear() noexcept;

    // 값을 지우고 재기 시작한다.
    void Begin() noexcept;
    // 값을 지운다. 재는 중이면 여기서부터 다시 잰다.
    void Restart() noexcept;
    // 그만 잰다. 값은 남는다.
    void Finish() noexcept;
    bool IsMeasuring() const noexcept {
        return measuring_;
    }

    // samples는 Reset에 준 채널 수만큼이다.
    void Process(const float* const* samples, uint32 frames) noexcept;

    const SoundLoudnessValues& Values() const noexcept {
        return values_;
    }

    // Values가 바뀔 때마다 오른다.
    uint64 Revision() const noexcept {
        return revision_;
    }

private:
    struct Coefficients {
        double b0 = 1.0;
        double b1 = 0.0;
        double b2 = 0.0;
        double a1 = 0.0;
        double a2 = 0.0;
    };

    struct FilterState {
        double z1 = 0.0;
        double z2 = 0.0;
    };

    struct Channel {
        FilterState shelf{};
        FilterState highpass{};
        SoundTruePeak truePeak{};
        // 0이면 세지 않는다(LFE).
        double weight = 1.0;
    };

    // 크기 0.1 LU마다의 블록이다.
    struct Bin {
        uint64 blocks = 0;
        double energy = 0.0;
    };

    // 3초다.
    static constexpr uint32 ShortTermSteps = 30;

    static double Filter(const Coefficients& coefficients, FilterState& state,
                         double input) noexcept;
    // 최근 steps개 구간의 평균이다.
    double RecentEnergy(uint32 steps) const noexcept;
    // 100 ms가 찼다.
    void EndStep() noexcept;
    void UpdateIntegrated() noexcept;
    void UpdateRange() noexcept;

    Coefficients shelf_{};
    Coefficients highpass_{};
    Array<Channel> channels_;
    Array<Bin> momentaryBins_;
    Array<Bin> shortTermBins_;
    uint32 sampleRate_ = 0;
    uint32 stepFrames_ = 0;
    // 지금 구간에 쌓인 frame 수와 제곱의 합이다.
    uint32 filled_ = 0;
    double sum_ = 0.0;
    double steps_[ShortTermSteps] = {};
    // Restart 뒤로 찬 구간 수다.
    uint64 stepCount_ = 0;
    bool measuring_ = false;
    SoundLoudnessValues values_{};
    uint64 revision_ = 0;
};

} // namespace rocks::editor
