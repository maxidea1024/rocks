#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Math/Interval.h>
#include <Core/Math/Rect.h>
#include <Core/Math/Vector3.h>
#include <Core/Optional.h>

namespace rocks {

class BoxComponent;

// 식생 볼륨의 상자다(Docs/Design/Foliage 13.7절). 기울 수 있다. 물리를 쓰지 않고 식으로 풀므로 방금
// 옮긴 볼륨도 바로 맞는다. 단위는 월드 cm다.
//
// 사용 예:
//   if (auto range = box.ClipVertical(x, y)) { TraceDown(range->max, range->min); }
struct ROCKS_FOLIAGETOOLS_API FoliageSpawnBox {
    static FoliageSpawnBox Of(const BoxComponent& box) noexcept;

    // 안쪽이 있는지다. 한 축이라도 크기가 0이면 거짓이다.
    bool HasInside() const noexcept;

    // 위에서 본, 상자를 감싸는 축 정렬 사각형이다.
    Box2<double> Area() const noexcept;

    // (x, y)를 지나는 수직선이 상자 안에 있는 높이의 범위다. 만나지 않으면 비움이다. growBy(0
    // 이상)는 상자를 옆으로 넓힐 거리다. 위아래로는 넓히지 않는다: 땅속에 묻힌 상자는 넓혀도 땅
    // 위로 나오지 않는다.
    Optional<Interval<double>> ClipVertical(double x, double y, double growBy = 0.0) const noexcept;

    // (x, y)가 가운데에서 수평으로 얼마나 먼지다(0–1). Area의 두 반 크기 가운데 큰 쪽이 1이고 더
    // 멀어도 1이다.
    double DistanceRatio(double x, double y) const noexcept;

    Vec3d center{};
    // 단위 축과 그 방향의 반 크기다.
    Vec3d axes[3] = {Vec3d(1.0, 0.0, 0.0), Vec3d(0.0, 1.0, 0.0), Vec3d(0.0, 0.0, 1.0)};
    Vec3d half{};

private:
    // 축 정렬 상자의 반 크기다.
    Vec3d Reach() const noexcept;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
