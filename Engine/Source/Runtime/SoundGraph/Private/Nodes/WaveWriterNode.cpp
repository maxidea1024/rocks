#include "SoundNodeList.h"

#include <Audio/AudioSignalPatchRing.h>
#include <Core/Diagnostics/Log.h>
#include <SoundGraph/SoundGraphServices.h>

// Wave Writer 노드다(Docs/Design/AudioSystem 3.57.44절 f7f — UE Wave Writer). 설정 ints[0]은 채널
// 1–8이다. 입력 Filename Prefix(String)·Enabled(Bool)·In 0–In N−1(Audio), 출력 없음. 노드 자원이
// 생성 때(제어 쪽) 서비스 waveWriters에서 쓰기 칸을 받고 소멸 때 놓는다. 켜짐 가장자리에 Open,
// 꺼짐에 Close 사건을 넣고, 켜져 있고 열린 동안 블록을 링에 넣는다. 파일 쓰기는 제어 쪽이 한다.
namespace rocks::soundgraph::nodes {

namespace {

inline constexpr LogCategory LogSoundGraphWaveWriter{"SoundGraphWaveWriter"};
constexpr uint32 PrefixInput = 0;
constexpr uint32 EnabledInput = 1;
constexpr uint32 FirstAudioInput = 2;
constexpr int32 MaxWaveWriterChannels = 8;
constexpr StringView WaveInNames[] = {"In 0", "In 1", "In 2", "In 3",
                                      "In 4", "In 5", "In 6", "In 7"};
// UTF-8 이어지는 byte(10xxxxxx)의 위 두 비트다.
constexpr uint8 Utf8ContinuationMask = 0xC0;
constexpr uint8 Utf8ContinuationBits = 0x80;

bool IsWaveWriterChannelCount(int32 channels) noexcept {
    return channels >= 1 && channels <= MaxWaveWriterChannels;
}

struct WaveWriterResource {
    SoundGraphWaveWriterHost* host = nullptr;
    SoundGraphWaveWriterLink* link = nullptr;
};

struct WaveWriterState {
    SoundGraphWaveWriterLink* link = nullptr;
    // 마지막으로 반영한 Enabled다(가장자리 검출 — Reset이면 거짓에서 다시 시작).
    bool enabled = false;
};

Result<void> DescribeWaveWriter(const SoundNodeSettings& settings,
                                SoundNodeLayout& layout) noexcept {
    if (!IsWaveWriterChannelCount(settings.ints[0])) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    layout.AddInput("Filename Prefix", SoundPinType::String);
    layout.AddInput("Enabled", SoundPinType::Bool, SoundValue::Bool(true));
    for (int32 channel = 0; channel < settings.ints[0]; ++channel) {
        layout.AddInput(WaveInNames[channel], SoundPinType::Audio);
    }

    return Result<void>::Success();
}

usize WaveWriterResourceBytes(const SoundNodeSettings&, const SoundNodeEnvironment&) noexcept {
    return sizeof(WaveWriterResource);
}

// 쓰기 칸을 받는다(서비스·공급자가 없으면 칸 없음 — 아무것도 쓰지 않는다). 못 받으면 Warning 뒤
// 칸 없음이고, 할당 실패는 생성 실패다.
Result<void> CreateWaveWriter(void* resource, const SoundNodeSettings& settings,
                              const SoundNodeEnvironment& environment, Allocator&) noexcept {
    WaveWriterResource& writer = *ConstructAt<WaveWriterResource>(resource);
    if (environment.services == nullptr || !environment.services->waveWriters) {
        return Result<void>::Success();
    }

    SoundGraphWaveWriterHost* host = environment.services->waveWriters.Get();
    auto link = host->Acquire(static_cast<uint32>(settings.ints[0]), environment.mixRate);
    if (!link) {
        if (link.Error() == ErrorCode::OutOfMemory) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        Log::Warning(LogSoundGraphWaveWriter,
                     "Sound graph wave writer node {Node} has no writer ({Error}); it writes "
                     "nothing",
                     environment.node, ErrorCodeName(link.Error()));
        return Result<void>::Success();
    }

    writer.host = host;
    writer.link = link.Value();
    return Result<void>::Success();
}

void DestroyWaveWriter(void* resource) noexcept {
    WaveWriterResource& writer = *static_cast<WaveWriterResource*>(resource);
    if (writer.link != nullptr) {
        writer.host->Release(writer.link);
    }

    writer.~WaveWriterResource();
}

usize WaveWriterStateBytes(const SoundNodeSettings&, const SoundNodeEnvironment&) noexcept {
    return sizeof(WaveWriterState);
}

void InitWaveWriter(void* state, const SoundNodeSettings&,
                    const SoundNodeEnvironment& environment) noexcept {
    WaveWriterState& writer = *ConstructAt<WaveWriterState>(state);
    writer.link = environment.resource != nullptr
                      ? static_cast<WaveWriterResource*>(environment.resource)->link
                      : nullptr;
}

// prefix를 사건에 복사한다(SoundGraphWavePrefixBytes를 넘으면 글자 경계에서 자른다).
void CopyPrefix(const SoundGraphString* prefix, SoundGraphWaveEvent& event) noexcept {
    const StringView text = prefix != nullptr ? prefix->text.View() : StringView();
    usize bytes =
        text.ByteCount() < SoundGraphWavePrefixBytes ? text.ByteCount() : SoundGraphWavePrefixBytes;
    while (bytes < text.ByteCount() && bytes > 0 &&
           (static_cast<uint8>(text.Data()[bytes]) & Utf8ContinuationMask) ==
               Utf8ContinuationBits) {
        --bytes;
    }

    for (usize index = 0; index < bytes; ++index) {
        event.prefix[index] = text.Data()[index];
    }

    event.prefixBytes = static_cast<uint32>(bytes);
}

void ExecuteWaveWriter(void* state, const SoundNodeContext& context) noexcept {
    WaveWriterState& writer = *static_cast<WaveWriterState*>(state);
    SoundGraphWaveWriterLink* link = writer.link;
    if (link == nullptr) {
        return;
    }

    // 사건을 못 넣으면(사건 링 가득) 이 블록은 표본도 넣지 않고 다음 블록에 다시 시도한다(순서
    // 유지).
    const bool enabled = context.BoolIn(EnabledInput);
    if (enabled && !writer.enabled) {
        SoundGraphWaveEvent event;
        event.kind = SoundGraphWaveEventKind::Open;
        event.frameMark = link->framesWritten;
        CopyPrefix(context.StringIn(PrefixInput), event);
        if (!TryPushSoundGraphWaveEvent(*link, event)) {
            return;
        }

        link->open = true;
        writer.enabled = true;
    } else if (!enabled && (writer.enabled || link->open)) {
        if (link->open) {
            SoundGraphWaveEvent event;
            event.kind = SoundGraphWaveEventKind::Close;
            event.frameMark = link->framesWritten;
            if (!TryPushSoundGraphWaveEvent(*link, event)) {
                return;
            }

            link->open = false;
        }

        writer.enabled = false;
    }

    if (!writer.enabled || !link->open) {
        return;
    }

    const auto channels = static_cast<uint32>(context.settings->ints[0]);
    const float* inputs[MaxWaveWriterChannels] = {};
    for (uint32 channel = 0; channel < channels; ++channel) {
        inputs[channel] = context.AudioIn(FirstAudioInput + channel);
    }

    // 통째로 못 넣으면 링이 버리고 dropped를 센다(표지에는 넣은 frame만 센다).
    if (link->ring->Write(inputs, channels, context.frames)) {
        link->framesWritten += context.frames;
    }
}

} // namespace

const SoundNodeType WaveWriterNode{"Sound.WaveWriter",
                                   1,
                                   &DescribeWaveWriter,
                                   &WaveWriterStateBytes,
                                   &InitWaveWriter,
                                   &ExecuteWaveWriter,
                                   nullptr,
                                   nullptr,
                                   &WaveWriterResourceBytes,
                                   &CreateWaveWriter,
                                   &DestroyWaveWriter};

} // namespace rocks::soundgraph::nodes
