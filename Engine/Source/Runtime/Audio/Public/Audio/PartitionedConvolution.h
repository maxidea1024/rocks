#pragma once

#include <Audio/AudioMixerTypes.h>
#include <Audio/RealFft.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>

// 균일 분할 overlap-save convolution이다(Docs/Design/AudioSystem 3.56.3절 — UE SignalProcessing
// FUniformPartitionConvolution 대응, 자체 구현).
// - PartitionedImpulse: IR(rate 변환 뒤)을 P frame씩 나눠 [h, 0]의 2P 실수 FFT 스펙트럼을 IR
// 채널마다
//   둔다. 불변이라 같은 IR을 쓰는 효과들이 SharedPtr로 공유한다.
// - PartitionedConvolution: 효과마다의 상태다. 입력마다 [이전 P, 이번 P]의 FFT를 분할 수만큼의
// 주파수
//   지연선 고리에 두고, 출력 o = Σ(gain 행렬 항) Σ_m X(k − m)·H_m을 한 누산기에 모아 역FFT한다.
//
// 블록 맞추기(믹서 블록 B·P 모두 2의 거듭제곱): P ≤ B면 블록을 B/P 조각으로 처리해 지연 0, P > B면
// 출력이 P − B frame 늦다.
//
// 사용 예(제어 쪽 생성, AudioRT 처리):
//   ImpulseSource source{channels, 2, frames, 44100, false};
//   auto impulse = PartitionedImpulse::TryCreate(source, 256, 48000, allocator);
//   const ConvolutionGainEntry entries[] = {{0, 0, 0}, {1, 1, 1}};
//   auto convolution = PartitionedConvolution::TryCreate(impulse.Value(), 2, 2, entries, 256,
//                                                        allocator);
//   convolution.Value().Process(inputs, outputs, 256);   // AudioRT — 무할당
namespace rocks::audio {

// 분할 크기 P의 허용값이다(UE BlockSize 256·512·1024).
inline constexpr uint32 MinConvolutionPartitionFrames = 256;
inline constexpr uint32 MaxConvolutionPartitionFrames = 1024;

// rate 변환 뒤 IR 길이 상한(초)이다(UE에는 없다 — CPU 예산, AudioBench 측정 뒤 다시 정한다).
inline constexpr uint32 MaxImpulseResponseSeconds = 20;

// gain 행렬 항의 상한이다(true stereo 8채널 IR의 쌍 넷 × 2 = 8, 1:1은 8).
inline constexpr uint32 MaxConvolutionGainEntries = 8;

// P가 [MinConvolutionPartitionFrames, MaxConvolutionPartitionFrames]의 2의 거듭제곱인지다.
constexpr bool IsValidConvolutionPartitionFrames(uint32 frames) noexcept {
    return frames >= MinConvolutionPartitionFrames && frames <= MaxConvolutionPartitionFrames &&
           (frames & (frames - 1)) == 0;
}

// IR 원본이다(planar float — 소유하지 않는다). trueStereo는 2·4·8채널에서만 참일 수 있다(2는
// mono→true stereo — 3.56.4절).
struct ImpulseSource {
    const float* const* channels = nullptr;
    uint32 channelCount = 0;
    uint32 frameCount = 0;
    uint32 sampleRate = 0;
    bool trueStereo = false;
};

// rate 변환 뒤 IR 길이다: ⌊(L − 1)·mix / IR⌋ + 1(L = 0이면 0 — 마지막 원본 표본까지의 위치,
// UE FSampleRateConverter의 반복 수와 같다).
ROCKS_AUDIO_API uint64 ResampledImpulseFrames(uint32 frameCount, uint32 impulseRate,
                                              uint32 mixRate) noexcept;

class ROCKS_AUDIO_API PartitionedImpulse {
public:
    // source를 mixSampleRate로 바꾸고(rate가 다르면 LinearResampler — UE와 같은 선형 보간)
    // partitionFrames씩 나눠 스펙트럼을 만든다(제어 쪽 — 할당). 오류:
    // - InvalidArgument: partitionFrames가 IsValidConvolutionPartitionFrames 밖, 채널
    // 0·MaxClipChannels
    //   초과, 채널 포인터 null, rate 0·비율이 [MinFrameRatio, MaxFrameRatio] 밖, mixSampleRate가
    //   IsValidMixSampleRate 밖, 규칙 밖 trueStereo.
    // - CapacityExceeded: rate 변환 뒤 길이가 MaxImpulseResponseSeconds × mixSampleRate 초과.
    // - OutOfMemory: 할당 실패.
    // frameCount 0은 분할 0개(convolution 출력 무음)다.
    [[nodiscard]] static Result<SharedPtr<const PartitionedImpulse>>
    TryCreate(const ImpulseSource& source, uint32 partitionFrames, uint32 mixSampleRate,
              Allocator& allocator) noexcept;

    explicit PartitionedImpulse(Allocator& allocator) noexcept;
    PartitionedImpulse(PartitionedImpulse&&) noexcept = default;
    PartitionedImpulse& operator=(PartitionedImpulse&&) noexcept = default;
    PartitionedImpulse(const PartitionedImpulse&) = delete;
    PartitionedImpulse& operator=(const PartitionedImpulse&) = delete;
    ~PartitionedImpulse() noexcept = default;

    uint32 ChannelCount() const noexcept {
        return channelCount_;
    }

    bool TrueStereo() const noexcept {
        return trueStereo_;
    }

    uint32 PartitionFrames() const noexcept {
        return partitionFrames_;
    }

    uint32 PartitionCount() const noexcept {
        return partitionCount_;
    }

    // rate 변환 뒤 IR frame 수다.
    uint32 FrameCount() const noexcept {
        return frameCount_;
    }

