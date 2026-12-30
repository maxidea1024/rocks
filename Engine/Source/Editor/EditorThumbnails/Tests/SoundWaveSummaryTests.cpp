#include "../Private/SoundWaveSummary.h"

#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <RasterCodec/RasterDecode.h>
#include <TestSupport/Test.h>

// 소리 파형의 시험이다(Docs/Design/RocksStrata 52.6절): 세로줄의 평균과 나머지 표본, 짧은 소리,
// 채널마다의 자리, 조용한 자리, 손상된 원본.
namespace sound_wave_summary_tests_file {

using namespace rocks;
using editor::PaintSoundWave;
using editor::SoundSamplesDesc;
using editor::SoundWaveSummary;
using editor::SummarizeSoundWave;

namespace {

constexpr uint32 WaveSampleRate = 48000;
constexpr uint32 WaveImageSize = 16;
constexpr int16 HalfScale = 16384;

struct WaveSamples {
    WaveSamples() noexcept : bytes(allocator) {
    }

    void Add(int16 sample) noexcept {
        const uint16 raw = static_cast<uint16>(sample);
        CHECK(bytes.TryPushBack(static_cast<uint8>(raw & 0xFF)));
        CHECK(bytes.TryPushBack(static_cast<uint8>(raw >> 8)));
    }

    SystemAllocator allocator;
    Array<uint8> bytes;
};

SoundSamplesDesc WaveDesc(uint32 channels, uint32 frames) noexcept {
    return {.format = SoundSourceStorage::Int16,
            .channels = channels,
            .sampleRate = WaveSampleRate,
            .frames = frames};
}

} // namespace

TEST(SoundWaveSummary_AveragesEveryFrame) {
    WaveSamples samples;
    // 다섯 표본을 두 줄로 나눈다: 앞의 둘, 뒤의 셋. 부호는 상관없다.
    for (const int16 sample : {HalfScale, int16{-HalfScale}, int16{0}, int16{0}, HalfScale}) {
        samples.Add(sample);
    }

    SoundWaveSummary summary(samples.allocator);
    REQUIRE(SummarizeSoundWave(WaveDesc(1, 5), samples.bytes.View(), 2, nullptr, summary));
    CHECK(summary.channels == 1 && summary.columns == 2);
    REQUIRE(summary.means.Size() == 2);
    CHECK(summary.means[0] == 0.5f);
    CHECK(math::Abs(summary.means[1] - 0.5f / 3.0f) < 1e-6f);

    // 그림보다 짧은 소리는 표본마다 한 줄이다.
    SoundWaveSummary whole(samples.allocator);
    REQUIRE(SummarizeSoundWave(WaveDesc(1, 5), samples.bytes.View(), 256, nullptr, whole));
    CHECK(whole.columns == 5);
    REQUIRE(whole.means.Size() == 5);
    CHECK(whole.means[2] == 0.0f);
    CHECK(whole.means[4] == 0.5f);
}

TEST(SoundWaveSummary_RejectsDamagedSource) {
    WaveSamples samples;
    samples.Add(HalfScale);
    samples.Add(HalfScale);
    SoundWaveSummary summary(samples.allocator);
    const Span<const uint8> bytes = samples.bytes.View();
    CHECK(SummarizeSoundWave(WaveDesc(1, 3), bytes, 4, nullptr, summary).Error() ==
          ErrorCode::CorruptData);
    CHECK(SummarizeSoundWave(WaveDesc(0, 2), bytes, 4, nullptr, summary).Error() ==
          ErrorCode::CorruptData);
    CHECK(SummarizeSoundWave(WaveDesc(1, 0), bytes, 4, nullptr, summary).Error() ==
          ErrorCode::CorruptData);
    SoundSamplesDesc none = WaveDesc(1, 2);
    none.format = SoundSourceStorage::None;
    CHECK(SummarizeSoundWave(none, bytes, 4, nullptr, summary).Error() == ErrorCode::CorruptData);
}

TEST(SoundWaveSummary_PaintsChannelsInOwnBands) {
    WaveSamples samples;
    // 채널 0은 앞 반만 크고, 채널 1은 조용하다.
    for (const int16 sample : {int16{-32768}, int16{0}, int16{0}, int16{0}}) {
        samples.Add(sample);
    }

    SoundWaveSummary summary(samples.allocator);
    REQUIRE(
        SummarizeSoundWave(WaveDesc(2, 2), samples.bytes.View(), WaveImageSize, nullptr, summary));
    raster::RasterImage image(samples.allocator);
    image.format = raster::PixelFormat::RGBA8;
    image.width = WaveImageSize;
    image.height = WaveImageSize;
    REQUIRE(image.pixels.TryResize(static_cast<usize>(WaveImageSize) * WaveImageSize * 4));
    PaintSoundWave(summary, image);
    const auto valueAt = [&](uint32 x, uint32 y) noexcept {
        const uint8* pixel = image.pixels.Data() + (static_cast<usize>(y) * WaveImageSize + x) * 4;
        CHECK(pixel[0] == pixel[1] && pixel[1] == pixel[2] && pixel[3] == 255);
        return pixel[0];
    };
    const uint32 half = WaveImageSize / 2;
    // 가장 큰 소리는 자기 채널의 위 반을 채우고 아래 채널로 넘지 않는다.
    for (uint32 y = 0; y < half; ++y) {
        CHECK(valueAt(0, y) == 255);
    }

    CHECK(valueAt(0, half) == 0);
    // 조용한 자리는 가운데 두 픽셀이다.
    CHECK(valueAt(half, 0) == 0);
    CHECK(valueAt(half, half / 2 - 1) == 255 && valueAt(half, half / 2) == 255);
    CHECK(valueAt(half, half / 2 - 2) == 0 && valueAt(half, half / 2 + 1) == 0);
    CHECK(valueAt(0, half + half / 2) == 255);
    CHECK(valueAt(0, WaveImageSize - 1) == 0);
}

} // namespace sound_wave_summary_tests_file
