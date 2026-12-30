#pragma once

#include <Core/Containers/Array.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>

// 라이트맵 UV 배치의 segment 방식 래스터 할당기다(Docs/Design/Ignis 14.7.1절, UE FAllocator2D —
// MeshUtilitiesCommon Allocator2D.h·Allocator2D.cpp). UE는 판(ELightmapUVVersion)마다 갈리는 분기가
// 있지만 판 10(ScaleByEdgesLength)이 지나는 경로만 옮긴다(Segments2D 열 탐색·Allocator2DFlipFix
// 뒤집기 포함). 결과 bit가 UE와 같도록 식과 순서를 그대로 둔다.
//
// 두 쓰임이 있다.
// - 배치 격자(FreeSegments): 행·열마다 빈 구간 목록을 둔다. 배치한 chart의 사용 구간을 빼 간다.
// - chart 래스터(UsedSegments): chart 하나를 칠한 bit와 행·열마다 사용 구간 목록을 둔다.
namespace rocks::mesh_build {

class LightmapAllocator2D {
public:
    enum class Mode : uint8 {
        // 구간이 빈 공간이다(배치 격자).
        FreeSegments,
        // 구간이 사용 공간이다(chart 래스터).
        UsedSegments
    };

    struct Rect {
        uint32 x = 0;
        uint32 y = 0;
        uint32 w = 0;
        uint32 h = 0;
    };

    struct Segment {
        uint32 start = 0;
        uint32 length = 0;
    };

    // 행 또는 열 하나다.
    struct Run {
        explicit Run(Allocator& allocator) noexcept : segments(allocator), freeLookup(allocator) {
        }

        uint32 longest = 0;
        Array<Segment> segments;
        // 칸 위치 → 찾을 첫 빈 구간 번호다(배치 격자가 구간을 뺄 때만 만든다 — UE
        // FreeSegmentsLookup).
        Array<uint16> freeLookup;
    };

    // 탐색 중 다른 방향의 결과가 더 좋은지 보는 판정이다(UE IsBestRect). rect가 지금까지의 최선보다
    // 좋으면 true다.
    struct BestRectTest {
        bool (*better)(const void* context, const Rect& rect) noexcept = nullptr;
        const void* context = nullptr;
    };

    // bit 한 word(uint64)의 bit 수와 그 log2다.
    static constexpr uint32 BitsPerWord = 64;
    static constexpr uint32 WordShift = 6;
    static_assert((1u << WordShift) == BitsPerWord);

    // 구간 조회 테이블이 uint16이라 한 변의 상한이다(UE check(Width <= MAX_uint16)).
    static constexpr uint32 MaxSide = 65535;

    // width·height는 MaxSide 이하다.
    LightmapAllocator2D(Mode mode, uint32 width, uint32 height, Allocator& allocator) noexcept;

    LightmapAllocator2D(const LightmapAllocator2D&) = delete;
    LightmapAllocator2D& operator=(const LightmapAllocator2D&) = delete;

    // bit와 행·열을 만들고 비운다(쓰기 전에 한 번). 오류: 할당 실패.
    Result<void> Initialize() noexcept;

    // 쓴 영역만 비우고 구간을 처음 상태로 돌린다. 오류: 할당 실패(배치 격자의 첫 빈 구간).
    Result<void> Clear() noexcept;

    // other(chart 래스터)를 rect 왼쪽 아래부터 놓을 첫 자리를 찾는다. 높이가 너비보다 크면 열
    // 순서로, 아니면 행 순서로 훑는다. rect의 x·y는 시작 위치다(행 순서면 y만, 열 순서면 x만 쓴다 —
    // UE와 같다). 찾으면 rect에 자리를 쓰고 true다. best가 rect(시작 위치)보다 좋으면 바로 false다.
    bool FindWithSegments(Rect& rect, const LightmapAllocator2D& other,
                          const BestRectTest& best) const noexcept;

    // other를 rect 자리에 놓는다(bit와 빈 구간). 오류: 할당 실패.
    Result<void> Alloc(const Rect& rect, const LightmapAllocator2D& other) noexcept;

    // chart 래스터의 bit에서 행·열 사용 구간을 만든다. 오류: 할당 실패.
    Result<void> CreateUsedSegments() noexcept;

    // chart 래스터를 x·y 방향으로 뒤집는다(래스터 크기 안에서). 오류: 할당 실패.
    Result<void> FlipX() noexcept;
    Result<void> FlipY() noexcept;

    // 사용 texel 수다.
    uint32 UsedTexels() const noexcept;

    // 같은 모드·크기의 other를 복사한다(쓴 영역만 — UE operator=). 오류: 할당 실패.
    Result<void> CopyFrom(const LightmapAllocator2D& other) noexcept;

    // 래스터 행 구간의 해시다(빈 행도 수 0으로 들어간다 — UE GetRasterMD5, Rocks는 BLAKE3).
    ContentHash RasterHash() const noexcept;

    uint64 GetBit(uint32 x, uint32 y) const noexcept {
        return bits_[WordIndex(x, y)] & BitMask(x);
    }

    void SetBit(uint32 x, uint32 y) noexcept {
        bits_[WordIndex(x, y)] |= BitMask(x);
        if (y >= rasterHeight_) {
            rasterHeight_ = y + 1;
        }

        if (x >= rasterWidth_) {
            rasterWidth_ = x + 1;
        }
    }

    void ClearBit(uint32 x, uint32 y) noexcept {
        bits_[WordIndex(x, y)] &= ~BitMask(x);
    }

    uint32 RasterWidth() const noexcept {
        return rasterWidth_;
    }

    uint32 RasterHeight() const noexcept {
        return rasterHeight_;
    }

    uint32 Width() const noexcept {
        return width_;
    }

    uint32 Height() const noexcept {
        return height_;
    }

private:
    usize WordIndex(uint32 x, uint32 y) const noexcept {
        return (x >> WordShift) + static_cast<usize>(y) * pitch_;
    }

    static uint64 BitMask(uint32 x) noexcept {
        return uint64{1} << (x & (BitsPerWord - 1));
    }

    bool TestOneRun(const Run& run, const Run& otherRun, uint32 offset, uint32 length,
                    uint32 resolution, uint32& failedLength) const noexcept;
    bool TestAllRows(const Rect& rect, const LightmapAllocator2D& other,
                     uint32& failedLength) const noexcept;
    bool TestAllColumns(const Rect& rect, const LightmapAllocator2D& other,
                        uint32& failedLength) const noexcept;
    Result<void> InitRuns(Array<Run>& runs, uint32 resolution, uint32 rasterSize) noexcept;
    Result<void> InitSegments() noexcept;
    Result<void> MergeRun(Run& run, const Run& otherRun, uint32 offset, uint32 length,
                          uint32 lookupSize) noexcept;
    void SortRunIndex(Array<uint16>& order, const Array<Run>& runs, uint32 count) noexcept;

    Allocator* allocator_;
    Mode mode_;
    uint32 width_;
    uint32 height_;
    uint32 pitch_;
    uint32 rasterWidth_ = 0;
    uint32 rasterHeight_ = 0;
    Array<Run> rows_;
    Array<Run> columns_;
    Array<uint64> bits_;
    // 사용 구간이 긴 행·열부터의 순서다(실패 때 큰 보폭을 얻을 가능성이 높다).
    Array<uint16> sortedRows_;
    Array<uint16> sortedColumns_;
};

} // namespace rocks::mesh_build
