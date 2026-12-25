#pragma once

#include <AudioAssets/SoundClipData.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>

namespace rocks {

class WorkerTaskContext;

} // namespace rocks

namespace rocks::raster {

struct RasterImage;

} // namespace rocks::raster

// 소리의 원본 표본을 세로줄마다 줄여 파형으로 그린다(Docs/Design/RocksStrata 52.4절 13, UE
// SoundWaveThumbnailRenderer).
namespace rocks::editor {

// 원본 표본의 모양이다(SoundClip의 값 — 채널마다 이어 담은 planar).
struct SoundSamplesDesc {
    SoundSourceStorage format = SoundSourceStorage::None;
    uint32 channels = 0;
    uint32 sampleRate = 0;
    uint32 frames = 0;
};

// 세로줄마다의 소리 크기다.
struct SoundWaveSummary {
    explicit SoundWaveSummary(Allocator& allocator) noexcept : means(allocator) {
    }

    // 채널마다 columns개씩 이어 담은 표본 크기의 평균이다.
    Array<float> means;
    uint32 channels = 0;
    // 세로줄 수다. 소리가 짧으면 그림의 너비보다 적다.
    uint32 columns = 0;
};

// samples를 maxColumns개 이하의 세로줄로 줄인다. 소리 전체를 빠짐없이 나누어 담는다. 세로줄 하나씩
// 풀므로 긴 소리도 원본만큼의 메모리를 더 쓰지 않는다. context가 있으면 세로줄마다 취소를 본다.
// 오류: 크기가 desc와 맞지 않거나 표본이 유한하지 않음 CorruptData, 취소 Cancelled, 할당 실패.
// maxColumns는 1 이상이다.
Result<void> SummarizeSoundWave(const SoundSamplesDesc& desc, Span<const uint8> samples,
                                uint32 maxColumns, const WorkerTaskContext* context,
                                SoundWaveSummary& out) noexcept;

// summary를 검은 바탕에 흰 파형으로 그린다. 그림을 채널 수만큼 위에서 아래로 나누고, 채널마다
// 가운데에서 위아래로 같은 길이를 칠한다. 조용한 자리도 두 픽셀은 칠한다. image는 크기가 정해진
// RGBA8이다.
void PaintSoundWave(const SoundWaveSummary& summary, raster::RasterImage& image) noexcept;

} // namespace rocks::editor
