#pragma once

#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Error.h>
#include <Core/Math/IntVector.h>
#include <IgnisCore/Volume/BakeVolumeAccumulator.h>
#include <IgnisCore/Volume/BakeVolumeBrick.h>
#include <IgnisCore/Volume/BakeVolumeTree.h>
#include <StaticLighting/Volume/VolumeLightmapSample.h>

namespace rocks::ignis {

// 볼륨 라이트맵의 후처리가 고치는 표본들이다(Docs/Design/Ignis 14.18.7절). 벽돌마다 표본 64개와
// 단계마다의 색인을 갖는다. 표본의 자리는 h₀ 단위의 번호(BakeVolumeBrick::SampleAt)다.
//
// 스레드: SetPoints와 SetSample은 벽돌이나 표본이 다르면 함께 부른다. 그동안 읽을 수 있는 것은 쓰지
// 않는 표본뿐이다.
//
// 예:
//   BakeVolumeField field(allocator);
//   field.Prepare(tree, selected);
//   ... field.SetPoints(unit.firstBrick, data.points.View()) ...
//   auto baked = FinishBakeVolume(field, hasSkyLayer, splitter);
class BakeVolumeField {
public:
    static constexpr uint32 NoBrick = NumericLimits<uint32>::Max();

    explicit BakeVolumeField(Allocator& allocator) noexcept
        : bricks_(allocator), hasChildren_(allocator), samples_(allocator), isValid_(allocator),
          cells_{Array<uint32>(allocator), Array<uint32>(allocator), Array<uint32>(allocator)} {
    }

    // tree 가운데 selected(SelectBakeVolumeBricks)의 벽돌로 만든다. 표본은 모두 무효다. 한 번
    // 부른다.
    //
    // 실패: OutOfMemory.
    ROCKS_IGNISCORE_API ErrorCode Prepare(const BakeVolumeTree& tree,
                                          Span<const uint32> selected) noexcept;

    // firstBrick번 벽돌부터 표본점의 값을 넣는다. 유효한 값은 울림을 줄여(DeringBakeVolumeSample)
    // 넣는다. points는 벽돌 × BakeVolumeBrickPoints개다.
    ROCKS_IGNISCORE_API void SetPoints(uint32 firstBrick,
                                       Span<const BakeVolumeAccumulator> points) noexcept;

    Allocator& GetAllocator() const noexcept {
        return bricks_.GetAllocator();
    }

    const BakeVolumeGrid& Grid() const noexcept {
        return grid_;
    }

    Span<const BakeVolumeBrick> Bricks() const noexcept {
        return bricks_.View();
    }

    // brick에 더 고운 벽돌이 있었는지다. 고르지 않은 벽돌과 뺀 벽돌도 센다. 고른 벽돌에 따라 답이
    // 달라지지 않게 한다.
    bool HasChildren(uint32 brick) const noexcept {
        return hasChildren_[brick] != 0;
    }

    // Remove로 뺀 벽돌인지다.
    bool IsRemoved(uint32 brick) const noexcept {
        return Find(bricks_[brick].step, bricks_[brick].cell) != brick;
    }

    // 벽돌을 색인에서 뺀다. 번호는 그대로다.
    ROCKS_IGNISCORE_API void Remove(uint32 brick) noexcept;

    // 색인 칸을 덮는 단계 step 벽돌의 번호다. 없으면 NoBrick이다. cell은 볼륨 안이어야 한다.
    ROCKS_IGNISCORE_API uint32 Find(uint32 step, const IntVec3& cell) const noexcept;

    // 색인 칸을 덮는 가장 고운 벽돌이다. 가장 거친 벽돌은 늘 있다.
    ROCKS_IGNISCORE_API uint32 FindFinest(const IntVec3& cell) const noexcept;

    const VolumeLightmapSample& Sample(uint32 brick, uint32 point) const noexcept {
        return samples_[IndexOf(brick, point)];
    }

    void SetSample(uint32 brick, uint32 point, const VolumeLightmapSample& sample) noexcept {
        samples_[IndexOf(brick, point)] = sample;
    }

    bool IsValid(uint32 brick, uint32 point) const noexcept {
        return isValid_[IndexOf(brick, point)] != 0;
    }

    void SetValid(uint32 brick, uint32 point) noexcept {
        isValid_[IndexOf(brick, point)] = 1;
    }

    // position을 덮는 단계 step 벽돌의 표본이다. 표본 사이거나 그런 벽돌이 없으면 표본 여덟 개를
    // 삼선형으로 섞는다. 없는 자리의 표본은 더 거친 벽돌에서 같은 방법으로 구한다. 볼륨 밖은 그
    // 단계의 가장자리 표본이다. 읽는 표본은 모두 채워져 있어야 한다.
    ROCKS_IGNISCORE_API VolumeLightmapSample SampleAt(uint32 step,
                                                      const IntVec3& position) const noexcept;

private:
    static usize IndexOf(uint32 brick, uint32 point) noexcept {
        return static_cast<usize>(brick) * BakeVolumeBrickPoints + point;
    }

    // cells_[step]의 자리다.
    usize CellIndex(uint32 step, const IntVec3& cell) const noexcept;

    BakeVolumeGrid grid_;
    Array<BakeVolumeBrick> bricks_;
    Array<uint8> hasChildren_;
    Array<VolumeLightmapSample> samples_;
    Array<uint8> isValid_;
    // 단계마다, 그 단계 벽돌 자리마다의 벽돌 번호다.
    Array<uint32> cells_[BakeVolumeStepCount];
};

} // namespace rocks::ignis
