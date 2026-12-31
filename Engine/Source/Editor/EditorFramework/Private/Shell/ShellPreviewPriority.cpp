#include "ShellPreviewPriority.h"

#include <Core/Algorithms.h>
#include <Core/Math/Intersection.h>
#include <Core/Math/MathUtility.h>
#include <RenderData/ViewDesc.h>
#include <RenderData/ViewFrustum.h>

namespace rocks::editor {

namespace ShellPreviewPriority_cpp {

namespace {

constexpr double NotVisible = -1.0;
// 카메라가 물체 안에 있으면 거리가 0에 가까워진다(cm).
constexpr double MinimumDistance = 1.0;

} // namespace

} // namespace ShellPreviewPriority_cpp

bool ShellPreviewPriority::Eye::operator==(const Eye& other) const noexcept {
    if (frustum.planeCount != other.frustum.planeCount || location != other.location ||
        isPerspective != other.isPerspective) {
        return false;
    }

    for (uint32 index = 0; index < frustum.planeCount; ++index) {
        const Plane<double>& plane = frustum.planes[index];
        const Plane<double>& otherPlane = other.frustum.planes[index];
        if (plane.normal != otherPlane.normal || plane.distance != otherPlane.distance) {
            return false;
        }
    }

    return true;
}

ShellPreviewPriority::ShellPreviewPriority(Allocator& allocator) noexcept
    : candidates_(allocator), keys_(allocator) {
}

void ShellPreviewPriority::Reset() noexcept {
    candidates_.Clear();
    keys_.Clear();
    next_ = 0;
    hasScanned_ = false;
    hasReported_ = false;
}

bool ShellPreviewPriority::Update(Span<const LightBakePreviewObject> objects,
                                  const render::ViewDesc& camera) noexcept {
    if (objects.IsEmpty() || !candidates_.TryReserve(MaximumObjects + ObjectsPerUpdate) ||
        !keys_.TryReserve(MaximumObjects)) {
        return false;
    }

    if (next_ == 0) {
        auto frustum = render::TryMakeViewFrustum(camera);
        if (!frustum) {
            return false;
        }

        const Eye eye{frustum.Value(), camera.cameraLocation,
                      camera.projection == render::ViewProjection::Perspective};
        if (hasScanned_ && eye == eye_) {
            return false;
        }

        eye_ = eye;
        hasScanned_ = false;
        candidates_.Clear();
    }

    const usize end = math::Min(objects.Size(), next_ + ObjectsPerUpdate);
    for (; next_ < end; ++next_) {
        const double size = SizeOnScreen(objects[next_].bounds);
        if (size >= 0.0) {
            // 자리는 위에서 잡았다.
            (void)candidates_.TryPushBack(Candidate{size, static_cast<uint32>(next_)});
        }
    }

    KeepLargest();
    if (next_ < objects.Size()) {
        return false;
    }

    next_ = 0;
    hasScanned_ = true;
    return TakeKeys(objects);
}

double ShellPreviewPriority::SizeOnScreen(const Box<double>& bounds) const noexcept {
    using namespace ShellPreviewPriority_cpp;
    const Box<double> relative(bounds.min - eye_.location, bounds.max - eye_.location);
    if (Overlap(eye_.frustum, relative) == QueryResult::Miss) {
        return NotVisible;
    }

    const double radius = 0.5 * (relative.max - relative.min).Length();
    if (!eye_.isPerspective) {
        return radius;
    }

    const double distance = (0.5 * (relative.min + relative.max)).Length();
    return radius / math::Max(distance, MinimumDistance);
}

void ShellPreviewPriority::KeepLargest() noexcept {
    algo::Sort(candidates_.View(), [](const Candidate& left, const Candidate& right) noexcept {
        return left.size != right.size ? left.size > right.size : left.index < right.index;
    });
    if (candidates_.Size() > MaximumObjects) {
        // 줄이는 것은 실패하지 않는다.
        (void)candidates_.TryResize(MaximumObjects);
    }
}

bool ShellPreviewPriority::TakeKeys(Span<const LightBakePreviewObject> objects) noexcept {
    bool isChanged = !hasReported_ || keys_.Size() != candidates_.Size();
    for (usize index = 0; index < candidates_.Size() && !isChanged; ++index) {
        isChanged = !(keys_[index] == objects[candidates_[index].index].key);
    }

    if (!isChanged) {
        return false;
    }

    hasReported_ = true;
    keys_.Clear();
    for (const Candidate& candidate : candidates_) {
        (void)keys_.TryPushBack(objects[candidate.index].key);
    }

    return true;
}

} // namespace rocks::editor
