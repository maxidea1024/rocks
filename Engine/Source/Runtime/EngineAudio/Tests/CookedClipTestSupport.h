#pragma once

#include <Audio/AudioMixerTypes.h>
#include <AudioTools/AudioEncoder.h>
#include <AudioTools/AudioPlatformDataWriter.h>
#include <Core/Containers/Array.h>

// 쿠킹한 clip 시험 데이터다(Docs/Design/AudioSystem 3.60.4절). EngineAudio·ScriptAudio·Ai 시험이
// 같이 쓴다.
namespace rocks::engine_audio_test {

// 스트리밍 시험 데이터의 청크 크기(byte)다.
inline constexpr uint32 StreamedClipChunkBytes = 8192;

// 표본이 모두 level인 mono PCM16 플랫폼 데이터(rate audio::DefaultMixSampleRate)다. streamed면 첫
// 청크를 재생 시작 수위로 자르고 나머지를 작은 청크로 나눈다(sidecar 시험). 실패면 빈 배열이다.
inline Array<uint8> ConstantPlatformData(Allocator& allocator, float level, uint32 frames,
                                         bool streamed = false) noexcept {
    Array<uint8> bytes(allocator);
    Array<float> samples(allocator);
    if (!samples.TryResize(frames)) {
        return bytes;
    }

    for (float& sample : samples) {
        sample = level;
    }

    audio::PlanarConstView view;
    view.channelCount = 1;
    view.frameCount = frames;
    view.channels[0] = samples.Data();
    audio::AudioPlatformDataOptions options;
    if (streamed) {
        options.targetChunkBytes = StreamedClipChunkBytes;
        options.firstChunkFrames = audio::StreamStartFrames;
    }

    audio::Pcm16AudioEncoder encoder;
    audio::EncodedAudio encoded(allocator);
    if (!encoder.Encode(view, audio::DefaultMixSampleRate, audio::DefaultAudioChannelMask(1), {},
                        encoded) ||
        !audio::WriteAudioPlatformData(encoded, options, bytes)) {
        bytes.Clear();
    }

    return bytes;
}

} // namespace rocks::engine_audio_test
