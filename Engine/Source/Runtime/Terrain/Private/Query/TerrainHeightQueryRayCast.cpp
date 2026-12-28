// World 없는 지형 높이 질의의 RayCast(Docs/Design/Terrain 4.4절 TN1f 세부·7.4절 trace).
#include <Platform/PlatformMath.h>
#include <Core/Assert.h>
#include <Core/Math/IntersectionCast.h>
#include <Core/Math/MathUtility.h>
#include <Terrain/Query/TerrainHeightQuery.h>
#include <Terrain/TerrainHeightCodec.h>

namespace rocks {

namespace {

// UE Chaos TRayTriangleIntersectionDefaultToleranceProvider(UE_SMALL_NUMBER — Triangle.h:368–372).
constexpr double RayParallelTolerance = 1e-8;
constexpr double RayBaryTolerance = 1e-8;
// 블록 높이 범위 거르기의 여유(cm, 로컬). 삼각형 허용 오차로 범위를 아주 조금 넘는 맞음도 놓치지
// 않게 높이 한 단계(1/128 cm)를 더한다.
constexpr double RayBoundsMargin = 1.0 / 128.0;
constexpr double RayInfinity = platform::PlatformMath::Infinity<double>();

// UE Chaos RayTriangleIntersectionAndBary(Triangle.h:375–418)를 그대로 옮긴 양면 시험이다. dir은
// 단위 벡터이고 time은 거리다. normal은 ray가 온 쪽을 향한다.
bool RayTriangle(const Vec3d& start, const Vec3d& dir, double length, const Vec3d& a,
                 const Vec3d& b, const Vec3d& c, double& time, Vec3d& normal) noexcept {
    const Vec3d ab = b - a;
    const Vec3d ac = c - a;
    const Vec3d face = Cross(ab, ac);
    const Vec3d negativeDir = -dir;
    const double denominator = Dot(negativeDir, face);
    if (math::Abs(denominator) < RayParallelTolerance) {
        return false;
    }

    const double inverse = 1.0 / denominator;
    const Vec3d rayToA = start - a;
    const double hitTime = Dot(rayToA, face) * inverse;
    if (hitTime < 0.0 || hitTime > length) {
        return false;
    }

    const Vec3d rayToACrossDir = Cross(negativeDir, rayToA);
    const double u = Dot(ac, rayToACrossDir) * inverse;
    if (u < -RayBaryTolerance || u > 1.0 + RayBaryTolerance) {
        return false;
    }

    const double v = -Dot(ab, rayToACrossDir) * inverse;
    if (v < -RayBaryTolerance || v + u > 1.0 + RayBaryTolerance) {
        return false;
    }

    auto unit = face.TryNormalize();
    if (!unit) {
        return false;
    }

    time = hitTime;
    normal = denominator > 0.0 ? unit.Value() : -unit.Value();
    return true;
}

// 2D 격자 걷기(Amanatides–Woo)다. 칸 크기 cellSize, 왼쪽 아래 gridMin, 칸 수 cellsX × cellsY인
// 격자를 ray (origin, dir)의 매개변수 [t0, t1] 동안 지나는 칸 순서로 visit(칸 x, 칸 y, 들어온 t,
// 나간 t)를 부른다. visit가 거짓이면 멈춘다. 경계 시각은 매번 원점에서 다시 구해 누적 오차가 없다.
template <typename Visit>
void RayWalkGrid(double originX, double originY, double dirX, double dirY, double gridMinX,
                 double gridMinY, double cellSize, int32 cellsX, int32 cellsY, double t0, double t1,
                 Visit&& visit) noexcept {
    auto cellOf = [](double position, double gridMin, double size, int32 cells) noexcept {
        const double cell = math::Floor((position - gridMin) / size);
        return static_cast<int32>(math::Clamp(cell, 0.0, static_cast<double>(cells - 1)));
    };
    auto nextBoundary = [](double origin, double dir, double gridMin, double size,
                           int32 cell) noexcept {
        if (dir == 0.0) {
            return RayInfinity;
        }

        const double boundary = gridMin + size * static_cast<double>(dir > 0.0 ? cell + 1 : cell);
        return (boundary - origin) / dir;
    };

    int32 cellX = cellOf(originX + dirX * t0, gridMinX, cellSize, cellsX);
    int32 cellY = cellOf(originY + dirY * t0, gridMinY, cellSize, cellsY);
    const int32 stepX = dirX > 0.0 ? 1 : (dirX < 0.0 ? -1 : 0);
    const int32 stepY = dirY > 0.0 ? 1 : (dirY < 0.0 ? -1 : 0);
    double enter = t0;
    while (true) {
        const double exitX = nextBoundary(originX, dirX, gridMinX, cellSize, cellX);
        const double exitY = nextBoundary(originY, dirY, gridMinY, cellSize, cellY);
        const double exit = math::Min(math::Min(exitX, exitY), t1);
        if (!visit(cellX, cellY, enter, math::Max(enter, exit))) {
            return;
        }

        if (exit >= t1) {
            return;
        }

        if (exitX < exitY) {
            cellX += stepX;
        } else {
            cellY += stepY;
        }

        enter = math::Max(enter, exit);
        if (cellX < 0 || cellX >= cellsX || cellY < 0 || cellY >= cellsY) {
            return;
        }
    }
}

// ray가 [low, high] × [low, high] 사각형(축마다)에 든 매개변수 구간을 [t0, t1]에 좁힌다.
bool RayClipAxis(double origin, double dir, double low, double high, double& t0,
                 double& t1) noexcept {
    if (dir == 0.0) {
        return origin >= low && origin <= high;
    }

    double enter = (low - origin) / dir;
    double exit = (high - origin) / dir;
    if (enter > exit) {
        const double swapped = enter;
        enter = exit;
        exit = swapped;
    }

    t0 = math::Max(t0, enter);
    t1 = math::Min(t1, exit);
    return t0 <= t1;
}

} // namespace

Optional<TerrainRayHit> TerrainHeightQuery::RayCast(const Vec3d& origin, const Vec3d& direction,
                                                    double maxDistance, const Vec3d& scale,
                                                    TerrainRayHoles holes) const noexcept {
    ROCKS_ASSERT(origin.IsFinite() && direction.IsFinite() && direction != Vec3d::Zero());
    ROCKS_ASSERT(!math::IsNaN(maxDistance) && maxDistance >= 0.0);
    ROCKS_ASSERT(scale.IsFinite() && scale.x != 0.0 && scale.y != 0.0 && scale.z != 0.0);

    // 시험은 scale 공간(UE Chaos와 같은 공간)에서 단위 방향으로 한다. 로컬 t = 거리 / length.
    const Vec3d scaledOrigin = origin * scale;
    const Vec3d scaledDirection = direction * scale;
    const double length = scaledDirection.Length();
    auto unitDirection = scaledDirection.TryNormalize();
    if (!unitDirection || !(length > 0.0) || !math::IsFinite(length)) {
        // 유한한 0 아닌 방향과 0 아닌 scale이면 생기지 않는다(넘침 — 계약 위반).
        ROCKS_ASSERT(false);
        return NullOpt;
    }

    const Ray<double> scaledRay(scaledOrigin, unitDirection.Value());
    const double scaledMax = maxDistance * length;
    const double size = componentSizeQuads_;
    double best = RayInfinity; // 로컬 t
    double bestScaled = RayInfinity;
    TerrainRayHit hit;

    // 칸 하나의 두 삼각형(P0·P1·P3, P0·P3·P2 — Chaos VisitRaycast 순서). 구멍은 PassThrough면
    // 건너뛴다.
    auto testQuad = [&](int32 component, int32 quadX, int32 quadY) noexcept {
        if (holes == TerrainRayHoles::PassThrough && IsHole(component, quadX, quadY)) {
            return;
        }

        Vec3d points[4];
        CellPoints(component, quadX, quadY, scale, points);
        const Vec3d* triangles[2][3] = {{&points[0], &points[1], &points[3]},
                                        {&points[0], &points[3], &points[2]}};
        for (const auto& triangle : triangles) {
            double time = 0.0;
            Vec3d normal;
            if (RayTriangle(scaledOrigin, unitDirection.Value(), scaledMax, *triangle[0],
                            *triangle[1], *triangle[2], time, normal) &&
                time < bestScaled) {
                bestScaled = time;
                best = time / length;
                const IntVec2 base = components_[static_cast<usize>(component)].sectionBase;
                hit.distance = best;
                hit.position = origin + direction * best;
                hit.normal = normal;
                hit.component = component;
                hit.quad = IntVec2(base.x + quadX, base.y + quadY);
            }
        }
    };

    // component는 행 우선 순서로 보되, 높이 범위 상자 진입이 지금 찾은 것보다 늦으면 건너뛴다.
    const usize blocksPerComponent =
        static_cast<usize>(blocksPerSide_) * static_cast<usize>(blocksPerSide_);
    for (const int32 component : grid_.RowMajorOrder()) {
        const usize index = static_cast<usize>(component);
        const IntVec2 base = components_[index].sectionBase;
        const double lowZ =
            static_cast<double>(TerrainHeightCodec::ToLocalHeight(componentMin_[index])) -
            RayBoundsMargin;
        const double highZ =
            static_cast<double>(TerrainHeightCodec::ToLocalHeight(componentMax_[index])) +
            RayBoundsMargin;
        const Vec3d cornerA(base.x * scale.x, base.y * scale.y, lowZ * scale.z);
        const Vec3d cornerB((base.x + size) * scale.x, (base.y + size) * scale.y, highZ * scale.z);
        const Box<double> box(
            Vec3d(math::Min(cornerA.x, cornerB.x), math::Min(cornerA.y, cornerB.y),
                  math::Min(cornerA.z, cornerB.z)),
            Vec3d(math::Max(cornerA.x, cornerB.x), math::Max(cornerA.y, cornerB.y),
                  math::Max(cornerA.z, cornerB.z)));
        const RayHit<double> entry = Raycast(scaledRay, box, math::Min(scaledMax, bestScaled));
        if (!entry.IsHit()) {
            continue;
        }

        // 로컬 공간에서 ray가 component xy 사각형에 든 구간.
        double t0 = 0.0;
        double t1 = math::Min(maxDistance, best);
        if (!RayClipAxis(origin.x, direction.x, base.x, base.x + size, t0, t1) ||
            !RayClipAxis(origin.y, direction.y, base.y, base.y + size, t0, t1)) {
            continue;
        }

        const usize blockBase = index * blocksPerComponent;
        RayWalkGrid(
            origin.x, origin.y, direction.x, direction.y, base.x, base.y, BlockQuads,
            blocksPerSide_, blocksPerSide_, t0, t1,
            [&](int32 blockX, int32 blockY, double enter, double exit) noexcept {
                if (enter > best) {
                    return false;
                }

                const usize block =
                    blockBase + static_cast<usize>(blockY * blocksPerSide_ + blockX);
                const double blockLow =
                    static_cast<double>(TerrainHeightCodec::ToLocalHeight(blockMin_[block])) -
                    RayBoundsMargin;
                const double blockHigh =
                    static_cast<double>(TerrainHeightCodec::ToLocalHeight(blockMax_[block])) +
                    RayBoundsMargin;
                const double zEnter = origin.z + direction.z * enter;
                const double zExit = origin.z + direction.z * exit;
                if (math::Max(zEnter, zExit) < blockLow || math::Min(zEnter, zExit) > blockHigh) {
                    return true;
                }

                const int32 firstX = blockX * BlockQuads;
                const int32 firstY = blockY * BlockQuads;
                const int32 quadsX = math::Min(BlockQuads, componentSizeQuads_ - firstX);
                const int32 quadsY = math::Min(BlockQuads, componentSizeQuads_ - firstY);
                RayWalkGrid(origin.x, origin.y, direction.x, direction.y, base.x + firstX,
                            base.y + firstY, 1.0, quadsX, quadsY, enter, exit,
                            [&](int32 quadX, int32 quadY, double quadEnter, double) noexcept {
                                if (quadEnter > best) {
                                    return false;
                                }

                                testQuad(component, firstX + quadX, firstY + quadY);
                                return true;
                            });
                return true;
            });
    }

    if (!(best < RayInfinity)) {
        return NullOpt;
    }

    return hit;
}

} // namespace rocks
