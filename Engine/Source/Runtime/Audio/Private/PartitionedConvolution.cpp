#include <Audio/PartitionedConvolution.h>

#include <Audio/LinearResampler.h>
#include <Base/NumericLimits.h>
#include <Core/Assert.h>
#include <Core/Move.h>
#include <Platform/Memory.h>

// 균일 분할 overlap-save convolution이다(Docs/Design/AudioSystem 3.56.3절 — UE
// UniformPartitionConvolution.cpp와 같은 수학, 입력 쪽 주파수 지연선 형태).
namespace rocks::audio {

namespace {

// 입력이 gain 행렬에 쓰이지 않는다.
constexpr uint32 NoConvolutionLane = NumericLimits<uint32>::Max();
// FFT 크기는 분할의 두 배다([이전 P, 이번 P] — overlap-save).
constexpr uint32 ConvolutionFftFactor = 2;
// true stereo가 될 수 있는 IR 채널 수다(2는 mono→true stereo — 3.56.4절).
constexpr uint32 MonoToTrueStereoChannels = 2;
constexpr uint32 TrueStereoQuadChannels = 4;
constexpr uint32 TrueStereoSurroundChannels = 8;

bool IsConvolutionTrueStereoCount(uint32 channels) noexcept {
    return channels == MonoToTrueStereoChannels || channels == TrueStereoQuadChannels ||
           channels == TrueStereoSurroundChannels;
}

bool ConvolutionIsPowerOfTwo(uint32 value) noexcept {
    return value != 0 && (value & (value - 1)) == 0;
}

// 한 채널을 targetFrames frame으로 선형 rate 변환한다(UE ISampleRateConverter와 같은 선형 보간).
// 원본 끝 뒤는 0으로 본다.
Result<void> ResampleImpulseChannel(const float* source, uint32 sourceFrames, double ratio,
                                    float* target, uint32 targetFrames,
                                    Allocator& allocator) noexcept {
    auto created = LinearResampler::TryCreate(1, ratio);
    if (!created) {
        return Result<void>::Failure(created.Error());
    }

    LinearResampler& resampler = created.Value();
    Array<float> tail(allocator);
    uint64 consumed = 0;
    uint32 produced = 0;
    while (produced < targetFrames) {
        const uint32 rest = targetFrames - produced;
        const uint32 chunk = rest < MaxBlockFrames ? rest : MaxBlockFrames;
        auto needed = resampler.InputFramesNeeded(chunk);
        if (!needed) {
            return Result<void>::Failure(needed.Error());
        }

        const uint32 want = needed.Value();
        const uint64 available = consumed < sourceFrames ? sourceFrames - consumed : 0;
        PlanarConstView input;
        input.channelCount = 1;
        input.frameCount = want;
        if (want <= available) {
            input.channels[0] = source + consumed;
        } else {
            // 끝 조각: 남은 원본 뒤를 0으로 채운 사본을 준다.
            if (!tail.TryResize(want)) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }

            platform::MemoryZero(tail.Data(), static_cast<usize>(want) * sizeof(float));
            if (available != 0) {
                platform::MemoryCopy(tail.Data(), source + consumed,
                                     static_cast<usize>(available) * sizeof(float));
            }

            input.channels[0] = tail.Data();
        }

        PlanarView output;
        output.channelCount = 1;
        output.frameCount = chunk;
        output.channels[0] = target + produced;
        auto used = resampler.Process(input, output);
        if (!used) {
            return Result<void>::Failure(used.Error());
        }

        consumed += used.Value();
        produced += chunk;
    }

    return Result<void>::Success();
}

} // namespace

uint64 ResampledImpulseFrames(uint32 frameCount, uint32 impulseRate, uint32 mixRate) noexcept {
    if (frameCount == 0 || impulseRate == 0) {
        return 0;
    }

    if (impulseRate == mixRate) {
        return frameCount;
    }

    return static_cast<uint64>(frameCount - 1) * mixRate / impulseRate + 1;
}

PartitionedImpulse::PartitionedImpulse(Allocator& allocator) noexcept
    : real_(allocator), imag_(allocator) {
}

