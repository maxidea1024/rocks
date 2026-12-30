#pragma once

#include <Audio/PlateReverbSettings.h>

// plate 리버브다(Docs/Design/AudioSystem 3.47.5절 — UE FPlateReverbFast의 표본 단위 이식). early
// reflection(채널마다 pre-delay → 1극 LPF → FDN)과 late reflection(pre-delay → LPF → APF 넷 → 서로
// 되먹이는 Dattorro plate 둘)을 합친다. 지연선은 생성 때 한 번에 잡고 처리는 무할당이다. 버스
// 리버브 효과와 SoundGraph Plate Reverb(late만 — 3.57.42절)가 쓴다.
//
// 사용 예:
//   const PlateReverbLimits limits{0.0f, 2000.0f};
//   float* memory = ...; // PlateReverb::FloatsFor(48000, limits) float
//   PlateReverb reverb(memory, 48000, settings, limits);
//   reverb.Process(mono, nullptr, frames, outLeft, outRight);
namespace rocks::audio {

// early FDN 지연선 수다(UE FFeedbackDelayNetwork — 넷 고정)와 late 입력 all-pass 수다.
inline constexpr uint32 FeedbackLineCount = 4;
inline constexpr uint32 LateInputAllPassCount = 4;

class ROCKS_AUDIO_API PlateReverb {
public:
    // 지연선 전부의 float 수다(sampleRate는 IsValidMixSampleRate, limits는 pre-delay 상한).
    static usize FloatsFor(uint32 sampleRate, const PlateReverbLimits& limits = {}) noexcept;

    // memory는 FloatsFor(sampleRate, limits) float(0으로 채움은 생성자가 한다 — 소유는 호출자).
    // 설정의 pre-delay는 limits 이하여야 한다(넘으면 assert, 상한으로 자른다).
    PlateReverb(float* memory, uint32 sampleRate, const PlateReverbSettings& settings,
                const PlateReverbLimits& limits = {}) noexcept;

    PlateReverb(const PlateReverb&) = delete;
    PlateReverb& operator=(const PlateReverb&) = delete;

    // 설정을 바꾼다(early·late를 끄면 그 상태를 지운다 — UE SetSettings). 무할당이다.
    void SetSettings(const PlateReverbSettings& settings) noexcept;

    const PlateReverbSettings& Settings() const noexcept {
        return settings_;
    }

    // left·right(right가 null이면 mono 입력)를 frames만큼 처리해 outLeft·outRight에 쓴다.
    void Process(const float* left, const float* right, uint32 frames, float* outLeft,
                 float* outRight) noexcept;

    // other의 설정과 잔향 꼬리를 옮긴다(할당 없음 — 3.60b절, 재생 중 그래프 교체). rate와 한계가
    // 같아야 한다(메모리 크기가 다르면 assert). 뒤이은 같은 입력에 두 처리기의 출력이 같다.
    void CopyStateFrom(const PlateReverb& other) noexcept;

    // 모든 상태를 지운다(UE FlushAudio).
    void Flush() noexcept;

private:
    // 고정 지연 ring(크기 = 지연)이다. Step은 N 표본 전 입력을 돌려주고 지금 입력을 넣는다.
    struct FixedDelay {
        float* data = nullptr;
        uint32 size = 0;
        uint32 position = 0;

        float Peek() const noexcept {
            return data[position];
        }

        float Step(float input) noexcept;
    };

    // 길이를 바꿀 수 있는 지연 ring(크기 = 최대 + 1)이다.
    struct VariableDelay {
        float* data = nullptr;
        uint32 size = 0;
        uint32 position = 0;
        uint32 delay = 0;

        float Step(float input) noexcept;
    };

    // 1극 LPF다(y = x·(1 − g) + g·y₁ — UE FBufferOnePoleLPF).
    struct OnePole {
        float a0 = 1.0f;
        float b1 = 0.0f;
        float z1 = 0.0f;

