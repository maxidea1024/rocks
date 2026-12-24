#include <IgnisCore/Volume/BakeVolumeGrid.h>

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <IgnisCore/Estimate/BakeSequence.h>

namespace rocks::ignis {

namespace BakeVolumeGrid_cpp {

// 격자를 world 배수에서 미는 몫이다(1 / 황금비의 제곱).
constexpr double Offset = 0.381966;
// 가장 거친 벽돌 한 변의 h₀ 칸 수다.
constexpr int32 TopBrickSamples = BakeVolumeBrickSize * BakeVolumeBrickSize * BakeVolumeBrickSize;
// 런타임이 볼륨 안의 자리를 이 비율에서 자른다(SampleVolumeLightmap). 범위의 끝이 이 안에 든다.
constexpr double UsableFraction = 0.99;
constexpr int64 CellsPerTopBrick = int64{BakeVolumeBrickCells(BakeVolumeCoarsestStep)} *
                                   BakeVolumeBrickCells(BakeVolumeCoarsestStep) *
                                   BakeVolumeBrickCells(BakeVolumeCoarsestStep);
constexpr double MaximumTopBricks = static_cast<double>(BakeVolumeMaxIndexCells / CellsPerTopBrick);

// 간격의 하한(cm)이다. 이보다 작으면 어떤 장면도 색인에 들지 않는다.
constexpr double MinimumCellSize = 1.0e-3;

double FloorOf(double value) noexcept {
    return math::Floor(value);
}

// 축 하나의 격자다. 가장 거친 벽돌 수는 상한을 볼 때까지 실수로 둔다.
struct Axis {
    double first = 0.0;
    double minimum = 0.0;
    double topBricks = 0.0;
};

Axis MakeAxis(double low, double high, double origin, double cellSize) noexcept {
    Axis axis;
    const double shift = Offset * cellSize;
    axis.first = FloorOf((low + origin - shift) / cellSize);
    axis.minimum = axis.first * cellSize + shift - origin;
    const double samples = FloorOf(math::Max(high - axis.minimum, 0.0) / cellSize) + 1.0;
    axis.topBricks = -FloorOf(-samples / (TopBrickSamples * UsableFraction));
    return axis;
}

} // namespace BakeVolumeGrid_cpp

BakeVolumeGrid MakeBakeVolumeGrid(const Vec3d& low, const Vec3d& high, const Vec3d& origin,
                                  double cellSize) noexcept {
    using namespace BakeVolumeGrid_cpp;
    cellSize = math::Max(cellSize, MinimumCellSize);
    for (;;) {
        const Axis x = MakeAxis(low.x, high.x, origin.x, cellSize);
        const Axis y = MakeAxis(low.y, high.y, origin.y, cellSize);
        const Axis z = MakeAxis(low.z, high.z, origin.z, cellSize);
        if (x.topBricks * y.topBricks * z.topBricks > MaximumTopBricks) {
            cellSize *= 2.0;
            continue;
        }

        BakeVolumeGrid grid;
        grid.first = BakeVolumeGridPoint{static_cast<int64>(x.first), static_cast<int64>(y.first),
                                         static_cast<int64>(z.first)};
        grid.minimum = Vec3d(x.minimum, y.minimum, z.minimum);
        grid.cellSize = cellSize;
        grid.topBricks = IntVec3(static_cast<int32>(x.topBricks), static_cast<int32>(y.topBricks),
                                 static_cast<int32>(z.topBricks));
        return grid;
    }
}

Vec3d BakeVolumeWorldPoint(const BakeVolumeGridPoint& point, double cellSize) noexcept {
    using namespace BakeVolumeGrid_cpp;
    return Vec3d((static_cast<double>(point.x) + Offset) * cellSize,
                 (static_cast<double>(point.y) + Offset) * cellSize,
                 (static_cast<double>(point.z) + Offset) * cellSize);
}

uint32 BakeVolumePointSeed(uint64 sceneSeed, const BakeVolumeGridPoint& point,
                           uint32 salt) noexcept {
    constexpr uint32 WordBits = 32;
    uint32 state = salt;
    for (const uint64 value : {sceneSeed, static_cast<uint64>(point.x),
                               static_cast<uint64>(point.y), static_cast<uint64>(point.z)}) {
        state = bake_sequence::HashCombine(state, static_cast<uint32>(value));
        state = bake_sequence::HashCombine(state, static_cast<uint32>(value >> WordBits));
    }

    return state;
}

} // namespace rocks::ignis