Result<SharedPtr<const PartitionedImpulse>>
PartitionedImpulse::TryCreate(const ImpulseSource& source, uint32 partitionFrames,
                              uint32 mixSampleRate, Allocator& allocator) noexcept {
    using Created = Result<SharedPtr<const PartitionedImpulse>>;
    if (!IsValidConvolutionPartitionFrames(partitionFrames) ||
        !IsValidMixSampleRate(mixSampleRate) || source.channelCount == 0 ||
        source.channelCount > MaxClipChannels || source.channels == nullptr ||
        source.sampleRate == 0 ||
        (source.trueStereo && !IsConvolutionTrueStereoCount(source.channelCount))) {
        return Created::Failure(ErrorCode::InvalidArgument);
    }

    for (uint32 channel = 0; channel < source.channelCount; ++channel) {
        if (source.channels[channel] == nullptr) {
            return Created::Failure(ErrorCode::InvalidArgument);
        }
    }

    const double ratio =
        static_cast<double>(source.sampleRate) / static_cast<double>(mixSampleRate);
    if (ratio < MinFrameRatio || ratio > MaxFrameRatio) {
        return Created::Failure(ErrorCode::InvalidArgument);
    }

    const uint64 frames =
        ResampledImpulseFrames(source.frameCount, source.sampleRate, mixSampleRate);
    if (frames > static_cast<uint64>(MaxImpulseResponseSeconds) * mixSampleRate) {
        return Created::Failure(ErrorCode::CapacityExceeded);
    }

    PartitionedImpulse impulse(allocator);
    impulse.channelCount_ = source.channelCount;
    impulse.trueStereo_ = source.trueStereo;
    impulse.partitionFrames_ = partitionFrames;
    impulse.frameCount_ = static_cast<uint32>(frames);
    impulse.sampleRate_ = mixSampleRate;
    impulse.partitionCount_ = static_cast<uint32>((frames + partitionFrames - 1) / partitionFrames);
    const usize floats =
        static_cast<usize>(source.channelCount) * impulse.partitionCount_ * impulse.BinCount();
    if (!impulse.real_.TryResize(floats) || !impulse.imag_.TryResize(floats)) {
        return Created::Failure(ErrorCode::OutOfMemory);
    }

    if (impulse.partitionCount_ != 0) {
        auto fft = RealFft::TryCreate(partitionFrames * ConvolutionFftFactor, allocator);
        if (!fft) {
            return Created::Failure(fft.Error());
        }

        Array<float> resampled(allocator);
        Array<float> time(allocator);
        if (!time.TryResize(static_cast<usize>(partitionFrames) * ConvolutionFftFactor) ||
            (source.sampleRate != mixSampleRate && !resampled.TryResize(frames))) {
            return Created::Failure(ErrorCode::OutOfMemory);
        }

        for (uint32 channel = 0; channel < source.channelCount; ++channel) {
            const float* samples = source.channels[channel];
            if (source.sampleRate != mixSampleRate) {
                if (auto done =
                        ResampleImpulseChannel(samples, source.frameCount, ratio, resampled.Data(),
                                               impulse.frameCount_, allocator);
                    !done) {
                    return Created::Failure(done.Error());
                }

                samples = resampled.Data();
            }

            // 분할마다 [h_m, 0]의 2P FFT다(마지막 분할은 IR 끝 뒤를 0으로).
            for (uint32 partition = 0; partition < impulse.partitionCount_; ++partition) {
                const uint32 start = partition * partitionFrames;
                const uint32 rest = impulse.frameCount_ - start;
                const uint32 count = rest < partitionFrames ? rest : partitionFrames;
                platform::MemoryZero(time.Data(), time.Size() * sizeof(float));
                platform::MemoryCopy(time.Data(), samples + start,
                                     static_cast<usize>(count) * sizeof(float));
                const usize offset = impulse.Offset(channel, partition);
                fft.Value().Forward(time.Data(), impulse.real_.Data() + offset,
                                    impulse.imag_.Data() + offset);
            }
        }
    }

    auto shared = SharedPtr<PartitionedImpulse>::TryMake(allocator, Move(impulse));
    if (!shared) {
        return Created::Failure(shared.Error());
    }

    return Created::Success(SharedPtr<const PartitionedImpulse>(Move(shared.Value())));
}

PartitionedConvolution::PartitionedConvolution(Allocator& allocator, RealFft fft) noexcept
    : fft_(Move(fft)), ringReal_(allocator), ringImag_(allocator), history_(allocator),
      inputFifo_(allocator), outputFifo_(allocator), time_(allocator), accumulateReal_(allocator),
      accumulateImag_(allocator) {
}

