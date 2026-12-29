#include "SplitBakedVolume.h"

#include "../IgnisAllocator.h"
#include "FindPublishLevel.h"

#include <Core/Algorithms.h>
#include <Core/Math/MathUtility.h>
#include <Ignis/BakeExtractResult.h>
#include <IgnisCore/Backend/BakeWorkUnit.h>
#include <IgnisCore/Volume/BakedVolume.h>
#include <StaticLighting/Volume/VolumeBrickAtlas.h>

namespace rocks::bake_publish {

namespace SplitBakedVolume_cpp {

namespace {

constexpr usize ColorBytes = 4;

constexpr usize CountOf(const IntVec3& size) noexcept {
    return static_cast<usize>(size.x) * static_cast<usize>(size.y) * static_cast<usize>(size.z);
}

constexpr usize IndexOf(const IntVec3& at, const IntVec3& size) noexcept {
    return static_cast<usize>(at.x) +
           static_cast<usize>(size.x) *
               (static_cast<usize>(at.y) + static_cast<usize>(size.y) * static_cast<usize>(at.z));
}

void PutColor(Array<uint8>& layer, usize texel, const Color& color) noexcept {
    uint8* const bytes = layer.Data() + texel * ColorBytes;
    bytes[0] = color.r;
    bytes[1] = color.g;
    bytes[2] = color.b;
    bytes[3] = color.a;
}

class Splitter {
public:
    Splitter(const BakeExtractResult& extracted, const ignis::BakedVolume& baked,
             BakedVolumeParts& out) noexcept
        : extracted_(extracted), baked_(baked), out_(out), partOfLevel_(detail::IgnisAllocator()),
          brickCounts_(detail::IgnisAllocator()) {
    }

