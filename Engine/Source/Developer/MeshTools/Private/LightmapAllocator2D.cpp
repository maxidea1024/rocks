#include "LightmapAllocator2D.h"

#include <Base/NumericLimits.h>
#include <ContentHashing/Blake3Hasher.h>
#include <Core/Algorithms.h>
#include <Core/Assert.h>
#include <Core/Math/MathUtility.h>
#include <Platform/Memory.h>

// UE FAllocator2D(Allocator2D.cpp)의 판 10 경로다. 함수 이름·순서는 UE와 맞춘다.
namespace rocks::mesh_build {

namespace {

// 사용 구간을 아직 시작하지 않음 표지다.
constexpr int64 NoUsedStart = -1;

// 빈 구간이 이보다 많을 때만 구간 조회 테이블을 쓴다(UE LoopkupThreshold — 그 아래는 선형 훑기가
// cache miss보다 싸다).
constexpr usize FreeLookupThreshold = 16;

// 모든 bit가 켜진 word다.
constexpr uint64 FullWord = NumericLimits<uint64>::Max();

Result<void> AddUsedSegment(LightmapAllocator2D::Run& run, uint32 start, uint32 length) noexcept {
    if (auto pushed = run.segments.TryPushBack(LightmapAllocator2D::Segment{start, length});
        !pushed) {
        return pushed;
    }

    if (length > run.longest) {
        run.longest = length;
    }

    return Result<void>::Success();
}

Result<void> CopyRun(LightmapAllocator2D::Run& target,
                     const LightmapAllocator2D::Run& source) noexcept {
    target.longest = source.longest;
    target.segments.Clear();
    if (auto appended = target.segments.TryAppend(source.segments.View()); !appended) {
        return appended;
    }

    target.freeLookup.Clear();
    return target.freeLookup.TryAppend(source.freeLookup.View());
}

Result<void> MakeRuns(Array<LightmapAllocator2D::Run>& runs, uint32 count,
                      Allocator& allocator) noexcept {
    if (auto reserved = runs.TryReserve(count); !reserved) {
        return reserved;
    }

    for (uint32 index = 0; index < count; ++index) {
        if (auto made = runs.TryEmplaceBack(allocator); !made) {
            return Result<void>::Failure(made.Error());
        }
    }

    return Result<void>::Success();
}

Result<void> MakeOrder(Array<uint16>& order, uint32 count) noexcept {
    if (auto resized = order.TryResize(count); !resized) {
        return resized;
    }

    for (uint32 index = 0; index < count; ++index) {
        order[index] = static_cast<uint16>(index);
    }

    return Result<void>::Success();
}

} // namespace

LightmapAllocator2D::LightmapAllocator2D(Mode mode, uint32 width, uint32 height,
                                         Allocator& allocator) noexcept
    : allocator_(&allocator), mode_(mode), width_(width), height_(height),
      pitch_((width + BitsPerWord - 1) / BitsPerWord), rows_(allocator), columns_(allocator),
      bits_(allocator), sortedRows_(allocator), sortedColumns_(allocator) {
    ROCKS_ASSERT(width <= MaxSide && height <= MaxSide);
}

Result<void> LightmapAllocator2D::Initialize() noexcept {
    // 한 칸 더 둔다(UE와 같이 word 경계 너머 읽기를 막는다).
    if (auto resized = bits_.TryResize(static_cast<usize>(pitch_) * height_ + 1); !resized) {
        return resized;
    }

    if (auto made = MakeRuns(rows_, height_, *allocator_); !made) {
        return made;
    }

    if (auto made = MakeRuns(columns_, width_, *allocator_); !made) {
        return made;
    }

    if (auto made = MakeOrder(sortedRows_, height_); !made) {
        return made;
    }

    if (auto made = MakeOrder(sortedColumns_, width_); !made) {
        return made;
    }

    return Clear();
}

Result<void> LightmapAllocator2D::Clear() noexcept {
    if (auto initialized = InitSegments(); !initialized) {
        return initialized;
    }

    platform::MemoryZero(bits_.Data(), static_cast<usize>(pitch_) * rasterHeight_ * sizeof(uint64));
    rasterWidth_ = 0;
    rasterHeight_ = 0;
    return Result<void>::Success();
}

Result<void> LightmapAllocator2D::CopyFrom(const LightmapAllocator2D& other) noexcept {
    if (&other == this) {
        return Result<void>::Success();
    }

    ROCKS_ASSERT(mode_ == other.mode_ && width_ == other.width_ && height_ == other.height_);

    platform::MemoryCopy(bits_.Data(), other.bits_.Data(),
                         static_cast<usize>(pitch_) * other.rasterHeight_ * sizeof(uint64));

    // 쓴 영역 가운데 복사로 덮지 않은 곳을 비운다.
    if (rasterHeight_ > other.rasterHeight_) {
        platform::MemoryZero(bits_.Data() + static_cast<usize>(pitch_) * other.rasterHeight_,
                             static_cast<usize>(pitch_) * (rasterHeight_ - other.rasterHeight_) *
                                 sizeof(uint64));
    }

    rasterWidth_ = other.rasterWidth_;
    rasterHeight_ = other.rasterHeight_;
    for (uint32 y = 0; y < other.rasterHeight_; ++y) {
        if (auto copied = CopyRun(rows_[y], other.rows_[y]); !copied) {
            return copied;
        }
    }

    sortedRows_.Clear();
    if (auto appended = sortedRows_.TryAppend(other.sortedRows_.View()); !appended) {
        return appended;
    }

    for (uint32 x = 0; x < other.rasterWidth_; ++x) {
        if (auto copied = CopyRun(columns_[x], other.columns_[x]); !copied) {
            return copied;
        }
    }

    sortedColumns_.Clear();
    return sortedColumns_.TryAppend(other.sortedColumns_.View());
}

ContentHash LightmapAllocator2D::RasterHash() const noexcept {
    Blake3Hasher hasher;
    for (uint32 y = 0; y < rasterHeight_; ++y) {
        const Run& row = rows_[y];
        const uint32 count = static_cast<uint32>(row.segments.Size());
        hasher.Update(Span<const uint8>(reinterpret_cast<const uint8*>(&count), sizeof(count)));
        hasher.Update(Span<const uint8>(reinterpret_cast<const uint8*>(row.segments.Data()),
                                        row.segments.Size() * sizeof(Segment)));
    }

    return hasher.Finish();
}

bool LightmapAllocator2D::FindWithSegments(Rect& rect, const LightmapAllocator2D& other,
                                           const BestRectTest& best) const noexcept {
    Rect test = rect;
    const uint32 maxWidth = width_ - test.w;
    const uint32 maxHeight = height_ - test.h;

    // 세로로 긴 chart는 열 격자로 훑어야 보폭이 커진다(UE Segments2D).
    if (test.h > test.w) {
        for (; test.x <= maxWidth; ++test.x) {
            uint32 failedLength = 1;
            for (test.y = 0; test.y <= maxHeight; test.y += failedLength) {
                // 다른 방향이 더 좋은 결과를 냈으면 그만둔다(UE와 같이 시작 rect로 판정한다).
                if (!best.better(best.context, rect)) {
                    return false;
                }

                if (TestAllColumns(test, other, failedLength)) {
                    rect = test;
                    return true;
                }
            }
        }

        return false;
    }

    for (; test.y <= maxHeight; ++test.y) {
        uint32 failedLength = 1;
        for (test.x = 0; test.x <= maxWidth; test.x += failedLength) {
            if (!best.better(best.context, rect)) {
                return false;
            }

            if (TestAllRows(test, other, failedLength)) {
                rect = test;
                return true;
            }
        }
    }

    return false;
}

uint32 LightmapAllocator2D::UsedTexels() const noexcept {
    uint32 texels = 0;
    for (const Run& row : rows_) {
        for (const Segment& segment : row.segments) {
            texels += segment.length;
        }
    }

    if (mode_ == Mode::FreeSegments) {
        texels = width_ * height_ - texels;
    }

    return texels;
}

Result<void> LightmapAllocator2D::Alloc(const Rect& rect,
                                        const LightmapAllocator2D& other) noexcept {
    for (uint32 y = 0; y < rect.h; ++y) {
        for (uint32 x = 0; x < rect.w; ++x) {
            if (other.GetBit(x, y)) {
                SetBit(x + rect.x, y + rect.y);
            }
        }
    }

    // 빈 구간에서 other의 사용 구간을 뺀다(UE MergeSegments).
    for (uint32 y = 0; y < other.rasterHeight_; ++y) {
        if (auto merged = MergeRun(rows_[rect.y + y], other.rows_[y], rect.x, rect.w, height_);
            !merged) {
            return merged;
        }
    }

    for (uint32 x = 0; x < other.rasterWidth_; ++x) {
        if (auto merged = MergeRun(columns_[rect.x + x], other.columns_[x], rect.y, rect.h, width_);
            !merged) {
            return merged;
        }
    }

    return Result<void>::Success();
}

bool LightmapAllocator2D::TestAllRows(const Rect& rect, const LightmapAllocator2D& other,
                                      uint32& failedLength) const noexcept {
    for (uint32 index = 0; index < other.rasterHeight_; ++index) {
        const uint16 y = other.sortedRows_[index];
        if (!TestOneRun(rows_[rect.y + y], other.rows_[y], rect.x, rect.w, width_, failedLength)) {
            return false;
        }
    }

    return true;
}

bool LightmapAllocator2D::TestAllColumns(const Rect& rect, const LightmapAllocator2D& other,
                                         uint32& failedLength) const noexcept {
    for (uint32 index = 0; index < other.rasterWidth_; ++index) {
        const uint16 x = other.sortedColumns_[index];
        if (!TestOneRun(columns_[rect.x + x], other.columns_[x], rect.y, rect.h, height_,
                        failedLength)) {
            return false;
        }
    }

    return true;
}

bool LightmapAllocator2D::TestOneRun(const Run& run, const Run& otherRun, uint32 offset,
                                     uint32 length, uint32 resolution,
                                     uint32& failedLength) const noexcept {
    // 가장 긴 사용 구간이 가장 긴 빈 구간에 안 들어가면 이 행(열) 전체가 안 된다.
    if (run.longest < otherRun.longest) {
        failedLength = resolution;
        return false;
    }

    const Segment* freeBegin = run.segments.Data();
    const Segment* freeEnd = freeBegin + run.segments.Size();
    const uint16* lookup =
        run.segments.Size() > FreeLookupThreshold ? run.freeLookup.Data() : nullptr;
    for (const Segment& used : otherRun.segments) {
        // UE가 하위 호환으로 남긴 규칙이다(사용 구간이 rect 밖에서 시작하면 그만 본다).
        if (used.start >= length) {
            break;
        }

        const uint32 start = offset + used.start;
        const uint32 end = offset + math::Min(used.start + used.length, length);
        const Segment* free = freeBegin;
        if (lookup != nullptr) {
            free += lookup[start];
        }

        bool fits = false;
        for (; free < freeEnd && start >= free->start; ++free) {
            if (end <= free->start + free->length) {
                fits = true;
                break;
            }
        }

        if (!fits) {
            // 이 사용 구간이 들어갈 만큼 긴 다음 빈 구간까지는 볼 필요가 없다.
            for (; free < freeEnd; ++free) {
                if (used.length <= free->length) {
                    failedLength = free->start - start;
                    return false;
                }
            }

            failedLength = resolution;
            return false;
        }
    }

    return true;
}

Result<void> LightmapAllocator2D::FlipX() noexcept {
    // 빈 래스터는 뒤집을 것이 없다(UE는 이 경우에 이르지 않는다 — 빈 래스터는 (0, 0)에서 끝난다).
    if (rasterWidth_ == 0 || rasterHeight_ == 0) {
        return CreateUsedSegments();
    }

    const uint32 maxX = rasterWidth_ - 1;
    const uint32 maxY = rasterHeight_ - 1;
    for (uint32 y = 0; y <= maxY; ++y) {
        for (uint32 lowX = 0; lowX < (maxX + 1) / 2; ++lowX) {
            const uint32 highX = maxX - lowX;
            const uint64 low = GetBit(lowX, y);
            const uint64 high = GetBit(highX, y);
            if (low != 0) {
                SetBit(highX, y);
            } else {
                ClearBit(highX, y);
            }

            if (high != 0) {
                SetBit(lowX, y);
            } else {
                ClearBit(lowX, y);
            }
        }
    }

    return CreateUsedSegments();
}

Result<void> LightmapAllocator2D::FlipY() noexcept {
    if (rasterWidth_ == 0 || rasterHeight_ == 0) {
        return CreateUsedSegments();
    }

    const uint32 maxY = rasterHeight_ - 1;
    for (uint32 lowY = 0; lowY < (maxY + 1) / 2; ++lowY) {
        for (uint32 x = 0; x < rasterWidth_; ++x) {
            const uint32 highY = maxY - lowY;
            const uint64 low = GetBit(x, lowY);
            const uint64 high = GetBit(x, highY);
            if (low != 0) {
                SetBit(x, highY);
            } else {
                ClearBit(x, highY);
            }

            if (high != 0) {
                SetBit(x, lowY);
            } else {
                ClearBit(x, lowY);
            }
        }
    }

    return CreateUsedSegments();
}

Result<void> LightmapAllocator2D::InitRuns(Array<Run>& runs, uint32 resolution,
                                           uint32 rasterSize) noexcept {
    if (mode_ == Mode::FreeSegments) {
        for (Run& run : runs) {
            run.segments.Clear();
            if (auto pushed = run.segments.TryPushBack(Segment{0, resolution}); !pushed) {
                return pushed;
            }

            run.longest = resolution;
            run.freeLookup.Clear();
        }

        return Result<void>::Success();
    }

    for (uint32 index = 0; index < rasterSize; ++index) {
        runs[index].segments.Clear();
        runs[index].longest = 0;
    }

    return Result<void>::Success();
}

Result<void> LightmapAllocator2D::InitSegments() noexcept {
    if (auto initialized = InitRuns(rows_, width_, rasterHeight_); !initialized) {
        return initialized;
    }

    return InitRuns(columns_, height_, rasterWidth_);
}

void LightmapAllocator2D::SortRunIndex(Array<uint16>& order, const Array<Run>& runs,
                                       uint32 count) noexcept {
    // 사용 구간이 긴 것부터, 같으면 번호 순이다(UE는 불안정 정렬이라 같은 길이의 순서가 정해지지
    // 않는다 — Rocks는 결정적으로 정한다).
    algo::Sort(Span<uint16>(order.Data(), count), [&runs](uint16 a, uint16 b) noexcept {
        return runs[b].longest < runs[a].longest || (runs[a].longest == runs[b].longest && a < b);
    });
}

Result<void> LightmapAllocator2D::CreateUsedSegments() noexcept {
    if (auto resized = sortedRows_.TryResize(rasterHeight_); !resized) {
        return resized;
    }

    const uint64* words = bits_.Data();
    for (uint32 y = 0; y < rasterHeight_; ++y) {
        sortedRows_[y] = static_cast<uint16>(y);
        Run& row = rows_[y];
        row.longest = 0;
        row.segments.Clear();
        int64 firstUsed = NoUsedStart;
        for (uint32 word = 0; word < pitch_; ++word, ++words) {
            const uint32 x = word * BitsPerWord;
            const uint64 value = *words;
            if (value == FullWord) {
                if (firstUsed < 0) {
                    firstUsed = x;
                }

                if (word == pitch_ - 1) {
                    if (auto added =
                            AddUsedSegment(row, static_cast<uint32>(firstUsed),
                                           x + BitsPerWord - static_cast<uint32>(firstUsed));
                        !added) {
                        return added;
                    }

                    firstUsed = NoUsedStart;
                }
            } else if (value == 0) {
                if (firstUsed >= 0) {
                    if (auto added = AddUsedSegment(row, static_cast<uint32>(firstUsed),
                                                    x - static_cast<uint32>(firstUsed));
                        !added) {
                        return added;
                    }

                    firstUsed = NoUsedStart;
                }
            } else {
                for (uint32 bit = 0; bit < BitsPerWord; ++bit) {
                    const uint32 subX = x + bit;
                    if ((value & (1ull << bit)) != 0) {
                        if (firstUsed < 0) {
                            firstUsed = subX;
                        }

                        if (subX == width_ - 1) {
                            if (auto added =
                                    AddUsedSegment(row, static_cast<uint32>(firstUsed),
                                                   subX + 1 - static_cast<uint32>(firstUsed));
                                !added) {
                                return added;
                            }

                            firstUsed = NoUsedStart;
                        }
                    } else if (firstUsed >= 0) {
                        if (auto added = AddUsedSegment(row, static_cast<uint32>(firstUsed),
                                                        subX - static_cast<uint32>(firstUsed));
                            !added) {
                            return added;
                        }

                        firstUsed = NoUsedStart;
                    }
                }
            }
        }
    }

    SortRunIndex(sortedRows_, rows_, rasterHeight_);
    if (auto resized = sortedColumns_.TryResize(rasterWidth_); !resized) {
        return resized;
    }

    for (uint32 x = 0; x < rasterWidth_; ++x) {
        sortedColumns_[x] = static_cast<uint16>(x);
        Run& column = columns_[x];
        column.longest = 0;
        column.segments.Clear();
        int64 firstUsed = NoUsedStart;
        for (uint32 y = 0; y < rasterHeight_; ++y) {
            if (GetBit(x, y)) {
                if (firstUsed < 0) {
                    firstUsed = y;
                }

                if (y == rasterHeight_ - 1) {
                    if (auto added = AddUsedSegment(column, static_cast<uint32>(firstUsed),
                                                    y + 1 - static_cast<uint32>(firstUsed));
                        !added) {
                        return added;
                    }

                    firstUsed = NoUsedStart;
                }
            } else if (firstUsed >= 0) {
                if (auto added = AddUsedSegment(column, static_cast<uint32>(firstUsed),
                                                y - static_cast<uint32>(firstUsed));
                    !added) {
                    return added;
                }

                firstUsed = NoUsedStart;
            }
        }
    }

    SortRunIndex(sortedColumns_, columns_, rasterWidth_);
    return Result<void>::Success();
}

Result<void> LightmapAllocator2D::MergeRun(Run& run, const Run& otherRun, uint32 offset,
                                           uint32 length, uint32 lookupSize) noexcept {
    for (const Segment& used : otherRun.segments) {
        for (usize index = 0; index < run.segments.Size(); ++index) {
            const Segment free = run.segments[index];
            const uint32 start = offset + used.start;
            if (start < free.start || start >= free.start + free.length) {
                continue;
            }

            if (free.length == 1) {
                (void)run.segments.TryRemoveAtSwap(index);
                break;
            }

            const uint32 end = offset + math::Min(used.start + used.length, length) - 1;
            const Segment first{free.start, start - free.start};
            const Segment second{end + 1, free.start + free.length - (end + 1)};
            (void)run.segments.TryRemoveAtSwap(index);
            if (first.length > 0) {
                if (auto pushed = run.segments.TryPushBack(first); !pushed) {
                    return pushed;
                }
            }

            if (second.length > 0) {
                if (auto pushed = run.segments.TryPushBack(second); !pushed) {
                    return pushed;
                }
            }

            break;
        }
    }

    // 빈 구간은 겹치지 않아 시작 위치가 모두 다르다(정렬 결과가 하나다).
    algo::Sort(run.segments.View(),
               [](const Segment& a, const Segment& b) noexcept { return a.start < b.start; });

    // 조회 테이블 크기는 수직 축의 해상도다(UE와 같다 — 정사각 격자라 같은 값이다).
    if (auto resized = run.freeLookup.TryResize(lookupSize); !resized) {
        return resized;
    }

    run.longest = 0;
    uint32 last = 0;
    uint16* lookup = run.freeLookup.Data();
    usize segment = 0;
    for (; segment < run.segments.Size(); ++segment) {
        const Segment& value = run.segments[segment];
        if (value.length > run.longest) {
            run.longest = value.length;
        }

        const uint32 stop = value.start + value.length;
        for (uint32 position = last; position < stop; ++position) {
            lookup[position] = static_cast<uint16>(segment);
        }

        last = stop;
    }

    for (uint32 position = last; position < lookupSize; ++position) {
        lookup[position] = static_cast<uint16>(segment);
    }

    return Result<void>::Success();
}

} // namespace rocks::mesh_build