        void SetG(float g) noexcept {
            b1 = g;
            a0 = 1.0f - g;
        }

        float Step(float input) noexcept {
            const float output = input * a0 + b1 * z1;
            z1 = output;
            return output;
        }
    };

    // 긴 all-pass다(w = x + g·w[n − D], y = −g·w + w[n − D] — UE FLongDelayAPF).
    struct LongAllPass {
        FixedDelay line;
        float g = 0.0f;

        // y를 돌려주고 w를 written에 둔다.
        float Step(float input, float& written) noexcept;
    };

    // 변조 all-pass다(지연 d(n) 선형 보간, g는 1 s ease — UE FDynamicDelayAPF).
    struct ModulatedAllPass {
        float* data = nullptr;
        uint32 size = 0;
        uint32 position = 0;
        // 정수 앞 지연(min − 1)과 분수 지연 상한(max − min + 1)이다.
        uint32 integerDelay = 0;
        float maxFraction = 0.0f;
        // g ease: 시작·목표, 지난 표본, 길이(표본).
        float gStart = 0.0f;
        float gTarget = 0.0f;
        uint32 tick = 0;
        uint32 duration = 0;
        float gCurrent = 0.0f;

        void SetG(float g, uint32 easeFrames) noexcept;

        float Step(float input, float delay) noexcept;
    };

    // early FDN 한쪽이다(UE FFeedbackDelayNetwork).
    struct FeedbackNetwork {
        FixedDelay lines[FeedbackLineCount];
        float lpfA[FeedbackLineCount] = {};
        float lpfB[FeedbackLineCount] = {};
        float apfG[FeedbackLineCount] = {};
        float feedback = 0.0f;
        float lpfZ[FeedbackLineCount] = {};
        float mix[FeedbackLineCount] = {};

        float Step(float input) noexcept;
        void Flush() noexcept;
    };

    struct EarlySide {
        VariableDelay preDelay;
        OnePole lowPass;
        FeedbackNetwork network;
    };

    // late plate 하나다(UE FLateReflectionsPlate).
    struct Plate {
        ModulatedAllPass modulated;
        FixedDelay a;
        FixedDelay b;
        FixedDelay c;
        FixedDelay d;
        OnePole lowPass;
        LongAllPass allPass;
        FixedDelay e;
        FixedDelay f;
        FixedDelay g;
        FixedDelay h;
        FixedDelay i;
        float dampening = 0.0f;
        float decay = 0.5f;
        float taps[7] = {};
        // 변조 기준·폭(표본)이다.
        float modulationBase = 0.0f;
        float modulationDelta = 0.0f;

        void Step(float input, float feedback, float delay) noexcept;
    };

    // 복사한 지연선의 주소를 fromMemory 기준에서 이 처리기의 메모리로 옮긴다.
    void RebaseLines(const float* fromMemory) noexcept;

    void ApplySettings() noexcept;
    void FlushEarly() noexcept;
    void FlushLate() noexcept;
    float* Carve(uint32 floats) noexcept;
    void InitFixed(FixedDelay& delay, uint32 size) noexcept;

    float* memory_ = nullptr;
    usize used_ = 0;
    usize total_ = 0;
    uint32 sampleRate_ = 0;
    PlateReverbLimits limits_;
    PlateReverbSettings settings_;
    EarlySide early_[2];
    float earlyGain_ = 1.0f;
    VariableDelay latePreDelay_;
    OnePole lateLowPass_;
    LongAllPass lateAllPass_[LateInputAllPassCount];
    Plate plates_[2];
    float lateGain_ = 1.0f;
    // LFO 위상(왼쪽 0·오른쪽 π/2 시작)과 증가량이다.
    float phase_ = 0.0f;
    float quadPhase_ = 0.0f;
    float phaseIncrement_ = 0.0f;
};

} // namespace rocks::audio