Result<PartitionedConvolution>
PartitionedConvolution::TryCreate(SharedPtr<const PartitionedImpulse> impulse, uint32 inputs,
                                  uint32 outputs, Span<const ConvolutionGainEntry> entries,
                                  uint32 blockFrames, Allocator& allocator) noexcept {
    using Created = Result<PartitionedConvolution>;
    if (!impulse || inputs == 0 || inputs > MaxClipChannels || outputs == 0 ||
        outputs > MaxClipChannels || entries.Size() > MaxConvolutionGainEntries ||
        !ConvolutionIsPowerOfTwo(blockFrames) || blockFrames > MaxBlockFrames) {
        return Created::Failure(ErrorCode::InvalidArgument);
    }

    for (const ConvolutionGainEntry& entry : entries) {
        if (entry.input >= inputs || entry.impulse >= impulse->ChannelCount() ||
            entry.output >= outputs) {
            return Created::Failure(ErrorCode::InvalidArgument);
        }
    }

    const uint32 partitionFrames = impulse->PartitionFrames();
    auto fft = RealFft::TryCreate(partitionFrames * ConvolutionFftFactor, allocator);
    if (!fft) {
        return Created::Failure(fft.Error());
    }

    PartitionedConvolution convolution(allocator, Move(fft.Value()));
    convolution.inputs_ = inputs;
    convolution.outputs_ = outputs;
    convolution.blockFrames_ = blockFrames;
    convolution.partitionFrames_ = partitionFrames;
    convolution.partitionCount_ = impulse->PartitionCount();
    convolution.latency_ = partitionFrames > blockFrames ? partitionFrames - blockFrames : 0;
    convolution.entryCount_ = static_cast<uint32>(entries.Size());
    for (uint32 input = 0; input < MaxClipChannels; ++input) {
        convolution.laneOf_[input] = NoConvolutionLane;
    }

    for (uint32 index = 0; index < convolution.entryCount_; ++index) {
        const ConvolutionGainEntry& entry = entries[index];
        convolution.entries_[index] = entry;
        if (convolution.laneOf_[entry.input] == NoConvolutionLane) {
            convolution.laneOf_[entry.input] = convolution.laneCount_++;
        }
    }

    const usize bins = static_cast<usize>(partitionFrames) + 1;
    const usize lanes = convolution.laneCount_;
    const usize ring = lanes * convolution.partitionCount_ * bins;
    convolution.outputCapacity_ = partitionFrames > blockFrames ? partitionFrames : blockFrames;
    if (!convolution.ringReal_.TryResize(ring) || !convolution.ringImag_.TryResize(ring) ||
        !convolution.history_.TryResize(lanes * partitionFrames) ||
        !convolution.inputFifo_.TryResize(lanes * partitionFrames) ||
        !convolution.outputFifo_.TryResize(static_cast<usize>(outputs) *
                                           convolution.outputCapacity_) ||
        !convolution.time_.TryResize(static_cast<usize>(partitionFrames) * ConvolutionFftFactor) ||
        !convolution.accumulateReal_.TryResize(bins) ||
        !convolution.accumulateImag_.TryResize(bins)) {
        return Created::Failure(ErrorCode::OutOfMemory);
    }

    convolution.impulse_ = Move(impulse);
    convolution.Reset();
    return Created::Success(Move(convolution));
}

void PartitionedConvolution::Reset() noexcept {
    const auto zero = [](Array<float>& values) noexcept {
        if (values.Size() != 0) {
            platform::MemoryZero(values.Data(), values.Size() * sizeof(float));
        }
    };

    zero(ringReal_);
    zero(ringImag_);
    zero(history_);
    zero(inputFifo_);
    zero(outputFifo_);
    head_ = 0;
    inputFill_ = 0;
    outputRead_ = 0;
    // 출력 FIFO는 지연만큼 0이 든 채로 시작한다(P > B).
    outputCount_ = latency_;
}

void PartitionedConvolution::Process(const float* const* inputs, float* const* outputs,
                                     uint32 frames) noexcept {
    ROCKS_ASSERT(frames == blockFrames_);
    if (partitionCount_ == 0) {
        for (uint32 output = 0; output < outputs_; ++output) {
            platform::MemoryZero(outputs[output], static_cast<usize>(frames) * sizeof(float));
        }

        return;
    }

    uint32 offset = 0;
    while (offset < frames) {
        const uint32 room = partitionFrames_ - inputFill_;
        const uint32 rest = frames - offset;
        const uint32 take = room < rest ? room : rest;
        for (uint32 input = 0; input < inputs_; ++input) {
            const uint32 lane = laneOf_[input];
            if (lane == NoConvolutionLane) {
                continue;
            }

            float* fifo = inputFifo_.Data() + static_cast<usize>(lane) * partitionFrames_;
            platform::MemoryCopy(fifo + inputFill_, inputs[input] + offset,
                                 static_cast<usize>(take) * sizeof(float));
        }

        inputFill_ += take;
        offset += take;
        if (inputFill_ == partitionFrames_) {
            ProcessPartition();
            inputFill_ = 0;
        }
    }

    ROCKS_ASSERT(outputCount_ >= frames);
    for (uint32 output = 0; output < outputs_; ++output) {
        const float* fifo = outputFifo_.Data() + static_cast<usize>(output) * outputCapacity_;
        float* target = outputs[output];
        uint32 read = outputRead_;
        for (uint32 frame = 0; frame < frames; ++frame) {
            target[frame] = fifo[read];
            read = read + 1 == outputCapacity_ ? 0 : read + 1;
        }
    }

    outputRead_ = (outputRead_ + frames) % outputCapacity_;
    outputCount_ -= frames;
}

