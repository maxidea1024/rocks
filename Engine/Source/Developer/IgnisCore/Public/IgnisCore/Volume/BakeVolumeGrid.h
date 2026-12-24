#pragma once

#include <Base/Types.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Vector3.h>

namespace rocks::ignis {

// 벽돌 한 변의 표본 칸 수다(UE BrickSize).
inline constexpr int32 BakeVolumeBrickSize = 4;
// 벽돌 하나의 표본점 수다(테두리는 후처리가 채운다).
inline constexpr uint32 BakeVolumeBrickPoints = 64;
// 벽돌 단계 수다. 단계 0이 가장 곱고 단계마다 표본 간격이 네 배다(UE MaxRefinementLevels).
inline constexpr uint32 BakeVolumeStepCount = 3;
inline constexpr uint32 BakeVolumeCoarsestStep = BakeVolumeStepCount - 1;

// 단계 step 벽돌 한 변의 색인 칸 수다. 단계 step의 표본 간격이 h₀의 몇 배인지이기도 하다.
constexpr int32 BakeVolumeBrickCells(uint32 step) noexcept {
    return 1 << (2 * step);
}

// world 격자의 표본점 번호다. 볼륨의 범위가 바뀌어도 같은 자리는 같은 번호다.
struct BakeVolumeGridPoint {
    friend constexpr bool operator==(const BakeVolumeGridPoint&,
                                     const BakeVolumeGridPoint&) noexcept = default;

    int64 x = 0;
    int64 y = 0;
    int64 z = 0;
};

// 볼륨 라이트맵의 격자다(Docs/Design/Ignis 14.18.3절). 표본점은 간격 cellSize(h₀)의 격자이고, 색인
// 칸 하나는 단계 0 벽돌 하나(표본 네 칸)다. 가장 거친 벽돌이 topBricks개 놓인다.
//
// 격자는 world 배수에서 h₀의 0.381966배 어긋난다. 10·50·100 cm 격자로 지은 바닥과 벽이 표본 평면과
// 겹치면 열린 공간의 표본이 무효가 되기 때문이다(결정 IGD118).
//
// 예:
//   const BakeVolumeGrid grid = MakeBakeVolumeGrid(low, high, scene.origin, 200.0);
//   const Vec3d point = grid.PointAt(IntVec3(4, 0, 0));
struct BakeVolumeGrid {
    friend constexpr bool operator==(const BakeVolumeGrid&,
                                     const BakeVolumeGrid&) noexcept = default;

    // 표본점 번호 0의 world 격자 번호다.
    BakeVolumeGridPoint first;
    // 표본점 번호 0의 자리(장면 원점 기준 cm)다.
    Vec3d minimum;
    // 가장 고운 표본 간격(cm)이다.
    double cellSize = 0.0;
    IntVec3 topBricks;

    // 색인 텍스처의 칸 수다.
    IntVec3 IndexCells() const noexcept {
        return topBricks * BakeVolumeBrickCells(BakeVolumeCoarsestStep);
    }

    // 표본점의 자리(장면 원점 기준)다. sample은 h₀ 단위의 번호다.
    Vec3d PointAt(const IntVec3& sample) const noexcept {
        return minimum + Vec3d(sample.x * cellSize, sample.y * cellSize, sample.z * cellSize);
    }

    BakeVolumeGridPoint GridPointAt(const IntVec3& sample) const noexcept {
        return BakeVolumeGridPoint{first.x + sample.x, first.y + sample.y, first.z + sample.z};
    }

    // 볼륨의 높은 쪽 끝(장면 원점 기준)이다.
    Vec3d Maximum() const noexcept {
        return PointAt(IndexCells() * BakeVolumeBrickSize);
    }
};

// 셀을 키운 까닭이다(IGN042의 첫 값).
enum class BakeVolumeGrowth : uint8 {
    None = 0,
    // 색인 칸이 BakeVolumeMaxIndexCells를 넘었다.
    Index = 1,
    // 거친 벽돌만으로 메모리 상한을 넘었다.
    Memory = 2,
};

// 색인 칸 수의 상한이다(칸마다 4 byte라 64 MiB).
inline constexpr int64 BakeVolumeMaxIndexCells = int64{1} << 24;

// 범위 [low, high](장면 원점 기준)를 덮는 격자를 만든다. 색인이 상한을 넘으면 간격을 두 배씩
// 키운다. 결과의 cellSize가 인자와 다르면 키운 것이다.
//
// 인자: origin은 BakeScene::origin, cellSize는 0보다 큰 값이다. 모두 유한해야 한다.
// 결정적 부동소수점 상태에서 쓴다.
ROCKS_IGNISCORE_API BakeVolumeGrid MakeBakeVolumeGrid(const Vec3d& low, const Vec3d& high,
                                                      const Vec3d& origin,
                                                      double cellSize) noexcept;

// world 격자의 표본점 point의 world 자리(cm)다. 장면 원점을 거치지 않으므로, 원점이 다른 두 굽기도
// 같은 번호에서 bit까지 같은 값을 얻는다. 런타임은 Level마다의 볼륨 조각을 범위가 똑같을 때만
// 합친다(Docs/Design/Renderer 30.6.10절).
ROCKS_IGNISCORE_API Vec3d BakeVolumeWorldPoint(const BakeVolumeGridPoint& point,
                                               double cellSize) noexcept;

// 표본점마다 다른 표본열의 seed다. salt가 다르면 서로 상관없는 열이다. 벽돌 단계는 넣지 않으므로
// 두 단계가 같은 자리를 표본하면 같은 열을 쓴다.
ROCKS_IGNISCORE_API uint32 BakeVolumePointSeed(uint64 sceneSeed, const BakeVolumeGridPoint& point,
                                               uint32 salt) noexcept;

} // namespace rocks::ignis
