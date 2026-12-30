#pragma once

#include <Audio/AudioEffect.h>
#include <Audio/PartitionedConvolution.h>
#include <Core/Memory/SharedPtr.h>

// convolution 리버브 효과다(Docs/Design/AudioSystem 3.56.2절 — UE FSubmixEffectConvolutionReverb·
// FEffectConvolutionReverb·FConvolutionReverb). 버스 입력을 IR 채널 배치로 바꿔(UE 입력 규칙)
// PartitionedConvolution에 넣고, 출력 O를 버스 채널로 되돌린다(downmix 2D 맵·FSimpleUpmixer 규칙·
// 위치 매칭). wet·normalization·rear bleed는 블록 ramp, dry는 체인이 더한다(DryLevel).
//
// 사용 예(제어 쪽):
//   auto impulse = PartitionedImpulse::TryCreate(source, 256, 48000, allocator);
//   AudioEffectParams params = MakeAudioEffectParams(AudioEffectKind::Convolution);
//   params.convolution.normalizationGain = DecibelsToLinear(-24.0f);
//   auto effect = CreateConvolutionEffect(params, ConvolutionEffectLayout{}, impulse.Value(),
//                                         48000, 2, 256, allocator);
namespace rocks::audio {

// 기본 분할 크기다(UE 기본 1024 — Rocks는 기본 믹서 블록과 같게 해 지연·최악 블록 몰림이 없다).
inline constexpr uint32 DefaultConvolutionPartitionFrames = 256;

// dry가 이 값 이하면 0이다(UE KINDA_SMALL_NUMBER — SubmixEffectConvolutionReverb.cpp 105).
inline constexpr float ConvolutionDryFloor = 1.0e-4f;

// 생성 때만 정하는 값이다(바꾸려면 효과를 새로 만든다 — 3.56.5절 판정). trueStereo는 IR이 정한다.
struct ConvolutionEffectLayout {
    uint32 partitionFrames = DefaultConvolutionPartitionFrames;
    // 버스 입력을 IR 채널 배치로 섞는다(UE bMixInputChannelFormatToImpulseResponseFormat — 거짓이면
    // 버스 채널을 번호로 1:1).
    bool mixInputToImpulse = true;
    // convolution 출력을 버스 배치로 섞는다(UE bMixReverbOutputToOutputChannelFormat — 거짓이면
    // 같은 위치끼리만).
    bool mixOutputToOutput = true;
};

// convolution 출력 O를 버스로 보내는 방식이다(진단 audio.buses의 output= — 3.56.7절).
enum class ConvolutionOutputMode : uint8 {
    Direct,
    Downmix,
    Upmix,
    Route
};

// 효과 하나의 채널 처리다(DescribeConvolution).
struct ConvolutionDescription {
    // convolution 입력 수 A와 출력 수 O다(IR이 없으면 0).
    uint32 inputChannels = 0;
    uint32 outputChannels = 0;
    bool monoToTrueStereo = false;
    ConvolutionOutputMode outputMode = ConvolutionOutputMode::Direct;
    uint32 latencyFrames = 0;
    uint32 partitionCount = 0;
};

// layout·impulse(null 가능)·버스 channels·blockFrames의 채널 처리를 정한다(효과 생성과 진단이 같이
// 쓴다). 오류: channels가 clip 채널 수(1·2·4·6·8)가 아님·blockFrames가 2의 거듭제곱 아님
// InvalidArgument.
ROCKS_AUDIO_API Result<ConvolutionDescription>
DescribeConvolution(const ConvolutionEffectLayout& layout, const PartitionedImpulse* impulse,
                    uint32 channels, uint32 blockFrames) noexcept;

// convolution 효과를 만든다(제어 쪽 — 할당). impulse가 null이면 wet이 무음인 효과다(UE — IR이
// 없으면 reverb 출력 0). maxFrames는 Process 한 번의 frame 수(믹서 블록 — 2의 거듭제곱)이고
// Process는 꼭 그 frame 수로 부른다(믹서 AcquireEffect가 블록과 같은지 본다).
// 오류(InvalidArgument): params.kind가 Convolution이 아님·값 검사 실패,
// sampleRate·channels(1·2·4·6·8)·maxFrames 범위 밖, layout.partitionFrames 밖, impulse의 분할
// 크기·rate가 layout·sampleRate와 다름. 할당 실패 OutOfMemory.
ROCKS_AUDIO_API Result<UniquePtr<AudioEffect>>
CreateConvolutionEffect(const AudioEffectParams& params, const ConvolutionEffectLayout& layout,
                        SharedPtr<const PartitionedImpulse> impulse, uint32 sampleRate,
                        uint32 channels, uint32 maxFrames, Allocator& allocator) noexcept;

} // namespace rocks::audio
