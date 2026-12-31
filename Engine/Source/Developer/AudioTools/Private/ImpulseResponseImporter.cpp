#include "SourceAudioImport.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <AudioAssets/ImpulseResponse.generated.h>
#include <AudioTools/ImpulseResponseImporter.h>
#include <AudioTools/SourceAudio.h>
#include <Base/NumericLimits.h>
#include <Core/Math/MathUtility.h>
#include <Object/ObjectRegistry.h>

// 임펄스 응답 임포터다(Docs/Design/AudioSystem 3.56.4절).
namespace rocks {

namespace {

constexpr Guid ImpulseResponseImporterId{0x3c7e91a4d2b54f68ull, 0x8b0f26e1c59a4d37ull};

// 범위 경고의 detail 배율이다(|peak| × 1000).
constexpr float ImpulsePeakDetailScale = 1000.0f;

} // namespace

ImpulseResponseImporter::ImpulseResponseImporter() noexcept {
    info_.id = ImpulseResponseImporterId;
    info_.name = ImpulseResponseImporterName;
    info_.version = ImpulseResponseImporterVersion;
    info_.outputType = TypeIdOf<ImpulseResponse>();
}

Result<void> ImpulseResponseImporter::Import(AssetImportContext& context) noexcept {
    Allocator& allocator = context.Registry().ObjectAllocator();
    const Span<const AssetImportSource> sources = context.Sources();
    if (sources.Size() != 1) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    audio_import::SourceKind kind = audio_import::SourceKind::Unknown;
    audio::DecodedSourceAudio decoded(allocator);
    if (auto decodedSource = audio_import::DecodeImportSource(context, sources[0], decoded, kind);
        !decodedSource) {
        return decodedSource;
    }

    const uint64 frames64 = decoded.FrameCount();
    if (frames64 == 0 || frames64 > NumericLimits<uint32>::Max()) {
        return context.Fail(AssetDiagnosticCode::InvalidSource, ErrorCode::CorruptData, 0);
    }

    // 채널은 clip 배치가 있는 1·2·4·6·8만 받는다(UE는 임의 수 — 07장). AIFF 다채널은 표준 순서가
    // 달라 받지 않는다(SoundClip 임포터와 같다).
    const uint32 frames = static_cast<uint32>(frames64);
    const uint32 channels = decoded.ChannelCount();
    uint32 order[audio::MaxClipChannels] = {};
    const audio_import::ImportOrderResult ordered =
        audio_import::ImportChannelOrder(kind, decoded, order);
    if ((kind == audio_import::SourceKind::Aiff && channels > 2) ||
        ordered == audio_import::ImportOrderResult::Unsupported) {
        return context.Fail(AssetDiagnosticCode::InvalidSetting, ErrorCode::Unsupported, channels);
    }

    if (ordered == audio_import::ImportOrderResult::StandardFallback) {
        if (auto warned =
                context.Warn(AssetDiagnosticCode::UnsupportedSourceFormat, decoded.ChannelMask());
            !warned) {
            return warned;
        }
    }

    Array<uint8> raw(allocator);
    if (auto reserved = raw.TryReserve(static_cast<usize>(channels) * frames * sizeof(float));
        !reserved) {
        return reserved;
    }

    float peak = 0.0f;
    for (uint32 channel = 0; channel < channels; ++channel) {
        const Span<const float> samples(decoded.Channel(order[channel]), frames);
        for (const float sample : samples) {
            peak = math::Max(peak, math::Abs(sample));
        }

        if (auto added = ImpulseResponseSamples::AppendBytes(samples, raw); !added) {
            return added;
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

    auto borrowed = context.Registry().ResolveForWrite<ImpulseResponse>(context.Access(), main);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    auto value = borrowed.Value().Get();
    if (!value) {
        return Result<void>::Failure(value.Error());
    }

    // 임포트 결과 필드는 매번 전부 쓴다(A2f 계약). 사용자 설정은 새 임포트·재임포트 모두 둔다.
    ImpulseResponse& impulse = *value.Value();
    impulse.channelCount = channels;
    impulse.sampleRate = decoded.SampleRate();
    impulse.frameCount = frames;
    impulse.samples = bulk.Value();
    if (peak > 1.0f) {
        const float scaled = peak * ImpulsePeakDetailScale;
        const uint64 detail = scaled >= static_cast<float>(NumericLimits<uint32>::Max())
                                  ? NumericLimits<uint32>::Max()
                                  : static_cast<uint64>(scaled);
        if (auto warned = context.Warn(AssetDiagnosticCode::SourceSamplesOutOfRange, detail);
            !warned) {
            return warned;
        }
    }

    if (decoded.PrimingUnknown()) {
        if (auto warned = context.Warn(AssetDiagnosticCode::SourcePrimingUnknown,
                                       static_cast<uint64>(decoded.Codec()));
            !warned) {
            return warned;
        }
    }

    if (decoded.IgnoredChunks() != 0) {
        if (auto warned =
                context.Warn(AssetDiagnosticCode::IgnoredSourceChunks, decoded.IgnoredChunks());
            !warned) {
            return warned;
        }
    }

    return Result<void>::Success();
}

Result<void> RegisterImpulseResponseImporter(void* state, AssetImporterTable& table,
                                             Array<AssetImporterRegistration>& tokens) noexcept {
    if (state == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto reserved = tokens.TryReserve(tokens.Size() + 1); !reserved) {
        return reserved;
    }

    auto registered = table.Register(*static_cast<ImpulseResponseImporter*>(state));
    if (!registered) {
        return Result<void>::Failure(registered.Error());
    }

    (void)tokens.TryPushBack(Move(registered.Value()));
    return Result<void>::Success();
}

} // namespace rocks
