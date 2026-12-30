// Sculpt와 Erase의 식(Docs/Design/Terrain 8.9.2절 — UE LandscapeEdModePaintTools.cpp:508–835).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainSculptMath.h"

#include <Core/Assert.h>
#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Terrain/TerrainAllocator.h>
#include <Terrain/TerrainHeightCodec.h>
#include <TerrainTools/Sculpt/TerrainSculpt.h>

namespace rocks {

using namespace terrain_sculpt_math;

namespace {

// 초를 곱해 느려진 만큼을 되돌리는 배율이다(UE의 3.0).
constexpr double RaiseSpeed = 3.0;
// clay가 읽는 둘레다.
constexpr int32 RaiseClayMargin = 1;

Vec3d RaiseUnit(const Vec3d& value) noexcept {
    return value.NormalizedOr(Vec3d(0.0, 0.0, 0.0));
}

// 붓 아래의 평균 평면이다. 좌표는 지형 World scale(cm)이다.
struct RaisePlane {
    Vec3d point{};
    Vec3d normal{};
    bool isValid = false;
};

// 칸마다 두 면의 법선을 네 정점에 더한다(UE와 같은 배분 — 대각선의 두 정점은 두 면을 모두 받는다).
void RaiseAddNormals(const TerrainHeightGrid& grid, const Vec3d& unitScale,
                     Array<Vec3d>& normals) noexcept {
    const auto vertex = [&](int32 x, int32 y) noexcept {
        return Vec3d(static_cast<double>(x) * unitScale.x, static_cast<double>(y) * unitScale.y,
                     static_cast<double>(grid.At(x, y)) * unitScale.z);
    };
    for (int32 y = grid.bounds.min.y; y + 1 < grid.bounds.max.y; ++y) {
        for (int32 x = grid.bounds.min.x; x + 1 < grid.bounds.max.x; ++x) {
            const Vec3d corner00 = vertex(x, y);
            const Vec3d corner10 = vertex(x + 1, y);
            const Vec3d corner01 = vertex(x, y + 1);
            const Vec3d corner11 = vertex(x + 1, y + 1);
            const Vec3d first = RaiseUnit(Cross(corner00 - corner10, corner10 - corner11));
            const Vec3d second = RaiseUnit(Cross(corner11 - corner01, corner01 - corner00));
            normals[grid.IndexOf(x, y)] += first + second;
            normals[grid.IndexOf(x + 1, y)] += first;
            normals[grid.IndexOf(x, y + 1)] += second;
            normals[grid.IndexOf(x + 1, y + 1)] += first + second;
        }
    }
}

RaisePlane RaiseAverage(const TerrainBrushValues& brush, const TerrainHeightGrid& grid,
                        const Vec3d& unitScale, Span<const Vec3d> normals) noexcept {
    Vec3d point(0.0, 0.0, 0.0);
    Vec3d normal(0.0, 0.0, 0.0);
    double total = 0.0;
    for (int32 y = brush.bounds.min.y; y < brush.bounds.max.y; ++y) {
        for (int32 x = brush.bounds.min.x; x < brush.bounds.max.x; ++x) {
            const double weight = static_cast<double>(brush.At(x, y));
            if (weight <= 0.0) {
                continue;
            }

            point += Vec3d(static_cast<double>(x), static_cast<double>(y),
                           static_cast<double>(grid.At(x, y))) *
                     weight;
            normal += RaiseUnit(normals[grid.IndexOf(x, y)]) * weight;
            total += weight;
        }
    }

    RaisePlane plane;
    if (total <= 0.0) {
        return plane;
    }

    point = point * (1.0 / total);
    plane.point = Vec3d(point.x * unitScale.x, point.y * unitScale.y, point.z * unitScale.z);
    plane.normal = RaiseUnit(normal);
    // 면 법선은 모두 위를 보므로 평균도 위를 본다.
    plane.isValid = plane.normal.z > 0.0;
    return plane;
}

} // namespace

float TerrainSculpt::StrengthScale(float brushRadius, double scaleZ) noexcept {
    const double size = math::Abs(scaleZ);
    const float reach = brushRadius * TerrainHeightCodec::InverseHeightScale;
    return size > 0.0 ? static_cast<float>(static_cast<double>(reach) / size) : 0.0f;
}

float TerrainSculpt::RaiseAmount(float strength, float brushRadius, double scaleZ,
                                 double seconds) noexcept {
    const float duration = static_cast<float>(math::Clamp(seconds, 0.0, MaxSeconds) * RaiseSpeed);
    return strength * StrengthScale(brushRadius, scaleZ) * duration;
}

void TerrainSculpt::Raise(const TerrainBrushValues& brush, float amount, bool isLowering,
                          TerrainHeightGrid& grid) noexcept {
    if (!(amount > 0.0f)) {
        return;
    }

    ROCKS_ASSERT(brush.IsEmpty() || grid.Covers(brush.bounds, 0));
    const float step = math::Max(amount, 1.0f);
    SculptForEach(brush, grid, [&](int32, int32, float value, uint16& height) noexcept {
        const int32 change = math::RoundToInt32(SculptClampHeight(value * step));
        const int32 current = height;
        height = SculptClamp(isLowering ? current - change : current + change);
    });
}

Result<void> TerrainSculpt::RaiseClay(const TerrainBrushValues& brush, float amount,
                                      bool isLowering, const Vec3d& scale,
                                      TerrainHeightGrid& grid) noexcept {
    if (brush.IsEmpty() || !(amount > 0.0f)) {
        return Result<void>::Success();
    }

    ROCKS_ASSERT(grid.Covers(brush.bounds, RaiseClayMargin));
    // 16 bit 높이 하나의 World 높이까지 넣은 scale이다. 뒤집힌 scale도 같은 모양으로 본다.
    const Vec3d unitScale(math::Abs(scale.x), math::Abs(scale.y),
                          math::Abs(scale.z) * TerrainHeightCodec::HeightScale);
    if (!(unitScale.x > 0.0 && unitScale.y > 0.0 && unitScale.z > 0.0)) {
        return Result<void>::Success();
    }

    Array<Vec3d> normals(TerrainAllocator());
    if (auto resized = normals.TryResize(grid.heights.Size()); !resized) {
        return resized;
    }

    RaiseAddNormals(grid, unitScale, normals);
    const RaisePlane plane = RaiseAverage(brush, grid, unitScale, normals.View());
    if (!plane.isValid) {
        return Result<void>::Success();
    }

    const double push = static_cast<double>(amount) * unitScale.z * (isLowering ? -1.0 : 1.0);
    const Vec3d point = plane.point + plane.normal * push;
    const double distance = Dot(plane.normal, point);
    SculptForEach(brush, grid, [&](int32 x, int32 y, float value, uint16& height) noexcept {
        const double worldX = static_cast<double>(x) * unitScale.x;
        const double worldY = static_cast<double>(y) * unitScale.y;
        const double worldZ =
            (distance - plane.normal.x * worldX - plane.normal.y * worldY) / plane.normal.z;
        const float target = static_cast<float>(worldZ / unitScale.z);
        const float mixed = SculptLerp(static_cast<float>(height), target, value);
        const int32 painted = math::RoundToInt32(SculptClampHeight(mixed));
        const int32 current = height;
        height =
            SculptClamp(isLowering ? math::Min(painted, current) : math::Max(painted, current));
    });
    return Result<void>::Success();
}

void TerrainSculpt::Erase(const TerrainBrushValues& brush, float strength,
                          TerrainHeightGrid& grid) noexcept {
    ROCKS_ASSERT(brush.IsEmpty() || grid.Covers(brush.bounds, 0));
    SculptForEach(brush, grid, [&](int32, int32, float value, uint16& height) noexcept {
        const float amount = math::Clamp(value * strength, 0.0f, 1.0f);
        height = SculptPull(height, TerrainHeightCodec::MidValue, amount);
    });
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
