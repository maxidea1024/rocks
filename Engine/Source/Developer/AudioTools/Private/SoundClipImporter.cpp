#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Audio/AudioFormat.h>
#include <Audio/AudioMixerTypes.h>
#include <Audio/Decibels.h>
#include <AudioAssets/SoundClip.generated.h>
#include <AudioAssets/SoundClipImportOptions.generated.h>
#include <AudioTools/SoundClipImporter.h>
#include <AudioTools/SourceAudio.h>
#include "SourceAudioImport.h"
#include <Core/Assert.h>
#include <Core/Math/MathUtility.h>
#include <Object/ObjectRegistry.h>
#include <Platform/Memory.h>

namespace rocks {

namespace {

using audio::DecodedSourceAudio;
using audio::SourceCodec;
using audio::SourceSampleFormat;

constexpr Guid SoundClipImporterId{0x5d2a8c41e7b34f09ull, 0x9a61c3e05b7d2f14ull};

constexpr StringView SoundClipExtensions[] = {"wav", "aif", "aiff", "flac", "ogg", "opus", "mp3"};

SoundSourceCodec CodecOf(SourceCodec codec) noexcept {
    switch (codec) {
    case SourceCodec::Pcm:
        return SoundSourceCodec::Pcm;
    case SourceCodec::Flac:
        return SoundSourceCodec::Flac;
    case SourceCodec::Vorbis:
        return SoundSourceCodec::Vorbis;
    case SourceCodec::Opus:
        return SoundSourceCodec::Opus;
    case SourceCodec::Mp3:
        return SoundSourceCodec::Mp3;
    }

    return SoundSourceCodec::Pcm;
}

// 원본 표본 형식의 저장 형식이다(3.10.1절).
SoundSourceStorage StorageOf(SourceSampleFormat format) noexcept {
    switch (format) {
    case SourceSampleFormat::UInt8:
    case SourceSampleFormat::Int16:
        return SoundSourceStorage::Int16;
    case SourceSampleFormat::Int24:
        return SoundSourceStorage::Int24;
    case SourceSampleFormat::Int32:
    case SourceSampleFormat::Float32:
    case SourceSampleFormat::Float64:
    case SourceSampleFormat::Lossy:
        return SoundSourceStorage::Float32;
    }

    return SoundSourceStorage::Float32;
}

int32 Quantize(float value, float scale, int32 low, int32 high) noexcept {
    const float scaled = math::Round(value * scale);
    if (scaled <= static_cast<float>(low)) {
        return low;
    }

    if (scaled >= static_cast<float>(high)) {
        return high;
    }

    return static_cast<int32>(scaled);
}

void WriteSample(uint8* out, float value, SoundSourceStorage storage) noexcept {
    switch (storage) {
    case SoundSourceStorage::Int16: {
        const uint32 raw = static_cast<uint32>(Quantize(value, SoundSourceInt16FullScale,
                                                        SoundSourceInt16Min, SoundSourceInt16Max)) &
                           SoundSourceInt16Mask;
        out[0] = static_cast<uint8>(raw);
        out[1] = static_cast<uint8>(raw >> 8);
        return;
    }
    case SoundSourceStorage::Int24: {
        const uint32 raw = static_cast<uint32>(Quantize(value, SoundSourceInt24FullScale,
                                                        SoundSourceInt24Min, SoundSourceInt24Max)) &
                           SoundSourceInt24Mask;
        out[0] = static_cast<uint8>(raw);
        out[1] = static_cast<uint8>(raw >> 8);
        out[2] = static_cast<uint8>(raw >> 16);
        return;
    }
    case SoundSourceStorage::Float32: {
        uint32 raw = 0;
        platform::MemoryCopy(&raw, &value, sizeof(raw));
        out[0] = static_cast<uint8>(raw);
        out[1] = static_cast<uint8>(raw >> 8);
        out[2] = static_cast<uint8>(raw >> 16);
        out[3] = static_cast<uint8>(raw >> 24);
        return;
    }
    case SoundSourceStorage::None:
        return;
    }
}

} // namespace

SoundClipImporter::SoundClipImporter() noexcept {
    info_.id = SoundClipImporterId;
    info_.name = SoundClipImporterName;
    info_.version = SoundClipImporterVersion;
    info_.outputType = TypeIdOf<SoundClip>();
    info_.optionsType = TypeIdOf<SoundClipImportOptions>();
    info_.extensions = Span<const StringView>(SoundClipExtensions);
}

Result<void> SoundClipImporter::Import(AssetImportContext& context) noexcept {
    Allocator& allocator = context.Registry().ObjectAllocator();
    const Span<const AssetImportSource> sources = context.Sources();
    if (sources.Size() != 1) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    SoundClipImportOptions options;
    if (const void* given = context.Options(); given != nullptr) {
        options = *static_cast<const SoundClipImportOptions*>(given);
    }

    if (!math::IsFinite(options.normalizePeakDb) || options.normalizePeakDb < MinNormalizePeakDb ||
        options.normalizePeakDb > MaxNormalizePeakDb) {
        return context.Fail(AssetDiagnosticCode::InvalidImportOption, ErrorCode::InvalidArgument,
                            0);
    }

    const AssetImportSource& source = sources[0];
    audio_import::SourceKind kind = audio_import::SourceKind::Unknown;
    DecodedSourceAudio decoded(allocator);
    if (auto decodedSource = audio_import::DecodeImportSource(context, source, decoded, kind);
        !decodedSource) {
        return decodedSource;
    }

    const uint64 frames64 = decoded.FrameCount();
    if (frames64 == 0 || frames64 > NumericLimits<uint32>::Max()) {
        return context.Fail(AssetDiagnosticCode::InvalidSource, ErrorCode::CorruptData, 0);
    }

    const uint32 frames = static_cast<uint32>(frames64);
    const uint32 sourceChannels = decoded.ChannelCount();
    const bool downmix =
        options.channelHandling == SoundImportChannelHandling::DownmixToMono && sourceChannels > 1;
    const uint32 channels = downmix ? 1 : sourceChannels;
    // 채널 수는 1·2·4·6·8이고(UE 임포트와 같다 — mono로 줄이면 상관없다) 파일 순서를 내부 순서로
    // 바꾼다(3.50.5절). AIFF 다채널은 표준 순서가 달라 받지 않는다.
    uint32 order[audio::MaxClipChannels] = {};
    if (!downmix) {
        const audio_import::ImportOrderResult ordered =
            audio_import::ImportChannelOrder(kind, decoded, order);
        if ((kind == audio_import::SourceKind::Aiff && sourceChannels > 2) ||
            ordered == audio_import::ImportOrderResult::Unsupported) {
            return context.Fail(AssetDiagnosticCode::UnsupportedSourceFormat,
                                ErrorCode::Unsupported, sourceChannels);
        }

        // 배치 밖 위치의 마스크는 표준 순서로 받고 원래 마스크를 경고로 남긴다.
        if (ordered == audio_import::ImportOrderResult::StandardFallback) {
            if (auto warned = context.Warn(AssetDiagnosticCode::UnsupportedSourceFormat,
                                           decoded.ChannelMask());
                !warned) {
                return warned;
            }
        }
    }

    // 바꾸는 처리가 있으면 작업 버퍼에 담는다(downmix → normalize 순서, 3.36.3절).
    Array<float> work(allocator);
    const bool modifies = downmix || options.normalize;
    if (modifies) {
        if (!work.TryResize(static_cast<usize>(channels) * frames)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        for (uint32 frame = 0; frame < frames; ++frame) {
            if (downmix) {
                float sum = 0.0f;
                for (uint32 channel = 0; channel < sourceChannels; ++channel) {
                    sum += decoded.Channel(channel)[frame];
                }

                work[frame] = sum / static_cast<float>(sourceChannels);
            } else {
                for (uint32 channel = 0; channel < channels; ++channel) {
                    work[static_cast<usize>(channel) * frames + frame] =
                        decoded.Channel(order[channel])[frame];
                }
            }
        }

        if (options.normalize) {
            float peak = 0.0f;
            for (const float sample : work) {
                peak = math::Max(peak, math::Abs(sample));
            }

            // 비정규수 peak에서 float 나눗셈이 inf가 되지 않도록 double로 계산하고, 그래도
            // 비유한이면 (사실상 무음) 건너뛴다.
            const double gain =
                peak > 0.0f
                    ? static_cast<double>(audio::DecibelsToLinear(options.normalizePeakDb)) /
                          static_cast<double>(peak)
                    : 0.0;
            if (peak > 0.0f && math::IsFinite(gain)) {
                for (float& sample : work) {
                    sample = static_cast<float>(static_cast<double>(sample) * gain);
                }
            }
        }
    }

    const SoundSourceStorage storage =
        modifies ? SoundSourceStorage::Float32 : StorageOf(decoded.SampleFormat());
    const uint32 bytesPerSample = SoundSourceStorageBytes(storage);
    Array<uint8> raw(allocator);
    if (!raw.TryResize(static_cast<usize>(bytesPerSample) * channels * frames)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (uint32 channel = 0; channel < channels; ++channel) {
        const float* samples = modifies ? work.Data() + static_cast<usize>(channel) * frames
                                        : decoded.Channel(order[channel]);
        uint8* out = raw.Data() + static_cast<usize>(channel) * frames * bytesPerSample;
        for (uint32 frame = 0; frame < frames; ++frame) {
            WriteSample(out + static_cast<usize>(frame) * bytesPerSample, samples[frame], storage);
        }
    }

    auto made = context.Output({}, info_.outputType);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    const ObjectHandle main = made.Value();
    auto bulk = context.AddBulk(main, Move(raw));
    if (!bulk) {
        return Result<void>::Failure(bulk.Error());
    }

    auto borrowed = context.Registry().ResolveForWrite<SoundClip>(context.Access(), main);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    auto value = borrowed.Value().Get();
    if (!value) {
        return Result<void>::Failure(value.Error());
    }

    // 임포트 결과 필드는 매번 전부 쓴다(A2f 계약). 사용자 설정은 새 임포트·재임포트 모두 둔다.
    SoundClip& clip = *value.Value();
    clip.channelCount = channels;
    clip.sampleRate = decoded.SampleRate();
    clip.frameCount = frames;
    clip.sourceCodec = CodecOf(decoded.Codec());
    clip.hasFileLoop = false;
    clip.fileLoopBegin = 0;
    clip.fileLoopEnd = 0;
    clip.cues.Clear();
    if (options.loopFromFile) {
        const Span<const audio::SourceLoop> loops = decoded.Loops();
        if (!loops.IsEmpty() && loops[0].start < loops[0].end && loops[0].end <= frames) {
            clip.hasFileLoop = true;
            clip.fileLoopBegin = static_cast<uint32>(loops[0].start);
            clip.fileLoopEnd = static_cast<uint32>(loops[0].end);
        }

        for (const audio::SourceCue& cue : decoded.Cues()) {
            SoundCuePoint point(allocator);
            point.id = cue.id;
            point.frame = cue.frame < frames ? static_cast<uint32>(cue.frame) : frames;
            if (!point.name.TryAppend(cue.name.View()) || !clip.cues.TryPushBack(Move(point))) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }
        }
    }

    clip.source.format = storage;
    clip.source.bulk = bulk.Value();
    if (decoded.IgnoredChunks() != 0) {
        if (auto warned =
                context.Warn(AssetDiagnosticCode::IgnoredSourceChunks, decoded.IgnoredChunks());
            !warned) {
            return warned;
        }
    }

    return Result<void>::Success();
}

Result<void> RegisterSoundClipImporter(void* state, AssetImporterTable& table,
                                       Array<AssetImporterRegistration>& tokens) noexcept {
    if (state == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto reserved = tokens.TryReserve(tokens.Size() + 1); !reserved) {
        return reserved;
    }

    auto registered = table.Register(*static_cast<SoundClipImporter*>(state));
    if (!registered) {
        return Result<void>::Failure(registered.Error());
    }

    (void)tokens.TryPushBack(Move(registered.Value()));
    return Result<void>::Success();
}

} // namespace rocks
