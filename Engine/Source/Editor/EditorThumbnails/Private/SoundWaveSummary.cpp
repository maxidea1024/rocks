#include "SoundWaveSummary.h"

#include <AudioAssets/SoundClip.h>
#include <AudioAssets/SoundPcm.h>
#include <Core/Assert.h>
#include <Core/Math/MathUtility.h>
#include <RasterCodec/RasterDecode.h>
#include <Task/WorkerScheduler.h>

namespace rocks::editor {

namespace {

constexpr usize SoundImageChannels = 4;
// 조용한 자리의 파형 반 높이(픽셀)다. 합쳐서 두 픽셀이다(가운데가 픽셀 경계라 한 픽셀이면 흐리다).
constexpr double SoundWaveMinHalf = 1.0;

// samples(채널 하나의 표본 frames개)의 크기 평균이다.
Result<float> MeanMagnitude(Allocator& allocator, const SoundSamplesDesc& desc,
                            Span<const uint8> samples, uint32 frames) noexcept {
    auto pcm = DecodeSoundClipSource(allocator, desc.format, 1, desc.sampleRate, frames, samples);
    if (!pcm) {
        return Result<float>::Failure(pcm.Error());
    }

    double sum = 0.0;
    for (const float sample : pcm.Value()->Channel(0)) {
        sum += math::Abs(sample);
    }

    return Result<float>::Success(static_cast<float>(sum / frames));
}

// [top, bottom)이 픽셀 y를 덮은 정도(0–1)다.
double RowCoverage(double top, double bottom, uint32 y) noexcept {
    return math::Clamp(math::Min(bottom, y + 1.0) - math::Max(top, static_cast<double>(y)), 0.0,
                       1.0);
}

} // namespace

Result<void> SummarizeSoundWave(const SoundSamplesDesc& desc, Span<const uint8> samples,
                                uint32 maxColumns, const WorkerTaskContext* context,
                                SoundWaveSummary& out) noexcept {
    ROCKS_ASSERT(maxColumns > 0);
    const uint32 sampleBytes = SoundSourceStorageBytes(desc.format);
    if (sampleBytes == 0 || desc.channels == 0 || desc.frames == 0) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    const uint64 channelBytes = static_cast<uint64>(desc.frames) * sampleBytes;
    if (samples.Size() % desc.channels != 0 || samples.Size() / desc.channels != channelBytes) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    Allocator& allocator = out.means.GetAllocator();
    const uint32 columns = math::Min(maxColumns, desc.frames);
    out.means.Clear();
    if (auto sized = out.means.TryEnsureCapacity(static_cast<usize>(columns) * desc.channels);
        !sized) {
        return sized;
    }

    for (uint32 channel = 0; channel < desc.channels; ++channel) {
        for (uint32 column = 0; column < columns; ++column) {
            if (context != nullptr && context->IsCancellationRequested()) {
                return Result<void>::Failure(ErrorCode::Cancelled);
            }

            const uint64 first = static_cast<uint64>(desc.frames) * column / columns;
            const uint64 last = static_cast<uint64>(desc.frames) * (column + 1) / columns;
            const uint32 count = static_cast<uint32>(last - first);
            const usize offset = static_cast<usize>(channelBytes * channel + first * sampleBytes);
            auto mean =
                MeanMagnitude(allocator, desc,
                              samples.Mid(offset, static_cast<usize>(count) * sampleBytes), count);
            if (!mean) {
                return Result<void>::Failure(mean.Error());
            }

            if (auto added = out.means.TryPushBack(mean.Value()); !added) {
                return added;
            }
        }
    }

    out.channels = desc.channels;
    out.columns = columns;
    return Result<void>::Success();
}

void PaintSoundWave(const SoundWaveSummary& summary, raster::RasterImage& image) noexcept {
    ROCKS_ASSERT(summary.channels > 0 && summary.columns > 0);
    const double halfBand = image.height * 0.5 / summary.channels;
    for (uint32 y = 0; y < image.height; ++y) {
        const uint32 channel =
            static_cast<uint32>(static_cast<uint64>(y) * summary.channels / image.height);
        const double center = halfBand * (2.0 * channel + 1.0);
        for (uint32 x = 0; x < image.width; ++x) {
            const usize column = static_cast<usize>(x) * summary.columns / image.width;
            const float mean =
                summary.means[static_cast<usize>(channel) * summary.columns + column];
            // 1을 넘는 표본도 자기 채널의 자리를 넘지 않는다.
            const double half =
                math::Max(math::Min(static_cast<double>(mean), 1.0) * halfBand, SoundWaveMinHalf);
            const double covered = RowCoverage(center - half, center + half, y);
            const uint8 value = static_cast<uint8>(covered * 255.0 + 0.5);
            uint8* pixel = image.pixels.Data() +
                           (static_cast<usize>(y) * image.width + x) * SoundImageChannels;
            pixel[0] = value;
            pixel[1] = value;
            pixel[2] = value;
            pixel[3] = 255;
        }
    }
}

} // namespace rocks::editor
