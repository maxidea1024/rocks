// tile 표면을 누르고 되살린다(Docs/Design/Navigation 14.3절 — NV14a).
#include "NavTileSurface.h"

#include <Core/Containers/Span.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Navigation/NavigationAllocator.h>
#include <string.h>

#include <Recast.h>
#include <RecastAlloc.h>

namespace rocks::navigation {

namespace {

// 누르기 전의 배치다: 칸마다 span 수(1 byte), 이어서 span마다 바닥 높이 차이의 아래 byte 모두, 위
// byte 모두, 빈 높이 모두, 걸을 수 있는지 bit 모두. span은 칸 차례(행 우선)이고 칸 안에서는
// 아래에서 위다.
constexpr usize MaxCellSpans = 255;
// span마다 byte 수다(높이 차이 둘과 빈 높이). 걸을 수 있는지 bit는 따로 센다.
constexpr usize SpanBytes = 3;
// Recast 칸이 첫 span 번호를 담는 bit 수다(rcCompactCell::index).
constexpr usize MaxSpans = usize{1} << 24;

usize RawSize(usize cells, usize spans) noexcept {
    return cells + spans * SpanBytes + (spans + 7) / 8;
}

// 부호 있는 차이를 작은 값이 작은 byte가 되게 접는다.
uint16 FoldDelta(uint16 delta) noexcept {
    const uint32 value = delta;
    return static_cast<uint16>((value << 1) ^ ((value & 0x8000u) != 0 ? 0xffffu : 0u));
}

uint16 UnfoldDelta(uint16 folded) noexcept {
    const uint32 value = folded;
    return static_cast<uint16>((value >> 1) ^ ((value & 1u) != 0 ? 0xffffu : 0u));
}

// span 높이의 예측 값이다: 앞 칸(span이 있는 것)의 같은 차례 span, 없으면 같은 칸의 아래 span.
class HeightPredictor {
public:
    // 다음 칸으로 간다. first는 그 칸의 첫 span 번호다.
    void BeginCell(usize first, usize count) noexcept {
        previousFirst_ = first_;
        previousCount_ = count_;
        first_ = first;
        count_ = count;
    }

