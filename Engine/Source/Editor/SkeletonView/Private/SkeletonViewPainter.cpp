#include <SkeletonView/SkeletonViewPainter.h>

#include <Core/Math/Vector2.h>
#include <EditorFramework/Rendering/SceneViewElements.h>
#include <EditorViewport/EditorViewportProjection.h>
#include <SkeletonView/SkeletonDraw.h>
#include <SkeletonView/SkeletonModel.h>
#include <SkeletonView/SkeletonPose.h>
#include <SkeletonView/SkeletonSelection.h>
#include <SkeletonView/SkeletonViewLayer.h>
#include <SkeletonView/SkeletonViewSettings.h>

namespace rocks::editor {

namespace skeleton_view_painter_file {

namespace {

using Skipped = Result<uint32>;

// 고른 본과 소켓에 카메라를 맞출 때의 여유다(cm — UE FocusViewportOnSelection의 반지름).
constexpr double FocusMargin = 30.0;

// place가 화면에 있으면 이름을 더한다.
Result<void> AddName(const EditorViewportProjection& projection, const Vec3d& place, Name name,
                     const Optional<uint32>& number, Array<ViewportNameLabel>& out) noexcept {
    const Optional<Vec2d> pixel = projection.WorldToPixel(place);
    return pixel.HasValue()
               ? out.TryPushBack({.name = name, .number = number, .pixel = pixel.Value()})
               : Result<void>::Success();
}

} // namespace

} // namespace skeleton_view_painter_file

using namespace skeleton_view_painter_file;

Optional<Vec3d> SkeletonItemPlace(const SkeletonViewFrame& frame,
                                  const SkeletonItemRef& ref) noexcept {
    if (!ref.IsSocket()) {
        const uint32 joint = frame.pose.Find(ref);
        return joint != NoSkeletonJoint && frame.pose.Joints()[joint].evaluated
                   ? Optional<Vec3d>(frame.pose.Transforms()[joint].translation)
                   : Optional<Vec3d>();
    }

    const uint32 item = frame.model.Find(ref);
    if (item == NoSkeletonItem) {
        return {};
    }

    const Optional<Transform> place =
        SkeletonSocketPose(frame.model, frame.pose, item, frame.filter);
    return place.HasValue() ? Optional<Vec3d>(place.Value().translation) : Optional<Vec3d>();
}

Optional<Box<double>> SelectedSkeletonBounds(const SkeletonViewFrame& frame) noexcept {
    const Vec3d margin(FocusMargin, FocusMargin, FocusMargin);
    Optional<Box<double>> bounds;
    for (const SkeletonItemRef& ref : frame.selection.Items()) {
        const Optional<Vec3d> place = SkeletonItemPlace(frame, ref);
        if (place.HasValue()) {
            const Box<double> part{place.Value() - margin, place.Value() + margin};
            bounds = bounds.HasValue() ? bounds.Value().Union(part) : part;
        }
    }

    return bounds;
}

void SkeletonViewPainter::Clear() noexcept {
    selected_.Clear();
    drawn_.Clear();
    names_.Clear();
    linesLeft_ = SkeletonViewMaxLines;
}

Result<uint32> SkeletonViewPainter::Draw(const SkeletonViewFrame& frame,
                                         SceneViewElements& out) noexcept {
    linesLeft_ = SkeletonViewMaxLines;
    Result<void> drawn = MarkSelectedJoints(frame.pose, frame.selection, selected_);
    if (drawn) {
        drawn = FindDrawnJoints(frame.pose, selected_.View(), frame.options.boneDrawMode,
                                frame.accents, drawn_);
    }

    uint32 skipped = 0;
    if (drawn && frame.areSocketsShown) {
        const usize needed = CountSkeletonSocketLines(frame.model);
        if (needed <= linesLeft_) {
            linesLeft_ -= needed;
            drawn = DrawSkeletonSockets(frame.model, frame.pose, frame.selection, frame.filter,
                                        frame.options.localAxesMode, out);
        } else {
            skipped |= SkeletonViewLayerBit(SkeletonViewLayer::Sockets);
        }
    }

    if (!drawn) {
        return Skipped::Failure(drawn.Error());
    }

    const usize needed = CountSkeletonJointLines(drawn_.View());
    if (needed > linesLeft_) {
        return Skipped::Success(skipped | SkeletonViewLayerBit(SkeletonViewLayer::Bones));
    }

    linesLeft_ -= needed;
    drawn = DrawSkeletonJoints(frame.pose, selected_.View(), drawn_.View(),
                               {.mode = frame.options.boneDrawMode,
                                .multiColor = frame.options.multiColorBones,
                                .size = frame.boneSize,
                                .accents = frame.accents},
                               out);
    return drawn ? Skipped::Success(skipped) : Skipped::Failure(drawn.Error());
}

Result<bool>
SkeletonViewPainter::AddNumberedNames(const SkeletonViewFrame& frame,
                                      const EditorViewportProjection& projection) noexcept {
    usize count = 0;
    for (const bool drawn : drawn_) {
        count += drawn ? 1 : 0;
    }

    if (count > SkeletonViewMaxNames) {
        return Result<bool>::Success(false);
    }

    const Span<const SkeletonJoint> joints = frame.pose.Joints();
    for (uint32 joint = 0; joint < joints.Size(); ++joint) {
        if (!drawn_[joint] || joints[joint].ref.name.IsNone()) {
            continue;
        }

        if (auto added = AddName(projection, frame.pose.Transforms()[joint].translation,
                                 joints[joint].ref.name, joint, names_);
            !added) {
            return Result<bool>::Failure(added.Error());
        }
    }

    return Result<bool>::Success(true);
}

Result<uint32>
SkeletonViewPainter::CollectNames(const SkeletonViewFrame& frame,
                                  const EditorViewportProjection& projection) noexcept {
    names_.Clear();
    uint32 skipped = 0;
    bool isNumbered = false;
    if (frame.areNamesShown) {
        const auto added = AddNumberedNames(frame, projection);
        if (!added) {
            names_.Clear();
            return Skipped::Failure(added.Error());
        }

        isNumbered = added.Value();
        skipped = isNumbered ? 0 : SkeletonViewLayerBit(SkeletonViewLayer::BoneNames);
    }

    const usize numberedCount = names_.Size();
    for (const SkeletonItemRef& ref : frame.selection.Items()) {
        const Optional<Vec3d> place = SkeletonItemPlace(frame, ref);
        const uint32 joint = frame.pose.Find(ref);
        // 위에서 번호와 함께 쓴 본이다.
        const bool isWritten = isNumbered && joint != NoSkeletonJoint && drawn_[joint];
        if (!place.HasValue() || isWritten) {
            continue;
        }

        if (names_.Size() >= SkeletonViewMaxNames) {
            // 일부만 쓰면 무엇이 빠졌는지 알 수 없으므로 고른 이름을 모두 뺀다.
            auto removed = names_.TryRemoveAt(numberedCount, names_.Size() - numberedCount);
            return removed ? Skipped::Success(skipped |
                                              SkeletonViewLayerBit(SkeletonViewLayer::BoneNames))
                           : Skipped::Failure(removed.Error());
        }

        if (auto added = AddName(projection, place.Value(), ref.name, {}, names_); !added) {
            names_.Clear();
            return Skipped::Failure(added.Error());
        }
    }

    return Skipped::Success(skipped);
}

} // namespace rocks::editor
