#include "SkinWeightSelector.h"
#include "SkinWeightView.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/VectorUtility.h>
#include <Core/Move.h>
#include <DynamicMesh/DynamicMesh.h>
#include <MeshOperations/MeshGroupEdges.h>
#include <MeshOperations/MeshPickRay.h>
#include <MeshOperations/MeshPickVolume.h>

// 고르기다. 그리기는 SkinWeightSelectorDraw.cpp에 있다.
namespace rocks::editor {

namespace skin_weight_selector_file {

// 화각이 90도일 때 집는 각(도)이다. 직교에서는 폭을 이 수로 나눈 만큼이다.
constexpr double PickDegrees = 1.0;
constexpr double PickFov = 90.0;
// 눈에서 이만큼(cm) 앞부터 네모에 걸친다.
constexpr double MarqueeNear = 0.01;

MeshPickRay PickRayAt(const SkinWeightView& view, const Vec2d& pixel) noexcept {
    const Ray<double> ray = view.projection.PixelToRay(pixel);
    MeshPickRay made{.origin = ray.origin, .direction = ray.direction};
    if (view.projection.IsPerspective()) {
        made.slope = math::Tan(math::DegreesToRadians(PickDegrees * view.fovDegrees / PickFov));
    } else {
        made.reach = view.projection.WorldPerPixel(ray.origin) *
                     static_cast<double>(view.projection.PixelSize().x) / PickFov;
    }

    return made;
}

MeshPickVolume VolumeOf(const SkinWeightView& view, const Vec2d& from, const Vec2d& to) noexcept {
    // 폭이 없는 네모도 픽셀 하나는 된다.
    const Vec2d low(math::Min(from.x, to.x), math::Min(from.y, to.y));
    const Vec2d high(math::Max(math::Max(from.x, to.x), low.x + 1.0),
                     math::Max(math::Max(from.y, to.y), low.y + 1.0));
    const Vec2d corners[] = {low, Vec2d(high.x, low.y), high, Vec2d(low.x, high.y)};
    const Ray<double> middle = view.projection.PixelToRay((low + high) * 0.5);
    const Vec3d inside = middle.origin + middle.direction;
    MeshPickVolume volume;
    for (int side = 0; side < 4; ++side) {
        // 이웃한 두 모서리의 광선을 지나는 면이다.
        const Ray<double> first = view.projection.PixelToRay(corners[side]);
        const Ray<double> second = view.projection.PixelToRay(corners[(side + 1) % 4]);
        const Vec3d across = second.origin + second.direction - first.origin;
        const Vec3d normal = Cross(first.direction, across);
        const double length = normal.Length();
        const Vec3d unit = length > 0.0 ? normal / length : Vec3d{};
        const bool isInward = Dot(unit, inside - first.origin) >= 0.0;
        volume.sides[side].normal = isInward ? unit : -unit;
        volume.sides[side].offset = Dot(volume.sides[side].normal, first.origin);
    }

    const Vec3d& forward = view.projection.Axes().forward;
    volume.sides[4] = {.normal = forward, .offset = Dot(forward, middle.origin) + MarqueeNear};
    return volume;
}

} // namespace skin_weight_selector_file

using namespace skin_weight_selector_file;

SkinWeightSelector::SkinWeightSelector(Allocator& allocator) noexcept
    : picker_(allocator), selection_(allocator), next_(allocator), marqueeStart_(allocator),
      vertices_(allocator), nextVertices_(allocator), hits_(allocator), loop_(allocator),
      hovered_(allocator), groupEdges_(allocator), clicked_(InvalidMeshId),
      clickedBefore_(InvalidMeshId) {
}

Result<void> SkinWeightSelector::Start(const DynamicMesh& mesh) noexcept {
    mesh_ = &mesh;
    return CollectGroupEdges(mesh, groupEdges_);
}

Result<void> SkinWeightSelector::Set(const MeshElementSelection& selection) noexcept {
    if (auto copied = next_.CopyFrom(selection); !copied) {
        return copied;
    }

    return TakeNext();
}

Result<void> SkinWeightSelector::TakeNext() noexcept {
    if (auto collected = next_.CollectVertices(*mesh_, nextVertices_); !collected) {
        return collected;
    }

    if (auto copied = selection_.CopyFrom(next_); !copied) {
        return copied;
    }

    Array<uint32> last = Move(vertices_);
    vertices_ = Move(nextVertices_);
    nextVertices_ = Move(last);
    return Result<void>::Success();
}

MeshElementKind SkinWeightSelector::KindFor(MeshElementKind element,
                                            MeshSelectionAction action) const noexcept {
    const MeshElementSelection& start = marquee_ ? marqueeStart_ : selection_;
    return action == MeshSelectionAction::Replace || start.IsEmpty() ? element : start.Kind();
}

Result<void> SkinWeightSelector::Click(const SkinWeightView& view, const Vec2d& pixel,
                                       MeshElementKind element, MeshSelectionAction action,
                                       bool addsLoop) noexcept {
    const MeshElementKind kind = KindFor(element, action);
    auto done = picker_.Pick(*mesh_, view.surface, kind, PickRayAt(view, pixel), hits_);
    if (!done) {
        return done;
    }

    if (kind == MeshElementKind::Vertex && !hits_.IsEmpty()) {
        const uint32 hit = hits_[0];
        const uint32 before = NoteClicked(hit);
        if (addsLoop && selection_.Contains(kind, before)) {
            done = AddLoop(before, hit);
        }
    }

    if (done) {
        done = next_.CopyFrom(selection_);
    }

    if (done) {
        done = next_.Combine(action, kind, hits_.View());
    }

    if (!done) {
        return done;
    }

    return TakeNext();
}

uint32 SkinWeightSelector::NoteClicked(uint32 vertex) noexcept {
    // 두 번 누르기의 첫 누름이 이미 이 정점을 기억했다.
    if (vertex != clicked_) {
        clickedBefore_ = clicked_;
        clicked_ = vertex;
    }

    return clickedBefore_;
}

Result<void> SkinWeightSelector::AddLoop(uint32 from, uint32 to) noexcept {
    const uint32 edge = mesh_->FindEdge(from, to);
    if (edge == InvalidMeshId) {
        return Result<void>::Success();
    }

    if (auto found = CollectGroupEdgeLoop(*mesh_, edge, loop_); !found) {
        return found;
    }

    for (const uint32 each : loop_) {
        const MeshIndexPair ends = mesh_->EdgeVertices(each);
        for (int end = 0; end < 2; ++end) {
            if (auto added = hits_.TryPushBack(ends[end]); !added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

// --- 네모

Result<void> SkinWeightSelector::BeginMarquee(const Vec2d& pixel) noexcept {
    if (auto copied = marqueeStart_.CopyFrom(selection_); !copied) {
        return copied;
    }

    marquee_ = Marquee{.from = pixel, .to = pixel};
    hovered_.Clear();
    return Result<void>::Success();
}

Result<void> SkinWeightSelector::DragMarquee(const SkinWeightView& view, const Vec2d& pixel,
                                             MeshElementKind element,
                                             MeshSelectionAction action) noexcept {
    if (!marquee_) {
        return Result<void>::Success();
    }

    marquee_->to = pixel;
    const MeshElementKind kind = KindFor(element, action);
    auto done = picker_.PickInside(*mesh_, view.surface, kind,
                                   VolumeOf(view, marquee_->from, marquee_->to), hits_);
    if (done) {
        done = next_.CopyFrom(marqueeStart_);
    }

    if (done) {
        done = next_.Combine(action, kind, hits_.View());
    }

    if (!done) {
        return done;
    }

    return TakeNext();
}

void SkinWeightSelector::EndMarquee() noexcept {
    marquee_ = {};
}

// --- 올리기

Result<void> SkinWeightSelector::Hover(const SkinWeightView& view, const Vec2d& pixel,
                                       MeshElementKind element,
                                       MeshSelectionAction action) noexcept {
    hovered_.Clear();
    hoveredKind_ = KindFor(element, action);
    auto done = picker_.Pick(*mesh_, view.surface, hoveredKind_, PickRayAt(view, pixel), hits_);
    for (usize index = 0; done && index < hits_.Size(); ++index) {
        if (!selection_.Contains(hoveredKind_, hits_[index])) {
            done = hovered_.TryPushBack(hits_[index]);
        }
    }

    return done;
}

} // namespace rocks::editor