    uint16 At(const rcCompactSpan* spans, usize layer) const noexcept {
        if (layer < previousCount_) {
            return spans[previousFirst_ + layer].y;
        }

        return layer > 0 ? spans[first_ + layer - 1].y : uint16{0};
    }

private:
    usize first_ = 0;
    usize count_ = 0;
    usize previousFirst_ = 0;
    usize previousCount_ = 0;
};

// 가장자리를 뺀 안쪽에 걸을 수 있는 span이 있는지다.
bool HasInnerGround(const rcCompactHeightfield& compact, int borderSize) noexcept {
    for (int z = borderSize; z < compact.height - borderSize; ++z) {
        for (int x = borderSize; x < compact.width - borderSize; ++x) {
            const rcCompactCell& cell = compact.cells[x + z * compact.width];
            for (uint32 i = 0; i < cell.count; ++i) {
                if (compact.areas[cell.index + i] != RC_NULL_AREA) {
                    return true;
                }
            }
        }
    }

    return false;
}

// 이웃 연결을 다시 셈한다(rcBuildCompactHeightfield의 뒤 절반과 같은 식이다).
void ConnectNeighbours(rcCompactHeightfield& compact) noexcept {
    constexpr int MaxLayer = RC_NOT_CONNECTED - 1;
    for (int z = 0; z < compact.height; ++z) {
        for (int x = 0; x < compact.width; ++x) {
            const rcCompactCell& cell = compact.cells[x + z * compact.width];
            for (uint32 i = 0; i < cell.count; ++i) {
                rcCompactSpan& span = compact.spans[cell.index + i];
                for (int direction = 0; direction < 4; ++direction) {
                    rcSetCon(span, direction, RC_NOT_CONNECTED);
                    const int nextX = x + rcGetDirOffsetX(direction);
                    const int nextZ = z + rcGetDirOffsetY(direction);
                    if (nextX < 0 || nextZ < 0 || nextX >= compact.width ||
                        nextZ >= compact.height) {
                        continue;
                    }

                    const rcCompactCell& next = compact.cells[nextX + nextZ * compact.width];
                    for (int layer = 0; layer < static_cast<int>(next.count); ++layer) {
                        const rcCompactSpan& other =
                            compact.spans[next.index + static_cast<uint32>(layer)];
                        const int bottom = math::Max<int>(span.y, other.y);
                        const int top = math::Min<int>(span.y + span.h, other.y + other.h);
                        const int step = static_cast<int>(other.y) - static_cast<int>(span.y);
                        if (top - bottom < compact.walkableHeight ||
                            math::Abs(step) > compact.walkableClimb || layer > MaxLayer) {
                            continue;
                        }

                        rcSetCon(span, direction, layer);
                        break;
                    }
                }
            }
        }
    }
}

// 압축 모듈의 실패를 손상과 메모리 부족으로 가른다.
ErrorCode UnpackError(ErrorCode error) noexcept {
    return error == ErrorCode::OutOfMemory ? error : ErrorCode::CorruptData;
}

// 푼 byte에서 칸과 span을 채운다. compact의 배열은 칸 수와 spanCount만큼 잡혀 있다.
ErrorCode ReadSpans(Span<const uint8> raw, usize cellCount,
                    rcCompactHeightfield& compact) noexcept {
    const usize spanCount = static_cast<usize>(compact.spanCount);
    const uint8* low = raw.Data() + cellCount;
    const uint8* high = low + spanCount;
    const uint8* clearance = high + spanCount;
    const uint8* walkable = clearance + spanCount;
    HeightPredictor predictor;
    usize at = 0;
    for (usize i = 0; i < cellCount; ++i) {
        const usize count = raw[i];
        if (count == 0) {
            continue;
        }

        compact.cells[i].index = static_cast<uint32>(at);
        compact.cells[i].count = static_cast<uint32>(count);
        predictor.BeginCell(at, count);
        int floor = 0;
        for (usize layer = 0; layer < count; ++layer, ++at) {
            const uint16 folded =
                static_cast<uint16>(low[at] | (static_cast<uint32>(high[at]) << 8));
            const uint16 y =
                static_cast<uint16>(predictor.At(compact.spans, layer) + UnfoldDelta(folded));
            // 한 칸의 span은 아래에서 위로 겹치지 않는다.
            if (y > RC_SPAN_MAX_HEIGHT || static_cast<int>(y) < floor) {
                return ErrorCode::CorruptData;
            }

            rcCompactSpan& span = compact.spans[at];
            span.y = y;
            span.h = clearance[at];
            floor = static_cast<int>(y) + static_cast<int>(clearance[at]);
            const bool isWalkable = (walkable[at / 8] >> (at % 8) & 1u) != 0;
            compact.areas[at] = isWalkable ? RC_WALKABLE_AREA : RC_NULL_AREA;
        }
    }

    return ErrorCode::None;
}

} // namespace

ErrorCode StoreTileSurface(const rcCompactHeightfield& compact, int borderSize, float minHeight,
                           float maxHeight, NavTileSurfaceBuffers& buffers,
                           SharedPtr<const NavTileSurface>& surface) noexcept {
    surface.Reset();
    const usize cellCount = static_cast<usize>(compact.width) * static_cast<usize>(compact.height);
    const usize spanCount = static_cast<usize>(compact.spanCount);
    if (spanCount >= MaxSpans || !HasInnerGround(compact, borderSize)) {
        return ErrorCode::None;
    }

    // Recast는 한 칸의 span 수를 8 bit로 자르므로, 합이 다르면 어느 칸이 넘쳤다.
    usize counted = 0;
    for (usize i = 0; i < cellCount; ++i) {
        counted += compact.cells[i].count;
    }

    if (counted != spanCount) {
        return ErrorCode::None;
    }

    if (!buffers.raw.TryResize(RawSize(cellCount, spanCount))) {
        return ErrorCode::OutOfMemory;
    }

    uint8* counts = buffers.raw.Data();
    uint8* low = counts + cellCount;
    uint8* high = low + spanCount;
    uint8* clearance = high + spanCount;
    uint8* walkable = clearance + spanCount;
    memset(walkable, 0, (spanCount + 7) / 8);
    HeightPredictor predictor;
    usize at = 0;
    for (usize i = 0; i < cellCount; ++i) {
        const usize count = compact.cells[i].count;
        counts[i] = static_cast<uint8>(count);
        if (count == 0) {
            continue;
        }

        predictor.BeginCell(at, count);
        for (usize layer = 0; layer < count; ++layer, ++at) {
            const rcCompactSpan& span = compact.spans[at];
            const uint16 folded =
                FoldDelta(static_cast<uint16>(span.y - predictor.At(compact.spans, layer)));
            low[at] = static_cast<uint8>(folded & 0xffu);
            high[at] = static_cast<uint8>(folded >> 8);
            clearance[at] = static_cast<uint8>(span.h);
            // 침식 뒤의 area는 RC_NULL_AREA나 RC_WALKABLE_AREA뿐이다.
            if (compact.areas[at] != RC_NULL_AREA) {
                walkable[at / 8] = static_cast<uint8>(walkable[at / 8] | (1u << (at % 8)));
            }
        }
    }

    if (!buffers.canCompress) {
        Result<CompressionSettings> settings =
            CompressionSettings::TryDefault(CompressionFormat::Zstd);
        if (!settings) {
            return settings.Error();
        }

        Result<Compressor> made = Compressor::TryCreate(settings.Value(), NavigationAllocator());
        if (!made) {
            return made.Error();
        }

        buffers.compressor = Move(made.Value());
        buffers.canCompress = true;
    }

    auto made = SharedPtr<NavTileSurface>::TryMake(NavigationAllocator());
    if (!made) {
        return made.Error();
    }

    NavTileSurface& stored = *made.Value();
    stored.minHeight = minHeight;
    stored.maxHeight = maxHeight;
    if (Result<usize> packed =
            buffers.compressor.TryCompressAppend(buffers.raw.View(), stored.packed);
        !packed) {
        return packed.Error();
    }

    surface = Move(made.Value());
    return ErrorCode::None;
}

ErrorCode LoadTileSurface(const NavTileSurface& surface, const rcConfig& config,
                          NavTileSurfaceBuffers& buffers, rcCompactHeightfield& compact) noexcept {
    if (!buffers.canDecompress) {
        Result<Decompressor> made =
            Decompressor::TryCreate(CompressionFormat::Zstd, NavigationAllocator());
        if (!made) {
            return made.Error();
        }

        buffers.decompressor = Move(made.Value());
        buffers.canDecompress = true;
    }

    const usize cellCount = static_cast<usize>(config.width) * static_cast<usize>(config.height);
    const usize maxSpans = math::Min(cellCount * MaxCellSpans, MaxSpans - 1);
    buffers.raw.Clear();
    if (Result<usize> unpacked = buffers.decompressor.TryDecompressAppend(
            surface.packed.View(), RawSize(cellCount, maxSpans), buffers.raw);
        !unpacked) {
        return UnpackError(unpacked.Error());
    }

    if (buffers.raw.Size() < cellCount) {
        return ErrorCode::CorruptData;
    }

    usize spanCount = 0;
    for (usize i = 0; i < cellCount; ++i) {
        spanCount += buffers.raw[i];
    }

    if (spanCount == 0 || spanCount > maxSpans ||
        buffers.raw.Size() != RawSize(cellCount, spanCount)) {
        return ErrorCode::CorruptData;
    }

    compact.width = config.width;
    compact.height = config.height;
    compact.spanCount = static_cast<int>(spanCount);
    compact.walkableHeight = config.walkableHeight;
    compact.walkableClimb = config.walkableClimb;
    compact.maxRegions = 0;
    rcVcopy(compact.bmin, config.bmin);
    rcVcopy(compact.bmax, config.bmax);
    compact.bmax[1] += static_cast<float>(config.walkableHeight) * config.ch;
    compact.cs = config.cs;
    compact.ch = config.ch;
    // compact를 푸는 쪽이 rcFree로 푼다.
    compact.cells =
        static_cast<rcCompactCell*>(rcAlloc(sizeof(rcCompactCell) * cellCount, RC_ALLOC_PERM));
    compact.spans =
        static_cast<rcCompactSpan*>(rcAlloc(sizeof(rcCompactSpan) * spanCount, RC_ALLOC_PERM));
    compact.areas = static_cast<unsigned char*>(rcAlloc(spanCount, RC_ALLOC_PERM));
    if (compact.cells == nullptr || compact.spans == nullptr || compact.areas == nullptr) {
        return ErrorCode::OutOfMemory;
    }

    memset(compact.cells, 0, sizeof(rcCompactCell) * cellCount);
    memset(compact.spans, 0, sizeof(rcCompactSpan) * spanCount);
    if (const ErrorCode read = ReadSpans(buffers.raw.View(), cellCount, compact);
        read != ErrorCode::None) {
        return read;
    }

    ConnectNeighbours(compact);
    return ErrorCode::None;
}

} // namespace rocks::navigation
