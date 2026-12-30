#include <Audio/ConvolutionEffect.h>

#include <Audio/ChannelMap.h>
#include <Core/Assert.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Platform/Memory.h>

// convolution 리버브 효과다(Docs/Design/AudioSystem 3.56.2절 — UE EffectConvolutionReverb.cpp
// 입력·gain 행렬, ConvolutionReverb.cpp 출력 변환, SubmixChannelFormatConverter.cpp
// FSimpleUpmixer).
namespace rocks::audio {

namespace {

// mono → stereo 업믹스 이득(UE FSimpleUpmixer — 등전력 0.707, 2D 맵의 0.5와 다르다)이다.
constexpr float ConvolutionMonoUpmixGain = 0.707f;
// side → back 업믹스에서 출력에 side도 있을 때 두 칸 이득이다(UE — 7.1 bed를 5.1로 내릴 때 대비).
constexpr float ConvolutionSideBackSplitGain = 0.5f;
// bleed 보상 이득 식의 surround → stereo 다운믹스 이득이다(UE UpdateOutputGain 0.707f).
constexpr float ConvolutionBleedMixdownGain = 0.707f;
// bleed 합을 stereo 두 칸으로 나눈다(UE "Normalize for stereo mixdown").
constexpr float ConvolutionBleedStereoDivisor = 2.0f;
// mono→true stereo IR(2채널)과 true stereo 입력 수다.
constexpr uint32 ConvolutionStereoChannels = 2;

bool IsPowerOfTwoFrames(uint32 value) noexcept {
    return value != 0 && (value & (value - 1)) == 0;
}

// front 채널의 rear bleed 대상이다(UE PairedRearChannelTypes — flip이면 반대쪽, FC 대상인 BC·TC는
// Rocks 배치에 없다).
uint32 BleedTargets(AudioChannel front, bool flip, AudioChannel (&targets)[2]) noexcept {
    const bool left = front == AudioChannel::FrontLeft;
    const bool right = front == AudioChannel::FrontRight;
    if (!left && !right) {
        return 0;
    }

    const bool toLeft = left != flip;
    targets[0] = toLeft ? AudioChannel::BackLeft : AudioChannel::BackRight;
    targets[1] = toLeft ? AudioChannel::SideLeft : AudioChannel::SideRight;
    return 2;
}

class ConvolutionEffect final : public AudioEffect {
public:
    ConvolutionEffect(Allocator& allocator, uint32 channels, uint32 blockFrames,
                      const ConvolutionDescription& description,
                      const ConvolutionEffectLayout& layout) noexcept
        : inputScratch_(allocator), outputScratch_(allocator), channels_(channels),
          blockFrames_(blockFrames), description_(description), layout_(layout) {
    }

    // 지연선·scratch·채널 행렬을 만든다(생성 직후 한 번 — 할당).
    Result<void> Initialize(SharedPtr<const PartitionedImpulse> impulse,
                            const ConvolutionEffectParams& params, Allocator& allocator) noexcept;

    AudioEffectKind Kind() const noexcept override {
        return AudioEffectKind::Convolution;
    }

    void SetParameters(const AudioEffectParams& params) noexcept override;

    void Process(const PlanarConstView& input, const PlanarConstView* key,
                 const PlanarView& output) noexcept override;

    float DryLevel() const noexcept override {
        if (params_.bypass) {
            return 1.0f;
        }

        return params_.dryLevel > ConvolutionDryFloor ? params_.dryLevel : 0.0f;
    }

    uint32 Channels() const noexcept override {
        return channels_;
    }

    uint32 MaxFrames() const noexcept override {
        return blockFrames_;
    }

    void Reset() noexcept override;

    uint32 TailFrames() const noexcept override {
        if (convolution_.Get() == nullptr) {
            return 0;
        }

        return convolution_->Impulse().FrameCount() + convolution_->LatencyFrames();
    }

private:
    // 정적 출력 행렬(위치 매칭·downmix·upmix)과 입력 행렬을 만든다.
    Result<void> BuildMatrices() noexcept;

    // params_로 목표 유효 행렬(출력 행렬 + bleed) × wet × normalization × 보상 이득을 만든다.
    void UpdateTarget() noexcept;