    // mix rate(Hz)다.
    uint32 SampleRate() const noexcept {
        return sampleRate_;
    }

    // 분할 하나의 bin 수(P + 1)다.
    uint32 BinCount() const noexcept {
        return partitionFrames_ + 1;
    }

    // 스펙트럼 메모리(byte)다(진단 — 3.56.7절).
    usize ByteSize() const noexcept {
        return (real_.Size() + imag_.Size()) * sizeof(float);
    }

    // channel의 partition번째 분할 스펙트럼(BinCount칸)이다.
    const float* Real(uint32 channel, uint32 partition) const noexcept {
        return real_.Data() + Offset(channel, partition);
    }

    const float* Imag(uint32 channel, uint32 partition) const noexcept {
        return imag_.Data() + Offset(channel, partition);
    }

private:
    usize Offset(uint32 channel, uint32 partition) const noexcept {
        return (static_cast<usize>(channel) * partitionCount_ + partition) * BinCount();
    }

    uint32 channelCount_ = 0;
    bool trueStereo_ = false;
    uint32 partitionFrames_ = 0;
    uint32 partitionCount_ = 0;
    uint32 frameCount_ = 0;
    uint32 sampleRate_ = 0;
    Array<float> real_;
    Array<float> imag_;
};

// gain 행렬 항이다(입력 채널 input을 IR 채널 impulse로 convolution해 출력 output에 더한다 — 이득 1,
// UE FConvolutionReverbInitData GainMatrix).
struct ConvolutionGainEntry {
    uint8 input = 0;
    uint8 impulse = 0;
    uint8 output = 0;
};

class ROCKS_AUDIO_API PartitionedConvolution {
public:
    // impulse(null이 아니어야 한다)로 inputs → outputs convolution 상태를 만든다(제어 쪽 — 할당).
    // blockFrames는 Process 한 번의 frame 수(믹서 블록 B — 2의 거듭제곱, MaxBlockFrames 이하)다.
    // entries의 input < inputs, impulse < IR 채널, output < outputs여야 한다(최대
    // MaxConvolutionGainEntries개). 오류: 범위 밖 InvalidArgument, 할당 실패 OutOfMemory.
    [[nodiscard]] static Result<PartitionedConvolution>
    TryCreate(SharedPtr<const PartitionedImpulse> impulse, uint32 inputs, uint32 outputs,
              Span<const ConvolutionGainEntry> entries, uint32 blockFrames,
              Allocator& allocator) noexcept;

    PartitionedConvolution(PartitionedConvolution&&) noexcept = default;
    PartitionedConvolution& operator=(PartitionedConvolution&&) noexcept = default;
    PartitionedConvolution(const PartitionedConvolution&) = delete;
    PartitionedConvolution& operator=(const PartitionedConvolution&) = delete;
    ~PartitionedConvolution() noexcept = default;

    // 출력 지연(frame)이다: P ≤ B면 0, P > B면 P − B.
    uint32 LatencyFrames() const noexcept {
        return latency_;
    }

    uint32 InputCount() const noexcept {
        return inputs_;
    }

    uint32 OutputCount() const noexcept {
        return outputs_;
    }

    uint32 BlockFrames() const noexcept {
        return blockFrames_;
    }

    const PartitionedImpulse& Impulse() const noexcept {
        return *impulse_;
    }

    // inputs(InputCount개 채널, 각 frames)를 convolution해 outputs(OutputCount개, 각 frames)에 쓴다
    // (AudioRT — 무할당). frames는 BlockFrames()와 같아야 한다(assert). gain 행렬 항이 없는 출력은
    // 0이다.
    void Process(const float* const* inputs, float* const* outputs, uint32 frames) noexcept;

    // 지연선·FIFO를 지운다(출력 FIFO는 지연만큼 0으로 다시 채운다).
    void Reset() noexcept;

private:
    PartitionedConvolution(Allocator& allocator, RealFft fft) noexcept;

    // 입력 FIFO가 P만큼 찼을 때 분할 한 칸을 처리해 출력 FIFO 끝에 P frame을 더한다.
    void ProcessPartition() noexcept;

    SharedPtr<const PartitionedImpulse> impulse_;
    RealFft fft_;
    uint32 inputs_ = 0;
    uint32 outputs_ = 0;
    uint32 blockFrames_ = 0;
    uint32 partitionFrames_ = 0;
    uint32 partitionCount_ = 0;
    uint32 latency_ = 0;
    uint32 entryCount_ = 0;
    ConvolutionGainEntry entries_[MaxConvolutionGainEntries] = {};
    // 입력 채널 → 지연선 칸(쓰지 않는 입력은 NoLane)과 칸 수다.
    uint32 laneOf_[MaxClipChannels] = {};
    uint32 laneCount_ = 0;
    // 지연선 고리(칸 × 분할 × bin, re·im)와 가장 새 분할의 자리다.
    Array<float> ringReal_;
    Array<float> ringImag_;
    uint32 head_ = 0;
    // 칸마다 이전 분할 입력(P)과 입력 FIFO(P), 채운 frame 수다.
    Array<float> history_;
    Array<float> inputFifo_;
    uint32 inputFill_ = 0;
    // 출력 FIFO(출력 × 용량 고리)와 읽기 자리·든 frame 수다.
    Array<float> outputFifo_;
    uint32 outputCapacity_ = 0;
    uint32 outputRead_ = 0;
    uint32 outputCount_ = 0;
    // 2P 시간 영역 작업 칸과 누산기(re·im, P + 1)다.
    Array<float> time_;
    Array<float> accumulateReal_;
    Array<float> accumulateImag_;
};

} // namespace rocks::audio
