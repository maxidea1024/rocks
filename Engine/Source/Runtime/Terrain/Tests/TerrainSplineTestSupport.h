#pragma once

// 지형 spline 시험 공용 틀이다(Docs/Design/Terrain 8.12.8절): 도구 없이 component에 점과 segment를
// 만들고, component가 그리는 요소를 모은다.
#include <Core/Containers/Array.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <Meta/GeneratedType.h>
#include <Object/ConstructionContext.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectRegistry.h>
#include <Terrain/Splines/TerrainSplinePoint.generated.h>
#include <Terrain/Splines/TerrainSplineSegment.generated.h>
#include <Terrain/Splines/TerrainSplinesComponent.generated.h>
#include <Terrain/Splines/TerrainSplinesComponent.h>
#include <World/Primitives/RenderVisualizerLines.h>
#include <World/World.h>

namespace rocks::test::terrain_spline {

// component의 하위 객체를 비어 있는 이름으로 하나 만든다(목록에 넣지 않는다). 실패하면 null이다.
template <class T>
ObjectHandle MakeSplineObject(World& world, ObjectHandle component) noexcept {
    StringBuilder<> name(TerrainAllocator());
    for (uint32 number = 0;; ++number) {
        name.Clear();
        if (!name.TryAppendFormat("SplineObject_{}", number)) {
            return {};
        }

        const auto taken = world.Objects().IsNameTaken(world.Access(), component, name.View());
        if (!taken) {
            return {};
        }

        if (!taken.Value()) {
            break;
        }
    }

    ObjectAccessScope scope(world.Access());
    ConstructionContext construction(world.Objects(), world.Access());
    if (!construction.Create<T>(TypeIdOf<T>(), component, name.View())) {
        return {};
    }

    auto made = construction.Commit();
    return made ? made.Value().Handle() : ObjectHandle{};
}

// values의 점을 component에 더한다. 실패하면 null이다.
inline ObjectHandle AddSplinePoint(World& world, ObjectHandle component,
                                   const TerrainSplinePointValues& values) noexcept {
    const ObjectHandle point = MakeSplineObject<TerrainSplinePoint>(world, component);
    if (point.IsNull() ||
        !world.With<TerrainSplinePoint>(
            point, [&](TerrainSplinePoint& value) noexcept { return value.SetValues(values); })) {
        return {};
    }

    const bool added =
        world
            .With<TerrainSplinesComponent>(component,
                                           [&](TerrainSplinesComponent& value) noexcept {
                                               return world.Objects().AddReference(
                                                   world.Access(), component, value.points, point);
                                           })
            .IsOk();
    return added ? point : ObjectHandle{};
}

// 두 점을 잇는 segment를 component에 더한다. 실패하면 null이다.
inline ObjectHandle AddSplineSegment(World& world, ObjectHandle component, ObjectHandle start,
                                     ObjectHandle end, float startTangent,
                                     float endTangent) noexcept {
    const ObjectHandle segment = MakeSplineObject<TerrainSplineSegment>(world, component);
    if (segment.IsNull()) {
        return {};
    }

    const bool linked =
        world
            .With<TerrainSplineSegment>(
                segment,
                [&](TerrainSplineSegment& value) noexcept -> Result<void> {
                    value.start.tangentLength = startTangent;
                    value.end.tangentLength = endTangent;
                    ObjectRegistry& objects = world.Objects();
                    if (auto set =
                            objects.SetReference(world.Access(), segment, value.start.point, start);
                        !set) {
                        return set;
                    }

                    return objects.SetReference(world.Access(), segment, value.end.point, end);
                })
            .IsOk();
    const bool added =
        linked && world
                      .With<TerrainSplinesComponent>(component,
                                                     [&](TerrainSplinesComponent& value) noexcept {
                                                         return world.Objects().AddReference(
                                                             world.Access(), component,
                                                             value.segments, segment);
                                                     })
                      .IsOk();
    return added ? segment : ObjectHandle{};
}

// 받은 선과 점을 모은다.
class SplineLineSink final : public RenderVisualizerLines {
public:
    struct Line {
        Vec3d start;
        Vec3d end;
        Color color;
        float thickness = 0.0f;
        float depthBias = 0.0f;
    };

    struct Point {
        Vec3d position;
        Color color;
        float size = 0.0f;
    };

    struct Triangle {
        Vec3d a;
        Vec3d b;
        Vec3d c;
        Color color;
    };

    struct Sprite {
        Vec3d position;
        double halfSize = 0.0;
        Color color;
    };

    // 화면의 선택색이다.
    static constexpr Color Selection{255, 128, 0};

    explicit SplineLineSink(Allocator& allocator) noexcept
        : lines(allocator), points(allocator), triangles(allocator), sprites(allocator) {
    }

    Result<void> AddLine(const Vec3d& start, const Vec3d& end, Color color, float thickness,
                         float depthBias) noexcept override {
        return lines.TryPushBack(Line{start, end, color, thickness, depthBias});
    }

    Result<void> AddPoint(const Vec3d& position, Color color, float size) noexcept override {
        return points.TryPushBack(Point{position, color, size});
    }

    Result<void> AddTriangle(const Vec3d& a, const Vec3d& b, const Vec3d& c,
                             Color color) noexcept override {
        return triangles.TryPushBack(Triangle{a, b, c, color});
    }

    Result<void> AddSprite(const Vec3d& position, double halfSize, Color color,
                           float) noexcept override {
        return sprites.TryPushBack(Sprite{position, halfSize, color});
    }

    Color SelectionColor() const noexcept override {
        return Selection;
    }

    Array<Line> lines;
    Array<Point> points;
    Array<Triangle> triangles;
    Array<Sprite> sprites;
};

} // namespace rocks::test::terrain_spline
