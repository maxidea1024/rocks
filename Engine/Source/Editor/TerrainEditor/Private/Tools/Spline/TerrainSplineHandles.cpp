// 지형 spline의 접선 손잡이와 앞쪽 표시(Docs/Design/Terrain 8.12.5절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainSplineHandles.h"

#include <Core/Math/Matrix4.h>
#include <Core/Math/Rotator.h>
#include <EditorFramework/Rendering/SceneViewElements.h>
#include <EditorViewport/EditorViewportProjection.h>
#include <RenderData/RenderSimpleElements.h>
#include <Terrain/Splines/TerrainSplineGeometry.h>
#include <Terrain/Splines/TerrainSplinePlace.h>
#include <Terrain/TerrainAllocator.h>
#include <TerrainTools/Spline/TerrainSplineEdit.h>
#include <TerrainTools/Spline/TerrainSplineIndices.h>

namespace rocks {

namespace {

constexpr uint32 SplineHandleColor = render::RenderSimpleColor(255, 255, 255);
constexpr uint32 SplineHandleGrabbedColor = render::RenderSimpleColor(255, 255, 0);
constexpr float SplineHandlePixels = 10.0f;

// 앞쪽 선의 한쪽 길이(cm)와 점선의 토막 수다(그린 것과 빈 것의 합). 양 끝이 그린 토막이다.
constexpr double SplineForwardLength = 20.0;
constexpr int32 SplineForwardDashes = 5;

} // namespace

Result<void> TerrainSplineHandle::Collect(const TerrainSplineEdit& edit,
                                          const TerrainSplineIndices& chosen,
                                          Array<TerrainSplineHandle>& out) noexcept {
    out.Clear();
    const TerrainSplineNetwork& network = edit.Network();
    Array<bool> isPointChosen(TerrainAllocator());
    Array<bool> isSegmentChosen(TerrainAllocator());
    if (auto sized = isPointChosen.TryResize(network.points.Size()); !sized) {
        return sized;
    }

    if (auto sized = isSegmentChosen.TryResize(network.segments.Size()); !sized) {
        return sized;
    }

    for (bool& isChosen : isPointChosen) {
        isChosen = false;
    }

    for (bool& isChosen : isSegmentChosen) {
        isChosen = false;
    }

    for (const uint32 point : chosen.points) {
        isPointChosen[point] = true;
    }

    for (const uint32 segment : chosen.segments) {
        isSegmentChosen[segment] = true;
    }

    for (uint32 segment = 0; segment < network.segments.Size(); ++segment) {
        const TerrainSplineSegmentValues& values = network.segments[segment];
        for (int32 end = 0; end < 2; ++end) {
            const uint32 point = end == 0 ? values.startPoint : values.endPoint;
            if (!edit.HasPoint(point) || !(isSegmentChosen[segment] || isPointChosen[point])) {
                continue;
            }

            const TerrainSplinePointValues& at = network.points[point];
            const float length = end == 0 ? values.startTangentLength : values.endTangentLength;
            const TerrainSplinePlace place =
                TerrainSplineConnectionPlace(at, end == 0 ? values.startSocket : values.endSocket);
            const TerrainSplineHandle handle{
                .segment = segment,
                .isEnd = end == 1,
                .point = edit.ComponentToWorld().TransformPoint(place.location),
                .position = edit.ComponentToWorld().TransformPoint(
                    place.location +
                    place.rotation.Vector() * (static_cast<double>(length) * 0.5))};
            if (!handle.point.IsFinite() || !handle.position.IsFinite()) {
                continue;
            }

            if (auto added = out.TryPushBack(handle); !added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

const TerrainSplineHandle*
TerrainSplineHandle::Find(Span<const TerrainSplineHandle> handles,
                          const editor::EditorViewportProjection& projection,
                          const Vec2d& pixel) noexcept {
    const TerrainSplineHandle* found = nullptr;
    double nearest = GrabPixels;
    for (const TerrainSplineHandle& handle : handles) {
        const Optional<Vec2d> at = projection.WorldToPixel(handle.position);
        const double distance = at ? (*at - pixel).Length() : 0.0;
        if (at && (distance < nearest || (found == nullptr && distance <= nearest))) {
            found = &handle;
            nearest = distance;
        }
    }

    return found;
}

Result<void> TerrainSplineHandle::Append(Span<const TerrainSplineHandle> handles,
                                         const TerrainSplineHandle* grabbed,
                                         editor::SceneViewElements& elements) noexcept {
    constexpr auto Group = render::RenderDepthGroup::Foreground;
    for (const TerrainSplineHandle& handle : handles) {
        const uint32 color = grabbed != nullptr && handle.IsSame(*grabbed)
                                 ? SplineHandleGrabbedColor
                                 : SplineHandleColor;
        if (auto added = elements.AddLine(Group, {handle.point, handle.position, color}); !added) {
            return added;
        }

        if (auto added = elements.AddPoint(Group, {handle.position, color, SplineHandlePixels});
            !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> TerrainSplineHandle::AppendForwards(const TerrainSplineEdit& edit,
                                                 Span<const uint32> points,
                                                 editor::SceneViewElements& elements) noexcept {
    for (const uint32 point : points) {
        const TerrainSplinePointValues& at = edit.Network().points[point];
        if (!at.IsUsable()) {
            continue;
        }

        const Vec3d forward = at.rotation.Vector() * SplineForwardLength;
        const Vec3d from = edit.ComponentToWorld().TransformPoint(at.location - forward);
        const Vec3d line = edit.ComponentToWorld().TransformPoint(at.location + forward) - from;
        for (int32 dash = 0; dash < SplineForwardDashes; dash += 2) {
            const Vec3d start = from + line * (static_cast<double>(dash) / SplineForwardDashes);
            const Vec3d end = from + line * (static_cast<double>(dash + 1) / SplineForwardDashes);
            if (auto added = elements.AddLine(render::RenderDepthGroup::Foreground,
                                              {start, end, SplineHandleColor});
                !added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
