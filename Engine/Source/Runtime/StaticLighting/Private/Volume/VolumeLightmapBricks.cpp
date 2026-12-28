// 바탕 볼륨의 색인에서 벽돌을 되찾는다(Docs/Design/Ignis 14.17.7절).
#include <StaticLighting/Volume/VolumeLightmapBricks.h>

#include <Base/NumericLimits.h>
#include <Core/Math/IntVector.h>
#include <StaticLighting/Volume/VolumeBrickAtlas.h>

namespace rocks {

namespace volume_lightmap_bricks_cpp {

constexpr usize IndirectionTexelBytes = 4;
constexpr uint32 NoBrick = NumericLimits<uint32>::Max();
// 이보다 큰 벽돌은 덮는 칸 수(제곱)가 8 bit를 넘는다.
constexpr int32 MaximumBrickSize = 15;
// 색인 한 축의 칸 수의 상한이다. 어느 GPU의 볼륨 텍스처보다 크고, 칸 수의 곱이 넘치지 않는다.
constexpr int32 MaximumAxisCells = 65536;

Result<void> Corrupt() noexcept {
    return Result<void>::Failure(ErrorCode::CorruptData);
}

usize IndexOf(const IntVec3& position, const IntVec3& size) noexcept {
    return (static_cast<usize>(position.z) * static_cast<usize>(size.y) +
            static_cast<usize>(position.y)) *
               static_cast<usize>(size.x) +
           static_cast<usize>(position.x);
}

usize CountOf(const IntVec3& size) noexcept {
    return static_cast<usize>(size.x) * static_cast<usize>(size.y) * static_cast<usize>(size.z);
}

// 칸 position의 (벽돌 x, y, z, 덮는 칸 수)다.
const uint8* TexelAt(const VolumeLightmapView& base, const IntVec3& position) noexcept {
    return base.indirection.Data() +
           IndexOf(position, base.indirectionDimensions) * IndirectionTexelBytes;
}

bool IsMultiple(const IntVec3& size, int32 step) noexcept {
    return size.x > 0 && size.y > 0 && size.z > 0 && size.x % step == 0 && size.y % step == 0 &&
           size.z % step == 0;
}

// 단계 1 벽돌이 놓이는 자리 하나에 벽돌이 있는지다. 섞일 수 없는 크기면 거짓이다.
Result<bool> HasMiddleBrick(const VolumeLightmapView& base, const IntVec3& low) noexcept {
    const int32 middle = base.brickSize;
    const int32 top = middle * middle;
    usize coveredByTop = 0;
    for (int32 z = 0; z < middle; ++z) {
        for (int32 y = 0; y < middle; ++y) {
            const uint8* texel = TexelAt(base, low + IntVec3(0, y, z));
            for (int32 x = 0; x < middle; ++x, texel += IndirectionTexelBytes) {
                const int32 cells = texel[3];
                if (cells == top) {
                    ++coveredByTop;
                } else if (cells != middle && cells != 1) {
                    return Result<bool>::Failure(ErrorCode::CorruptData);
                }
            }
        }
    }

    const usize cellCount = CountOf(IntVec3(middle, middle, middle));
    return coveredByTop == 0 || coveredByTop == cellCount
               ? Result<bool>::Success(coveredByTop == 0)
               : Result<bool>::Failure(ErrorCode::CorruptData);
}

// 단계 1 벽돌의 자리마다 번호를 매긴다. 벽돌이 없는 자리는 NoBrick이다. count는 단계 2 벽돌 수로
// 시작해 거친 벽돌의 수로 끝난다.
Result<void> NumberMiddleBricks(const VolumeLightmapView& base, const IntVec3& places,
                                Array<uint32>& numbers, uint32& count) noexcept {
    if (auto sized = numbers.TryResize(CountOf(places)); !sized) {
        return sized;
    }

    uint32* number = numbers.Data();
    for (int32 z = 0; z < places.z; ++z) {
        for (int32 y = 0; y < places.y; ++y) {
            for (int32 x = 0; x < places.x; ++x) {
                auto exists = HasMiddleBrick(base, IntVec3(x, y, z) * base.brickSize);
                if (!exists) {
                    return Result<void>::Failure(exists.Error());
                }

                *number++ = exists.Value() ? count++ : NoBrick;
            }
        }
    }

    return Result<void>::Success();
}

// 색인 칸이 atlas의 number번 벽돌을 가리키는지다.
bool PointsTo(const uint8* texel, const IntVec3& atlas, usize capacity, uint32 number) noexcept {
    const IntVec3 slot = VolumeBrickAtlasSlot(atlas, number);
    return number < capacity && texel[0] == slot.x && texel[1] == slot.y && texel[2] == slot.z;
}

Result<void> List(const VolumeLightmapView& base, VolumeLightmapBricks& out) noexcept {
    const int32 middle = base.brickSize;
    const int32 padded = middle + 1;
    const IntVec3& cells = base.indirectionDimensions;
    // 크기 1이면 세 단계의 벽돌이 덮는 칸 수가 모두 같다.
    if (middle <= 1 || middle > MaximumBrickSize || !IsMultiple(cells, middle * middle) ||
        cells.x > MaximumAxisCells || cells.y > MaximumAxisCells || cells.z > MaximumAxisCells ||
        !IsMultiple(base.brickDataDimensions, padded) ||
        base.indirection.Size() != CountOf(cells) * IndirectionTexelBytes) {
        return Corrupt();
    }

    constexpr auto Axis = static_cast<int32>(VolumeBrickAtlasAxis);
    const IntVec3 atlas = base.brickDataDimensions / padded;
    if (atlas.x > Axis || atlas.y > Axis || atlas.z > Axis) {
        return Corrupt();
    }

    const usize capacity = CountOf(atlas);
    const IntVec3 tops = cells / (middle * middle);
    const IntVec3 places = cells / middle;
    // 거친 벽돌이 atlas에 다 들지 못하면 번호를 매길 것도 없다.
    if (CountOf(tops) > capacity) {
        return Corrupt();
    }

    out.coarseCount = static_cast<uint32>(CountOf(tops));
    Array<uint32> middleNumbers(out.coarseIndirection.GetAllocator());
    if (auto numbered = NumberMiddleBricks(base, places, middleNumbers, out.coarseCount);
        !numbered) {
        return numbered;
    }

    if (auto sized = out.coarseIndirection.TryResize(CountOf(cells)); !sized) {
        return sized;
    }

    uint32* coarse = out.coarseIndirection.Data();
    const uint8* texel = base.indirection.Data();
    for (int32 z = 0; z < cells.z; ++z) {
        for (int32 y = 0; y < cells.y; ++y) {
            for (int32 x = 0; x < cells.x; ++x, texel += IndirectionTexelBytes) {
                const IntVec3 cell(x, y, z);
                uint32 number = middleNumbers[IndexOf(cell / middle, places)];
                int32 covered = middle;
                if (number == NoBrick) {
                    number = static_cast<uint32>(IndexOf(cell / (middle * middle), tops));
                    covered = middle * middle;
                }

                *coarse++ = number | (static_cast<uint32>(covered) << out.CellsShift);
                if (texel[3] == 1) {
                    number = out.coarseCount + static_cast<uint32>(out.fine.Size());
                    if (auto pushed = out.fine.TryPushBack(VolumeLightmapFineBrick{cell, number});
                        !pushed) {
                        return pushed;
                    }
                }

                if (!PointsTo(texel, atlas, capacity, number)) {
                    return Corrupt();
                }
            }
        }
    }

    // 고운 벽돌에 가려 색인에 나오지 않는 거친 벽돌도 atlas 안이어야 한다.
    return out.coarseCount + out.fine.Size() <= capacity ? Result<void>::Success() : Corrupt();
}

} // namespace volume_lightmap_bricks_cpp

Result<void> ListVolumeLightmapBricks(const VolumeLightmapView& base,
                                      VolumeLightmapBricks& out) noexcept {
    const auto clear = [&out]() noexcept {
        out.coarseCount = 0;
        out.coarseIndirection.Clear();
        out.fine.Clear();
    };
    clear();
    auto listed = volume_lightmap_bricks_cpp::List(base, out);
    if (!listed) {
        clear();
    }

    return listed;
}

} // namespace rocks