    UniquePtr<PartitionedConvolution> convolution_;
    Array<float> inputScratch_;
    Array<float> outputScratch_;
    uint32 channels_ = 0;
    uint32 blockFrames_ = 0;
    ConvolutionDescription description_;
    ConvolutionEffectLayout layout_;
    ChannelLayout busLayout_ = ChannelLayout::Stereo;
    ChannelLayout outputLayout_ = ChannelLayout::Stereo;
    ConvolutionEffectParams params_;
    // 입력 행렬 [버스 칸][A 칸](identity면 쓰지 않는다)이다.
    bool inputIdentity_ = true;
    float inputMatrix_[MaxOutputChannels][MaxClipChannels] = {};
    // 출력 정적 행렬 [O 칸][버스 칸], 지금(블록 시작)·목표 유효 행렬이다.
    float baseMatrix_[MaxClipChannels][MaxOutputChannels] = {};
    float currentMatrix_[MaxClipChannels][MaxOutputChannels] = {};
    float targetMatrix_[MaxClipChannels][MaxOutputChannels] = {};
};

Result<void> ConvolutionEffect::BuildMatrices() noexcept {
    const uint32 inputs = description_.inputChannels;
    const uint32 outputs = description_.outputChannels;
    ChannelLayout inputLayout = ChannelLayout::Mono;
    if (!ClipLayoutForChannels(channels_, busLayout_) ||
        !ClipLayoutForChannels(inputs, inputLayout) ||
        !ClipLayoutForChannels(outputs, outputLayout_)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 입력: IR 배치로 섞으면 2D 채널 맵(UE Get2DChannelMap), 같은 수거나 섞지 않으면 번호 1:1.
    inputIdentity_ = !layout_.mixInputToImpulse || inputs == channels_;
    if (!inputIdentity_) {
        ChannelMapMatrix map;
        if (auto made = Make2DChannelMap(channels_, inputLayout, false, map); !made) {
            return made;
        }

        for (uint32 bus = 0; bus < channels_; ++bus) {
            for (uint32 input = 0; input < inputs; ++input) {
                inputMatrix_[bus][input] = map.gains[bus][input];
            }
        }
    }

    switch (description_.outputMode) {
    case ConvolutionOutputMode::Direct:
        for (uint32 output = 0; output < outputs; ++output) {
            baseMatrix_[output][output] = 1.0f;
        }

        break;
    case ConvolutionOutputMode::Downmix: {
        ChannelMapMatrix map;
        if (auto made = Make2DChannelMap(outputs, busLayout_, false, map); !made) {
            return made;
        }

        for (uint32 output = 0; output < outputs; ++output) {
            for (uint32 bus = 0; bus < channels_; ++bus) {
                baseMatrix_[output][bus] = map.gains[output][bus];
            }
        }

        break;
    }
    case ConvolutionOutputMode::Route:
        // UE FSimpleRouter: 같은 위치끼리, 버스에 없는 위치는 버린다.
        for (uint32 output = 0; output < outputs; ++output) {
            const uint32 bus = ChannelIndexOf(busLayout_, ChannelAt(outputLayout_, output));
            if (bus < channels_) {
                baseMatrix_[output][bus] = 1.0f;
            }
        }

        break;
    case ConvolutionOutputMode::Upmix: {
        // UE GetSimpleUpmixerStaticMixEntries. 업믹스 버스는 늘 FL·FR이 있다(Stereo 이상).
        if (outputs == 1) {
            baseMatrix_[0][ChannelIndexOf(busLayout_, AudioChannel::FrontLeft)] =
                ConvolutionMonoUpmixGain;
            baseMatrix_[0][ChannelIndexOf(busLayout_, AudioChannel::FrontRight)] =
                ConvolutionMonoUpmixGain;
            break;
        }

        for (uint32 output = 0; output < outputs; ++output) {
            const uint32 bus = ChannelIndexOf(busLayout_, ChannelAt(outputLayout_, output));
            if (bus < channels_) {
                baseMatrix_[output][bus] = 1.0f;
            }
        }

        // side만 있는 O → back이 있는 버스: side → back 1(버스에 side도 있으면 두 칸 0.5·0.5).
        const bool sideToBack = HasChannel(outputLayout_, AudioChannel::SideLeft) &&
                                !HasChannel(outputLayout_, AudioChannel::BackLeft) &&
                                HasChannel(busLayout_, AudioChannel::BackLeft);
        if (sideToBack) {
            const AudioChannel sides[] = {AudioChannel::SideLeft, AudioChannel::SideRight};
            const AudioChannel backs[] = {AudioChannel::BackLeft, AudioChannel::BackRight};
            for (uint32 side = 0; side < 2; ++side) {
                const uint32 from = ChannelIndexOf(outputLayout_, sides[side]);
                const uint32 back = ChannelIndexOf(busLayout_, backs[side]);
                const uint32 same = ChannelIndexOf(busLayout_, sides[side]);
                if (same < channels_) {
                    baseMatrix_[from][same] = ConvolutionSideBackSplitGain;
                    baseMatrix_[from][back] = ConvolutionSideBackSplitGain;
                } else {
                    baseMatrix_[from][back] = 1.0f;
                }
            }
        }

        break;
    }
    }

    return Result<void>::Success();
}

void ConvolutionEffect::UpdateTarget() noexcept {
    const uint32 outputs = description_.outputChannels;
    float matrix[MaxClipChannels][MaxOutputChannels] = {};
    for (uint32 output = 0; output < outputs; ++output) {
        for (uint32 bus = 0; bus < channels_; ++bus) {
            matrix[output][bus] = baseMatrix_[output][bus];
        }
    }

    // rear bleed(업믹스만 — UE FSimpleUpmixer SetRearChannelBleed·UpdateOutputGain): front 칸마다
    // 버스에 있는 rear 칸에 bleed를 더하고, 쌍이 있으면 출력 전체에 보상 이득을 곱한다.
    float outputGain = 1.0f;
    if (description_.outputMode == ConvolutionOutputMode::Upmix && outputs > 1) {
        uint32 pairs = 0;
        for (uint32 output = 0; output < outputs; ++output) {
            AudioChannel targets[2] = {};
            const uint32 count =
                BleedTargets(ChannelAt(outputLayout_, output), params_.rearFlip, targets);
            for (uint32 index = 0; index < count; ++index) {
                const uint32 bus = ChannelIndexOf(busLayout_, targets[index]);
                if (bus < channels_) {
                    matrix[output][bus] += params_.rearBleed;
                    ++pairs;
                }
            }
        }

        if (pairs != 0) {
            // UE는 합 대신 마지막 쌍 값을 쓰는 결함이 있다(SCF 615 `=`) — Rocks는 쌍 합을 stereo 두
            // 칸으로 나눈 평균이다(07장).
            const float average = static_cast<float>(pairs) * math::Abs(params_.rearBleed) /
                                  ConvolutionBleedStereoDivisor;
            if (params_.rearFlip) {
                const float scaled = ConvolutionBleedMixdownGain * average;
                outputGain = 1.0f / math::Sqrt(1.0f + scaled * scaled);
            } else {
                outputGain = 1.0f / math::Max(1.0f, 1.0f + ConvolutionBleedMixdownGain * average);
            }

            outputGain = math::Min(1.0f, outputGain);
        }
    }

    const float scale =
        params_.bypass ? 0.0f : params_.wetLevel * params_.normalizationGain * outputGain;
    for (uint32 output = 0; output < MaxClipChannels; ++output) {
        for (uint32 bus = 0; bus < MaxOutputChannels; ++bus) {
            targetMatrix_[output][bus] = matrix[output][bus] * scale;
        }
    }
}

Result<void> ConvolutionEffect::Initialize(SharedPtr<const PartitionedImpulse> impulse,
                                           const ConvolutionEffectParams& params,
                                           Allocator& allocator) noexcept {
    params_ = params;
    if (impulse) {
        if (auto built = BuildMatrices(); !built) {
            return built;
        }

        // gain 행렬(UE CreateConvolutionReverbInitData — 모노 버스 + mono→true stereo는 쌍을 쓴다,
        // 07장). 입력이 없는 항은 뺀다(섞지 않는 모노 버스 + true stereo).
        const uint32 inputs = description_.inputChannels;
        const uint32 outputs = description_.outputChannels;
        const uint32 impulses = impulse->ChannelCount();
        ConvolutionGainEntry entries[MaxConvolutionGainEntries] = {};
        uint32 count = 0;
        const auto add = [&](uint32 input, uint32 ir, uint32 output) noexcept {
            if (input < inputs && ir < impulses && output < outputs &&
                count < MaxConvolutionGainEntries) {
                entries[count++] = ConvolutionGainEntry{
                    static_cast<uint8>(input), static_cast<uint8>(ir), static_cast<uint8>(output)};
            }
        };

        if (description_.monoToTrueStereo) {
            add(0, 0, 0);
            add(0, 1, 1);
        } else if (impulse->TrueStereo()) {
            const uint32 pairs = impulses / 2;
            for (uint32 pair = 0; pair < pairs; ++pair) {
                add(0, pair, pair);
                add(1, pairs + pair, pair);
            }
        } else if (inputs == 1) {
            add(0, 0, 0);
        } else {
            uint32 shared = inputs < outputs ? inputs : outputs;
            shared = shared < impulses ? shared : impulses;
            for (uint32 index = 0; index < shared; ++index) {
                add(index, index, index);
            }
        }

        auto made = PartitionedConvolution::TryCreate(
            Move(impulse), inputs, outputs, Span<const ConvolutionGainEntry>(entries, count),
            blockFrames_, allocator);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        auto owned = UniquePtr<PartitionedConvolution>::TryMake(allocator, Move(made.Value()));
        if (!owned) {
            return Result<void>::Failure(owned.Error());
        }

        convolution_ = Move(owned.Value());
        const usize frames = blockFrames_;
        if (!inputScratch_.TryResize(static_cast<usize>(inputs) * frames) ||
            !outputScratch_.TryResize(static_cast<usize>(outputs) * frames)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    UpdateTarget();
    Reset();
    return Result<void>::Success();
}

void ConvolutionEffect::SetParameters(const AudioEffectParams& params) noexcept {
    ROCKS_ASSERT(params.kind == AudioEffectKind::Convolution);
    const bool wasBypassed = params_.bypass;
    params_ = params.convolution;
    UpdateTarget();
    // bypass가 풀리면 상태를 지우고 시작한다(옛 꼬리를 내지 않는다 — UE는 멈춘 상태가 옛 꼬리를
    // 낸다, 07장).
    if (wasBypassed && !params_.bypass) {
        Reset();
    }
}

void ConvolutionEffect::Reset() noexcept {
    if (convolution_.Get() != nullptr) {
        convolution_->Reset();
    }

    for (uint32 output = 0; output < MaxClipChannels; ++output) {
        for (uint32 bus = 0; bus < MaxOutputChannels; ++bus) {
            currentMatrix_[output][bus] = targetMatrix_[output][bus];
        }
    }
}

void ConvolutionEffect::Process(const PlanarConstView& input, const PlanarConstView* key,
                                const PlanarView& output) noexcept {
    (void)key;
    const uint32 frames = output.frameCount;
    ROCKS_ASSERT(frames == blockFrames_ && input.frameCount == frames);
    ROCKS_ASSERT(input.channelCount == channels_ && output.channelCount == channels_);
    for (uint32 bus = 0; bus < channels_; ++bus) {
        platform::MemoryZero(output.channels[bus], static_cast<usize>(frames) * sizeof(float));
    }

    // bypass·IR 없음: wet 0(dry는 체인이 더한다), convolution을 돌리지 않는다.
    if (params_.bypass || convolution_.Get() == nullptr) {
        return;
    }

    const uint32 inputs = description_.inputChannels;
    const uint32 outputs = description_.outputChannels;
    const float* convolutionInputs[MaxClipChannels] = {};
    for (uint32 index = 0; index < inputs; ++index) {
        if (inputIdentity_) {
            convolutionInputs[index] = input.channels[index];
            continue;
        }

        float* mixed = inputScratch_.Data() + static_cast<usize>(index) * frames;
        platform::MemoryZero(mixed, static_cast<usize>(frames) * sizeof(float));
        for (uint32 bus = 0; bus < channels_; ++bus) {
            const float gain = inputMatrix_[bus][index];
            if (gain == 0.0f) {
                continue;
            }

            const float* from = input.channels[bus];
            for (uint32 frame = 0; frame < frames; ++frame) {
                mixed[frame] += from[frame] * gain;
            }
        }

        convolutionInputs[index] = mixed;
    }

    float* convolutionOutputs[MaxClipChannels] = {};
    for (uint32 index = 0; index < outputs; ++index) {
        convolutionOutputs[index] = outputScratch_.Data() + static_cast<usize>(index) * frames;
    }

    convolution_->Process(convolutionInputs, convolutionOutputs, frames);
    // 출력 변환·bleed·wet·normalization·보상 이득은 유효 행렬 하나를 블록 ramp로 건다.
    for (uint32 from = 0; from < outputs; ++from) {
        PlanarConstView source;
        source.channelCount = 1;
        source.frameCount = frames;
        source.channels[0] = convolutionOutputs[from];
        for (uint32 bus = 0; bus < channels_; ++bus) {
            const float start = currentMatrix_[from][bus];
            const float end = targetMatrix_[from][bus];
            currentMatrix_[from][bus] = end;
            if (start == 0.0f && end == 0.0f) {
                continue;
            }

            PlanarView target;
            target.channelCount = 1;
            target.frameCount = frames;
            target.channels[0] = output.channels[bus];
            MixAddRamp(target, source, start, end);
        }
    }
}

} // namespace

Result<ConvolutionDescription> DescribeConvolution(const ConvolutionEffectLayout& layout,
                                                   const PartitionedImpulse* impulse,
                                                   uint32 channels, uint32 blockFrames) noexcept {
    using Described = Result<ConvolutionDescription>;
    if (!IsSupportedClipChannelCount(channels) || !IsPowerOfTwoFrames(blockFrames) ||
        blockFrames > MaxBlockFrames) {
        return Described::Failure(ErrorCode::InvalidArgument);
    }

    ConvolutionDescription description;
    if (impulse == nullptr) {
        return Described::Success(description);
    }

    const uint32 impulses = impulse->ChannelCount();
    const bool trueStereo = impulse->TrueStereo();
    description.monoToTrueStereo = trueStereo && impulses == ConvolutionStereoChannels;
    // 입력 수 A(UE ECR 112–141)와 출력 수 O(UE ECR 145–158)다.
    if (layout.mixInputToImpulse) {
        description.inputChannels = description.monoToTrueStereo ? 1u
                                    : trueStereo                 ? ConvolutionStereoChannels
                                                                 : impulses;
    } else {
        description.inputChannels = channels;
    }

    description.outputChannels = description.monoToTrueStereo ? ConvolutionStereoChannels
                                 : trueStereo                 ? impulses / 2
                                                              : impulses;
    const uint32 outputs = description.outputChannels;
    if (outputs == channels) {
        description.outputMode = ConvolutionOutputMode::Direct;
    } else if (!layout.mixOutputToOutput) {
        description.outputMode = ConvolutionOutputMode::Route;
    } else {
        description.outputMode =
            outputs > channels ? ConvolutionOutputMode::Downmix : ConvolutionOutputMode::Upmix;
    }

    const uint32 partitionFrames = impulse->PartitionFrames();
    description.latencyFrames = partitionFrames > blockFrames ? partitionFrames - blockFrames : 0;
    description.partitionCount = impulse->PartitionCount();
    return Described::Success(description);
}

Result<UniquePtr<AudioEffect>>
CreateConvolutionEffect(const AudioEffectParams& params, const ConvolutionEffectLayout& layout,
                        SharedPtr<const PartitionedImpulse> impulse, uint32 sampleRate,
                        uint32 channels, uint32 maxFrames, Allocator& allocator) noexcept {
    using Created = Result<UniquePtr<AudioEffect>>;
    if (params.kind != AudioEffectKind::Convolution || !ValidateAudioEffectParams(params) ||
        !IsValidMixSampleRate(sampleRate) ||
        !IsValidConvolutionPartitionFrames(layout.partitionFrames)) {
        return Created::Failure(ErrorCode::InvalidArgument);
    }

    if (impulse && (impulse->PartitionFrames() != layout.partitionFrames ||
                    impulse->SampleRate() != sampleRate)) {
        return Created::Failure(ErrorCode::InvalidArgument);
    }

    auto described = DescribeConvolution(layout, impulse.Get(), channels, maxFrames);
    if (!described) {
        return Created::Failure(described.Error());
    }

    auto made = UniquePtr<ConvolutionEffect>::TryMake(allocator, allocator, channels, maxFrames,
                                                      described.Value(), layout);
    if (!made) {
        return Created::Failure(made.Error());
    }

    if (auto initialized = made.Value()->Initialize(Move(impulse), params.convolution, allocator);
        !initialized) {
        return Created::Failure(initialized.Error());
    }

    return Created::Success(UniquePtr<AudioEffect>(Move(made.Value())));
}

} // namespace rocks::audio