void PartitionedConvolution::ProcessPartition() noexcept {
    const uint32 partitionFrames = partitionFrames_;
    const uint32 partitions = partitionCount_;
    const usize bins = static_cast<usize>(partitionFrames) + 1;
    // 가장 새 분할 자리를 한 칸 앞으로 옮긴다(m번째 옛 분할은 head + m).
    head_ = head_ == 0 ? partitions - 1 : head_ - 1;
    float* time = time_.Data();
    for (uint32 lane = 0; lane < laneCount_; ++lane) {
        float* history = history_.Data() + static_cast<usize>(lane) * partitionFrames;
        const float* fifo = inputFifo_.Data() + static_cast<usize>(lane) * partitionFrames;
        platform::MemoryCopy(time, history, static_cast<usize>(partitionFrames) * sizeof(float));
        platform::MemoryCopy(time + partitionFrames, fifo,
                             static_cast<usize>(partitionFrames) * sizeof(float));
        platform::MemoryCopy(history, fifo, static_cast<usize>(partitionFrames) * sizeof(float));
        const usize at = (static_cast<usize>(lane) * partitions + head_) * bins;
        fft_.Forward(time, ringReal_.Data() + at, ringImag_.Data() + at);
    }

    const PartitionedImpulse& impulse = *impulse_;
    const float scale = 1.0f / static_cast<float>(partitionFrames * ConvolutionFftFactor);
    const uint32 write = (outputRead_ + outputCount_) % outputCapacity_;
    float* accumulateReal = accumulateReal_.Data();
    float* accumulateImag = accumulateImag_.Data();
    for (uint32 output = 0; output < outputs_; ++output) {
        float* fifo = outputFifo_.Data() + static_cast<usize>(output) * outputCapacity_;
        bool used = false;
        platform::MemoryZero(accumulateReal, bins * sizeof(float));
        platform::MemoryZero(accumulateImag, bins * sizeof(float));
        for (uint32 index = 0; index < entryCount_; ++index) {
            const ConvolutionGainEntry& entry = entries_[index];
            if (entry.output != output) {
                continue;
            }

            used = true;
            const usize laneBase = static_cast<usize>(laneOf_[entry.input]) * partitions;
            for (uint32 partition = 0; partition < partitions; ++partition) {
                uint32 slot = head_ + partition;
                slot = slot >= partitions ? slot - partitions : slot;
                const float* xr = ringReal_.Data() + (laneBase + slot) * bins;
                const float* xi = ringImag_.Data() + (laneBase + slot) * bins;
                const float* hr = impulse.Real(entry.impulse, partition);
                const float* hi = impulse.Imag(entry.impulse, partition);
                for (usize bin = 0; bin < bins; ++bin) {
                    accumulateReal[bin] += xr[bin] * hr[bin] - xi[bin] * hi[bin];
                    accumulateImag[bin] += xr[bin] * hi[bin] + xi[bin] * hr[bin];
                }
            }
        }

        uint32 at = write;
        if (!used) {
            for (uint32 frame = 0; frame < partitionFrames; ++frame) {
                fifo[at] = 0.0f;
                at = at + 1 == outputCapacity_ ? 0 : at + 1;
            }

            continue;
        }

        fft_.Inverse(accumulateReal, accumulateImag, time);
        for (uint32 frame = 0; frame < partitionFrames; ++frame) {
            fifo[at] = time[partitionFrames + frame] * scale;
            at = at + 1 == outputCapacity_ ? 0 : at + 1;
        }
    }

    outputCount_ += partitionFrames;
    ROCKS_ASSERT(outputCount_ <= outputCapacity_);
}

} // namespace rocks::audio
