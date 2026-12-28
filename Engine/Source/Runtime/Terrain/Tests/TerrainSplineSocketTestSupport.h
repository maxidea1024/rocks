#pragma once

// 메시가 있는 spline 점의 시험 공용 틀이다(Docs/Design/Terrain 8.13.9절): 점에 메시를 놓고, UE
// FTransform의 곱을 축으로 풀어 쓴 참조로 socket의 자리를 구한다.

#include <Core/Math/MathUtility.h>
#include <Core/Math/RandomStream.h>
#include <Core/Math/Rotator.h>
#include <Core/Math/Vector3.h>
#include <Core/Move.h>
#include <Object/AssetId.h>
#include <Terrain/Splines/TerrainSplinePointMesh.h>
#include <Terrain/Splines/TerrainSplinePointValues.h>
#include <Terrain/Splines/TerrainSplineSocket.h>

namespace rocks::test::terrain_spline {

// 점에 놓는 메시의 id들이다. 에셋은 없다.
inline constexpr AssetId SplineCrossing{Guid{0x63726f7373696e67ull, 1}};
inline constexpr AssetId SplineBridge{Guid{0x6272696467650000ull, 2}};

// 점에 mesh를 놓는다. 다른 메시 값은 기본값이다.
inline bool SetSplineTestMesh(TerrainSplinePointValues& point, const AssetId& mesh) noexcept {
    TerrainSplinePointMesh value;
    if (!value.mesh.TryAssign(mesh, StringView())) {
        return false;
    }

    auto shared = TerrainSplineShared<TerrainSplinePointMesh>::Make(Move(value));
    if (!shared) {
        return false;
    }

    point.mesh = shared.Value();
    return true;
}

inline TerrainSplineSocket SplineTestSocket(Name name, const Vec3d& location,
                                            double yaw = 0.0) noexcept {
    return TerrainSplineSocket{name, location, Rotator<double>(0.0, yaw, 0.0)};
}

// 회전한 세 축이다(UE FRotationMatrix).
struct SplineReferenceAxes {
    explicit SplineReferenceAxes(const Rotator<double>& rotation) noexcept {
        const auto radians = [](double degrees) noexcept {
            return degrees * math::Pi<double> / 180.0;
        };
        const double sp = math::Sin(radians(rotation.pitch));
        const double cp = math::Cos(radians(rotation.pitch));
        const double sy = math::Sin(radians(rotation.yaw));
        const double cy = math::Cos(radians(rotation.yaw));
        const double sr = math::Sin(radians(rotation.roll));
        const double cr = math::Cos(radians(rotation.roll));
        x = Vec3d(cp * cy, cp * sy, sp);
        y = Vec3d(sr * sp * cy - cr * sy, sr * sp * sy + cr * cy, -sr * cp);
        z = Vec3d(-(cr * sp * cy + sr * sy), cy * sr - cr * sp * sy, cr * cp);
    }

    Vec3d Rotate(const Vec3d& value) const noexcept {
        return x * value.x + y * value.y + z * value.z;
    }

    Vec3d x;
    Vec3d y;
    Vec3d z;
};

// socket의 spline 좌표 자리다: 메시 배율을 곱하고 점의 회전으로 돌려 점의 자리에 더한다.
inline Vec3d ReferenceSocketLocation(const TerrainSplinePointValues& point,
                                     const TerrainSplineSocket& socket) noexcept {
    const Vec3d scaled(socket.location.x * point.meshScale.x, socket.location.y * point.meshScale.y,
                       socket.location.z * point.meshScale.z);
    return point.location + SplineReferenceAxes(point.rotation).Rotate(scaled);
}

// socket의 자리에서 본 방향 local이다. 배율은 회전을 바꾸지 않는다(배율이 양수일 때).
inline Vec3d ReferenceSocketDirection(const TerrainSplinePointValues& point,
                                      const TerrainSplineSocket& socket,
                                      const Vec3d& local) noexcept {
    return SplineReferenceAxes(point.rotation)
        .Rotate(SplineReferenceAxes(socket.rotation).Rotate(local));
}

inline double SplineRandomBetween(RandomStream& random, double low, double high) noexcept {
    return low + (high - low) * random.NextDouble01();
}

inline Vec3d SplineRandomVector(RandomStream& random, double extent) noexcept {
    const double x = SplineRandomBetween(random, -extent, extent);
    const double y = SplineRandomBetween(random, -extent, extent);
    return Vec3d(x, y, SplineRandomBetween(random, -extent, extent));
}

// pitch는 ±80도 안이다: 90도 근처에서는 yaw와 roll을 가를 수 없다.
inline Rotator<double> SplineRandomRotation(RandomStream& random) noexcept {
    const double pitch = SplineRandomBetween(random, -80.0, 80.0);
    const double yaw = SplineRandomBetween(random, -180.0, 180.0);
    return Rotator<double>(pitch, yaw, SplineRandomBetween(random, -180.0, 180.0));
}

} // namespace rocks::test::terrain_spline