    Result<void> Run() noexcept {
        if (auto counted = CountBricks(); !counted) {
            return counted;
        }

        if (auto made = MakeParts(); !made) {
            return made;
        }

        if (!out_.mainIndirection.TryResize(CountOf(baked_.indexCells) * ColorBytes)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        // 주 Level을 게시하지 않아도 그 색인은 온전한 게시와 같다.
        const uint32 mainCount = brickCounts_.IsEmpty() ? 0 : brickCounts_[0];
        const IntVec3 mainAtlas = mainCount > 0 ? VolumeBrickAtlasSize(mainCount) : IntVec3();
        // 벽돌은 거친 것부터라 고운 벽돌이 색인을 덮어쓴다.
        uint32 mainBricks = 0;
        for (usize brick = 0; brick < baked_.bricks.Size(); ++brick) {
            const ignis::BakeVolumeBrick& info = baked_.bricks[brick];
            if (info.level == 0) {
                WriteIndirection(info, VolumeBrickAtlasSlot(mainAtlas, mainBricks++));
            }

            const uint32 number = partOfLevel_[info.level];
            if (number == ignis::BakeNoIndex) {
                continue;
            }

            BakedVolumePart& part = out_.parts[number];
            if (!part.isMain) {
                (void)part.brickCells.TryPushBack(info.cell);
            }

            WriteTexels(brick, part, VolumeBrickAtlasSlot(part.atlasBricks, part.brickCount++));
        }

        out_.indexCells = baked_.indexCells;
        out_.bounds.min = baked_.WorldMinimum();
        out_.bounds.max = baked_.WorldMaximum();
        out_.statistics = {static_cast<uint32>(baked_.bricks.Size()), baked_.invalidSamples,
                           baked_.buriedBricks, baked_.trimmedBricks};
        return Result<void>::Success();
    }

private:
    Result<void> CountBricks() noexcept {
        if (!brickCounts_.TryResize(extracted_.levels.Size())) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        for (const ignis::BakeVolumeBrick& brick : baked_.bricks) {
            if (brick.level >= brickCounts_.Size()) {
                return Result<void>::Failure(ErrorCode::CorruptData);
            }

            ++brickCounts_[brick.level];
        }

        return Result<void>::Success();
    }

    Result<void> MakeParts() noexcept {
        // 벽돌이 있고 이번에 게시하는 Level 번호다.
        Array<uint32> levels(detail::IgnisAllocator());
        const auto levelCount = static_cast<uint32>(extracted_.levels.Size());
        if (!levels.TryReserve(levelCount) || !partOfLevel_.TryResize(levelCount) ||
            !out_.parts.TryReserve(levelCount)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        const auto publishLevelOf = [&](uint32 level) noexcept {
            return FindPublishLevel(extracted_, extracted_.levels[level]);
        };
        for (uint32 level = 0; level < levelCount; ++level) {
            partOfLevel_[level] = ignis::BakeNoIndex;
            if (brickCounts_[level] > 0 && publishLevelOf(level) != ignis::BakeNoIndex) {
                (void)levels.TryPushBack(level);
            }
        }

        algo::Sort(levels.View(), [&](uint32 left, uint32 right) noexcept {
            const uint32 leftLevel = publishLevelOf(left);
            const uint32 rightLevel = publishLevelOf(right);
            return leftLevel != rightLevel ? leftLevel < rightLevel
                                           : GuidLess(extracted_.levels[left].levelInstance,
                                                      extracted_.levels[right].levelInstance);
        });
        for (const uint32 level : levels) {
            partOfLevel_[level] = static_cast<uint32>(out_.parts.Size());
            BakedVolumePart part;
            part.level = publishLevelOf(level);
            part.levelInstance = extracted_.levels[level].levelInstance;
            part.isMain = level == 0;
            part.atlasBricks = VolumeBrickAtlasSize(brickCounts_[level]);
            if (!Allocate(part, brickCounts_[level]) || !out_.parts.TryPushBack(Move(part))) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }
        }

        return Result<void>::Success();
    }

    bool Allocate(BakedVolumePart& part, uint32 brickCount) const noexcept {
        const usize texels = CountOf(part.atlasBricks * ignis::BakedVolumeBrickSize);
        bool isDone = (part.isMain || part.brickCells.TryReserve(brickCount)) &&
                      part.ambientVector.TryResize(texels * ColorBytes) &&
                      part.directionalLightShadowing.TryResize(texels) &&
                      (!baked_.hasSkyLayer || part.skyBentNormal.TryResize(texels * ColorBytes));
        for (Array<uint8>& layer : part.shCoefficients) {
            isDone = isDone && layer.TryResize(texels * ColorBytes);
        }

        return isDone;
    }

    void WriteIndirection(const ignis::BakeVolumeBrick& brick, const IntVec3& slot) noexcept {
        const int32 cells = ignis::BakeVolumeBrickCells(brick.step);
        const Color value(static_cast<uint8>(slot.x), static_cast<uint8>(slot.y),
                          static_cast<uint8>(slot.z), static_cast<uint8>(cells));
        for (int32 z = 0; z < cells; ++z) {
            for (int32 y = 0; y < cells; ++y) {
                for (int32 x = 0; x < cells; ++x) {
                    PutColor(out_.mainIndirection,
                             IndexOf(brick.cell + IntVec3(x, y, z), baked_.indexCells), value);
                }
            }
        }
    }

    void WriteTexels(usize brick, BakedVolumePart& part, const IntVec3& slot) const noexcept {
        constexpr int32 Size = ignis::BakedVolumeBrickSize;
        const IntVec3 low = slot * Size;
        const IntVec3 atlas = part.atlasBricks * Size;
        const VolumeLightmapTexel* texel =
            baked_.texels.Data() + brick * ignis::BakedVolumeBrickTexels;
        for (int32 z = 0; z < Size; ++z) {
            for (int32 y = 0; y < Size; ++y) {
                const usize row = IndexOf(low + IntVec3(0, y, z), atlas);
                for (usize x = 0; x < static_cast<usize>(Size); ++x, ++texel) {
                    WriteTexel(*texel, part, row + x);
                }
            }
        }
    }

    void WriteTexel(const VolumeLightmapTexel& texel, BakedVolumePart& part,
                    usize at) const noexcept {
        constexpr uint32 BitsPerByte = 8;
        for (usize index = 0; index < ColorBytes; ++index) {
            part.ambientVector[at * ColorBytes + index] =
                static_cast<uint8>(texel.ambient.bits >> (index * BitsPerByte));
        }

        for (uint32 layer = 0; layer < VolumeLightmapShLayerCount; ++layer) {
            PutColor(part.shCoefficients[layer], at, texel.shCoefficients[layer]);
        }

        if (baked_.hasSkyLayer) {
            PutColor(part.skyBentNormal, at, texel.skyBentNormal);
        }

        part.directionalLightShadowing[at] = texel.directionalLightShadowing;
    }

    const BakeExtractResult& extracted_;
    const ignis::BakedVolume& baked_;
    BakedVolumeParts& out_;
    // Level 번호마다 out_.parts의 번호다. 게시하지 않으면 BakeNoIndex다.
    Array<uint32> partOfLevel_;
    Array<uint32> brickCounts_;
};

} // namespace

} // namespace SplitBakedVolume_cpp

Result<void> SplitBakedVolume(const BakeExtractResult& extracted, const ignis::BakedVolume& baked,
                              BakedVolumeParts& out) noexcept {
    out = BakedVolumeParts();
    return SplitBakedVolume_cpp::Splitter(extracted, baked, out).Run();
}

} // namespace rocks::bake_publish
