// navigation 자료가 준비되었는지 보기(Docs/Design/Navigation 10.3.3절).
#include <Navigation/NavigationWorldSubsystem.h>

#include "NavBoundsTiles.h"
#include "NavMeshState.h"
#include "NavValidation.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>

namespace rocks {

namespace {

// 선분 start-end와 칸이 수평으로 겹치는지다. 축마다 칸 안에 드는 구간을 좁혀 간다.
bool SegmentCrossesTile(const Vec3d& start, const Vec3d& end, const Box<double>& tile) noexcept {
    const Vec3d span = end - start;
    double enter = 0.0;
    double leave = 1.0;
    const double from[2] = {start.x, start.y};
    const double along[2] = {span.x, span.y};
    const double low[2] = {tile.min.x, tile.min.y};
    const double high[2] = {tile.max.x, tile.max.y};
    for (usize axis = 0; axis < 2; ++axis) {
        if (along[axis] == 0.0) {
            if (from[axis] < low[axis] || from[axis] > high[axis]) {
                return false;
            }

            continue;
        }

        const double a = (low[axis] - from[axis]) / along[axis];
        const double b = (high[axis] - from[axis]) / along[axis];
        enter = math::Max(enter, math::Min(a, b));
        leave = math::Min(leave, math::Max(a, b));
    }

    return enter <= leave;
}

double PointToSegmentSquared(double x, double y, const Vec3d& start, const Vec3d& end) noexcept {
    const double dx = end.x - start.x;
    const double dy = end.y - start.y;
    const double lengthSquared = dx * dx + dy * dy;
    double t = 0.0;
    if (lengthSquared > 0.0) {
        t = math::Clamp(((x - start.x) * dx + (y - start.y) * dy) / lengthSquared, 0.0, 1.0);
    }

    const double offsetX = start.x + dx * t - x;
    const double offsetY = start.y + dy * t - y;
    return offsetX * offsetX + offsetY * offsetY;
}

// 선분에서 좌표 칸까지 수평 거리의 제곱이다.
double SegmentToTileSquared(const Vec3d& start, const Vec3d& end, NavTileCoord coord,
                            const Vec3d& origin, double tileWidth) noexcept {
    const Box<double> tile = navigation::TileAreaOf(coord, origin, tileWidth);
    if (SegmentCrossesTile(start, end, tile)) {
        return 0.0;
    }

    // 겹치지 않으면 가장 가까운 짝은 선분의 끝이나 칸의 모서리를 낀다.
    double nearest = math::Min(navigation::TileDistanceSquared(coord, origin, tileWidth, start),
                               navigation::TileDistanceSquared(coord, origin, tileWidth, end));
    for (const double x : {tile.min.x, tile.max.x}) {
        for (const double y : {tile.min.y, tile.max.y}) {
            nearest = math::Min(nearest, PointToSegmentSquared(x, y, start, end));
        }
    }

    return nearest;
}

} // namespace

bool NavigationWorldSubsystem::IsTileReady(usize agent, NavTileCoord coord) const noexcept {
    const NavMesh::State* state =
        agent < navMeshes_.Size() ? NavMeshInternal::StateOf(navMeshes_[agent]) : nullptr;
    if (state == nullptr) {
        return false;
    }

    if (state->mesh->getTileAt(coord.x, coord.y, 0) != nullptr) {
        return true;
    }

    // 붙은 tile이 없으면 지었더니 비어 있던 좌표인지 본다(ND85).
    return navigation::InBoundsTiles(state->bounds.View(), state->origin,
                                     static_cast<double>(state->plan.tileWidth), coord) &&
           !IsTilePending(agent, coord) && !IsTileBuilding(agent, coord) &&
           !IsTileUnloaded(agent, coord) && (!activeTiles_ || IsTileActive(agent, coord));
}

bool NavigationWorldSubsystem::IsDataReadyAround(const Vec3d& start, const Vec3d& end,
                                                 double radius,
                                                 const NavAgentProperties& agent) noexcept {
    if (navMeshes_.IsEmpty() || !navigation::IsFiniteVector(start) ||
        !navigation::IsFiniteVector(end) || !math::IsFinite(radius) || radius < 0.0) {
        return false;
    }

    // 모르는 이름과 크기의 Warning은 이어지는 질의가 남긴다.
    const usize index = FindAgent(agent).index;
    const NavMesh::State* state = NavMeshInternal::StateOf(navMeshes_[index]);
    if (state == nullptr || state->bounds.IsEmpty()) {
        return false;
    }

    const double tileWidth = static_cast<double>(state->plan.tileWidth);
    navigation::NavBoundsTiles built =
        navigation::TilesOf(state->bounds[0], state->origin, tileWidth);
    for (const Box<double>& box : state->bounds) {
        const navigation::NavBoundsTiles tiles = navigation::TilesOf(box, state->origin, tileWidth);
        built.firstX = math::Min(built.firstX, tiles.firstX);
        built.lastX = math::Max(built.lastX, tiles.lastX);
        built.firstY = math::Min(built.firstY, tiles.firstY);
        built.lastY = math::Max(built.lastY, tiles.lastY);
    }

    // 거리 상자의 바깥 줄에는 닿는 tile이 있다. 상자가 지은 범위를 넘으면 훑을 것도 없다.
    const Vec3d reach(radius, radius, 0.0);
    const Box<double> touched(
        Vec3d(math::Min(start.x, end.x), math::Min(start.y, end.y), 0.0) - reach,
        Vec3d(math::Max(start.x, end.x), math::Max(start.y, end.y), 0.0) + reach);
    const navigation::NavBoundsTiles range = navigation::TilesOf(touched, state->origin, tileWidth);
    if (range.firstX < built.firstX || range.lastX > built.lastX || range.firstY < built.firstY ||
        range.lastY > built.lastY) {
        return false;
    }

    for (int32 y = static_cast<int32>(range.firstY); y <= static_cast<int32>(range.lastY); ++y) {
        for (int32 x = static_cast<int32>(range.firstX); x <= static_cast<int32>(range.lastX);
             ++x) {
            const NavTileCoord coord{x, y};
            if (SegmentToTileSquared(start, end, coord, state->origin, tileWidth) <=
                    radius * radius &&
                !IsTileReady(index, coord)) {
                return false;
            }
        }
    }

    return true;
}

} // namespace rocks
