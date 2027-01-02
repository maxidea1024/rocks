#include <SkeletonView/SkeletonDraw.h>

#include <Core/Math/Color.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <EditorFramework/Rendering/SceneViewElements.h>
#include <RenderData/RenderSimpleElements.h>
#include <SkeletonView/SkeletonSelection.h>
#include <SkeletonView/SkeletonWire.h>

namespace rocks::editor {

namespace skeleton_draw_file {

namespace {

using render::RenderDepthGroup;
using render::RenderSimpleColor;

// UE UPersonaOptions의 기본 색이다(선형).
constexpr LinearColor DefaultColor{0.0f, 0.0f, 0.025f};
constexpr LinearColor SelectedColor{0.2f, 1.0f, 0.2f};
constexpr LinearColor AffectedColor{1.0f, 1.0f, 1.0f};
constexpr LinearColor ParentOfSelectedColor{0.85f, 0.45f, 0.12f};
constexpr LinearColor VirtualColor{0.4f, 0.4f, 1.0f};
constexpr LinearColor SelectedSocketColor{1.0f, 0.34f, 0.0f};
constexpr uint32 RootConnectionColor = RenderSimpleColor(255, 0, 0);
constexpr uint32 SkeletonSocketColor = RenderSimpleColor(255, 255, 255);
constexpr uint32 MeshSocketColor = RenderSimpleColor(255, 0, 0);
constexpr uint32 JointAxisColors[] = {
    RenderSimpleColor(255, 80, 80), RenderSimpleColor(80, 255, 80), RenderSimpleColor(80, 80, 255)};
constexpr uint32 SocketAxisColors[] = {RenderSimpleColor(255, 0, 0), RenderSimpleColor(0, 255, 0),
                                       RenderSimpleColor(0, 0, 255)};

// 소켓 마름모와 축의 크기다(cm — UE DrawSockets).
constexpr double SocketSize = 2.0;
constexpr double SocketAxisLength = 4.0;

constexpr usize AxisCount = 3;
// 관절 하나의 구와 축, 부모로 가는 뿔 둘(원점까지의 뿔과 고른 본의 뿔)이다.
constexpr usize MostJointLines = BoneSphereLines + AxisCount + BoneConeLines * 2;

uint32 SimpleColorOf(const LinearColor& color) noexcept {
    const Color encoded = color.ToSRGB();
    return RenderSimpleColor(encoded.r, encoded.g, encoded.b);
}

// 관절의 강조색이다(없으면 0).
uint32 AccentOf(Span<const uint32> accents, usize joint) noexcept {
    return joint < accents.Size() ? accents[joint] : 0;
}

// 번호마다 다른 색이다(UE FLinearColor::IntToDistinctColor, 채도 0.75, 회전 90).
uint32 DistinctColor(uint32 index) noexcept {
    constexpr double GoldenRatio = 1.618033988749895;
    constexpr double Rotation = 90.0;
    constexpr double FullHue = 360.0;
    const double hue = math::Fmod(static_cast<double>(index) * GoldenRatio * Rotation, FullHue);
    return SimpleColorOf(LinearColor(static_cast<float>(hue), 0.75f, 1.0f, 1.0f).HSVToLinearRGB());
}

// 관절의 선을 그 요소 id로 더한다.
class JointPen final {
public:
    JointPen(Allocator& allocator, double size, SceneViewElements& out) noexcept
        : lines_(allocator), size_(size), out_(out) {
    }

    Result<void> Sphere(const Transform& joint, uint32 color, uint32 element) noexcept {
        lines_.Clear();
        auto made = AppendBoneSphereWire(joint.translation, joint.rotation, size_, lines_);
        return made ? Flush(color, element) : Move(made);
    }

    Result<void> Cone(const Vec3d& from, const Vec3d& to, bool beforeSphere, uint32 color,
                      uint32 element) noexcept {
        lines_.Clear();
        auto made = AppendBoneConeWire(from, to, size_, beforeSphere, lines_);
        return made ? Flush(color, element) : Move(made);
    }

    Result<void> Axes(const Transform& at, double length, const uint32 (&colors)[AxisCount],
                      uint32 element) noexcept {
        const Vec3d axes[] = {Vec3d::UnitX(), Vec3d::UnitY(), Vec3d::UnitZ()};
        for (usize axis = 0; axis < AxisCount; ++axis) {
            const Vec3d end = at.translation + at.TransformDirection(axes[axis]) * length;
            if (auto added = Line(at.translation, end, colors[axis], element); !added) {
                return added;
            }
        }

        return Result<void>::Success();
    }

    Result<void> Diamond(const Transform& at, uint32 color, uint32 element) noexcept {
        lines_.Clear();
        auto made = AppendSocketWire(at, lines_, SocketSize);
        return made ? Flush(color, element) : Move(made);
    }

    Result<void> Line(const Vec3d& start, const Vec3d& end, uint32 color, uint32 element) noexcept {
        return out_.AddLine(RenderDepthGroup::Foreground,
                            {.start = start, .end = end, .color = color, .hitProxy = element});
    }

private:
    Result<void> Flush(uint32 color, uint32 element) noexcept {
        for (const MeshWireLine& line : lines_) {
            if (auto added = Line(line.start, line.end, color, element); !added) {
                return added;
            }
        }

        return Result<void>::Success();
    }

    Array<MeshWireLine> lines_;
    double size_ = 1.0;
    SceneViewElements& out_;
};

// 그 보기에서는 고른 본의 부모를 그리지 않는다.
bool HidesParents(BoneDrawMode mode) noexcept {
    return mode == BoneDrawMode::Selected || mode == BoneDrawMode::SelectedAndChildren;
}

Result<void> ResizeFalse(Array<bool>& out, usize count) noexcept {
    out.Clear();
    return out.TryResize(count);
}

// 선 a–b가 상자 [low, high]를 지나는지다.
bool CrossesBox(const Vec2d& a, const Vec2d& b, const Vec2d& low, const Vec2d& high) noexcept {
    double from = 0.0;
    double to = 1.0;
    const double starts[] = {a.x, a.y};
    const double steps[] = {b.x - a.x, b.y - a.y};
    const double lows[] = {low.x, low.y};
    const double highs[] = {high.x, high.y};
    for (usize axis = 0; axis < 2; ++axis) {
        if (steps[axis] == 0.0) {
            if (starts[axis] < lows[axis] || starts[axis] > highs[axis]) {
                return false;
            }

            continue;
        }

        const double enter = (lows[axis] - starts[axis]) / steps[axis];
        const double leave = (highs[axis] - starts[axis]) / steps[axis];
        from = math::Max(from, math::Min(enter, leave));
        to = math::Min(to, math::Max(enter, leave));
    }

    return from <= to;
}

// 소켓 item이 place에 있을 때 pose 공간의 자리다(SkeletonSocketPose의 규칙).
Optional<Transform> PoseSocketAt(const SkeletonModel& model, const SkeletonPose& pose, uint32 item,
                                 const SkeletonSocketPlace& place,
                                 SkeletonSocketFilter filter) noexcept {
    const SkeletonItem& socket = model.Items()[item];
    if (!socket.ref.IsSocket() || !PassesSocketFilter(socket, filter)) {
        return {};
    }

    const Transform local(place.rotation, place.location, place.scale);
    if (socket.parent == NoSkeletonItem) {
        return Transform3d::MultiplyDiscardShear(local.ToTransform3d(),
                                                 pose.Origin().ToTransform3d())
            .ToTransform();
    }

    // 지금 LOD가 자세를 구하지 않는 본은 본도 그리지 않는다.
    const uint32 joint = pose.Find(model.Items()[socket.parent].ref);
    if (joint == NoSkeletonJoint || !pose.Joints()[joint].evaluated) {
        return {};
    }

    return Transform3d::MultiplyDiscardShear(local.ToTransform3d(),
                                             pose.Transforms()[joint].ToTransform3d())
        .ToTransform();
}

// 자리를 구한 소켓의 부모 관절의 자리다. 부모가 없으면 메시의 원점이다.
Vec3d ParentPlace(const SkeletonModel& model, const SkeletonPose& pose,
                  const SkeletonItem& socket) noexcept {
    return socket.parent == NoSkeletonItem
               ? pose.Origin().translation
               : pose.Transforms()[pose.Find(model.Items()[socket.parent].ref)].translation;
}

// 고르지 않은 소켓의 색이다.
uint32 ColorOfSocket(const SkeletonItem& socket) noexcept {
    return socket.ref.kind == SkeletonItemKind::MeshSocket ? MeshSocketColor : SkeletonSocketColor;
}

} // namespace

} // namespace skeleton_draw_file

using namespace skeleton_draw_file;

Result<void> MarkSelectedJoints(const SkeletonPose& pose, const SkeletonSelection& selection,
                                Array<bool>& out) noexcept {
    if (auto sized = ResizeFalse(out, pose.Joints().Size()); !sized) {
        return sized;
    }

    for (const SkeletonItemRef& ref : selection.Items()) {
        if (const uint32 joint = pose.Find(ref); joint != NoSkeletonJoint) {
            out[joint] = true;
        }
    }

    return Result<void>::Success();
}

uint32 SkeletonAccentColor(const LinearColor& color) noexcept {
    return SimpleColorOf(color);
}

Result<void> FindDrawnJoints(const SkeletonPose& pose, Span<const bool> selected, BoneDrawMode mode,
                             Span<const uint32> accents, Array<bool>& out) noexcept {
    const Span<const SkeletonJoint> joints = pose.Joints();
    if (auto sized = ResizeFalse(out, joints.Size()); !sized) {
        return sized;
    }

    const bool children = mode == BoneDrawMode::SelectedAndChildren ||
                          mode == BoneDrawMode::SelectedAndParentsAndChildren;
    const bool parents = mode == BoneDrawMode::SelectedAndParents ||
                         mode == BoneDrawMode::SelectedAndParentsAndChildren;
    // 부모가 먼저라 한 번 훑으면 모든 자손에 닿는다.
    for (usize joint = 0; joint < joints.Size(); ++joint) {
        const int32 parent = joints[joint].parent;
        out[joint] = mode == BoneDrawMode::All || (mode != BoneDrawMode::None && selected[joint]) ||
                     (children && parent >= 0 && out[static_cast<usize>(parent)]);
    }

    for (usize joint = 0; parents && joint < joints.Size(); ++joint) {
        if (!selected[joint]) {
            continue;
        }

        for (int32 parent = joints[joint].parent; parent >= 0;
             parent = joints[static_cast<usize>(parent)].parent) {
            out[static_cast<usize>(parent)] = true;
        }
    }

    for (usize joint = 0; joint < joints.Size(); ++joint) {
        const bool isAccented = mode != BoneDrawMode::None && AccentOf(accents, joint) != 0;
        out[joint] = (out[joint] || isAccented) && joints[joint].evaluated;
    }

    return Result<void>::Success();
}

usize CountSkeletonJointLines(Span<const bool> drawn) noexcept {
    usize count = 0;
    for (const bool draws : drawn) {
        count += draws ? 1 : 0;
    }

    // 자식으로 가는 뿔은 그리지 않는 자식의 것도 있다. 관절마다 부모는 하나다.
    return count * MostJointLines + drawn.Size() * BoneConeLines * (count > 0 ? 1 : 0);
}

Result<void> DrawSkeletonJoints(const SkeletonPose& pose, Span<const bool> selected,
                                Span<const bool> drawn, const SkeletonJointDrawOptions& options,
                                SceneViewElements& out) noexcept {
    const Span<const SkeletonJoint> joints = pose.Joints();
    const Span<const Transform> places = pose.Transforms();
    Allocator& allocator = pose.GetAllocator();
    // 고른 본의 자손과, 관절마다의 색이다.
    Array<bool> affected(allocator);
    Array<uint32> colors(allocator);
    Result<void> ready = ResizeFalse(affected, joints.Size());
    if (ready) {
        ready = colors.TryResize(joints.Size());
    }

    if (!ready) {
        return ready;
    }

    const uint32 defaultColor = SimpleColorOf(DefaultColor);
    const uint32 virtualColor = SimpleColorOf(VirtualColor);
    const uint32 affectedColor = SimpleColorOf(AffectedColor);
    const uint32 selectedColor = SimpleColorOf(SelectedColor);
    const uint32 parentColor = SimpleColorOf(ParentOfSelectedColor);
    JointPen pen(allocator, options.size, out);
    for (uint32 joint = 0; joint < joints.Size(); ++joint) {
        const int32 parent = joints[joint].parent;
        const auto above = static_cast<usize>(parent);
        affected[joint] = parent >= 0 && (selected[above] || affected[above]);
        if (selected[joint]) {
            colors[joint] = selectedColor;
        } else if (const uint32 accent = AccentOf(options.accents, joint); accent != 0) {
            colors[joint] = accent;
        } else if (affected[joint]) {
            colors[joint] = affectedColor;
        } else if (joints[joint].ref.kind == SkeletonItemKind::VirtualBone) {
            colors[joint] = virtualColor;
        } else {
            colors[joint] = options.multiColor ? DistinctColor(joint) : defaultColor;
        }

        const Transform& place = places[joint];
        Result<void> added = Result<void>::Success();
        // 부모가 그리는 뿔이다.
        if (parent >= 0 && drawn[above] && joints[joint].evaluated) {
            const bool leadsToSelected = selected[joint] && !selected[above];
            added = pen.Cone(places[above].translation, place.translation, true,
                             leadsToSelected ? parentColor : colors[above],
                             SkeletonJointElement(static_cast<uint32>(above)));
        }

        if (!added || !drawn[joint]) {
            if (!added) {
                return added;
            }

            continue;
        }

        const uint32 element = SkeletonJointElement(joint);
        added = pen.Sphere(place, colors[joint], element);
        if (added && (selected[joint] || affected[joint])) {
            added = pen.Axes(place, options.size, JointAxisColors, element);
        }

        if (added && parent < 0) {
            added = pen.Cone(place.translation, pose.Origin().translation, false,
                             RootConnectionColor, element);
        }

        if (added && parent >= 0 && selected[joint] && HidesParents(options.mode)) {
            added =
                pen.Cone(places[above].translation, place.translation, false, parentColor, element);
        }

        if (!added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Optional<Transform> SkeletonSocketPose(const SkeletonModel& model, const SkeletonPose& pose,
                                       uint32 item, SkeletonSocketFilter filter) noexcept {
    return PoseSocketAt(model, pose, item, model.Items()[item].place, filter);
}

usize CountSkeletonSocketLines(const SkeletonModel& model) noexcept {
    usize count = 0;
    for (const SkeletonItem& item : model.Items()) {
        count += item.ref.IsSocket() ? 1 : 0;
    }

    // 부모까지의 선, 마름모, 축이다. 하나는 DrawSkeletonSocketAt의 것이다.
    return (count + 1) * (1 + MeshWireSocketLines + AxisCount);
}

Result<void> DrawSkeletonSockets(const SkeletonModel& model, const SkeletonPose& pose,
                                 const SkeletonSelection& selection, SkeletonSocketFilter filter,
                                 LocalAxesMode axes, SceneViewElements& out) noexcept {
    const Span<const SkeletonItem> items = model.Items();
    JointPen pen(pose.GetAllocator(), SocketSize, out);
    for (uint32 item = 0; item < items.Size(); ++item) {
        const Optional<Transform> place = SkeletonSocketPose(model, pose, item, filter);
        if (!place.HasValue()) {
            continue;
        }

        const SkeletonItem& socket = items[item];
        const bool selected = selection.IsSelected(socket.ref);
        const uint32 color = selected ? SimpleColorOf(SelectedSocketColor) : ColorOfSocket(socket);
        Result<void> added =
            pen.Line(ParentPlace(model, pose, socket), place.Value().translation, color, 0);
        if (added && (axes == LocalAxesMode::All || selected)) {
            added = pen.Diamond(place.Value(), color, FirstSkeletonSocketElement + item);
            if (added) {
                added = pen.Axes(place.Value(), SocketAxisLength, SocketAxisColors, 0);
            }
        }

        if (!added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> DrawSkeletonSocketAt(const SkeletonModel& model, const SkeletonPose& pose, uint32 item,
                                  const SkeletonSocketPlace& place, SkeletonSocketFilter filter,
                                  SceneViewElements& out) noexcept {
    const Optional<Transform> at = PoseSocketAt(model, pose, item, place, filter);
    if (!at.HasValue()) {
        return Result<void>::Success();
    }

    const SkeletonItem& socket = model.Items()[item];
    const uint32 color = ColorOfSocket(socket);
    JointPen pen(pose.GetAllocator(), SocketSize, out);
    Result<void> added =
        pen.Line(ParentPlace(model, pose, socket), at.Value().translation, color, 0);
    if (added) {
        added = pen.Diamond(at.Value(), color, 0);
    }

    return added ? pen.Axes(at.Value(), SocketAxisLength, SocketAxisColors, 0) : Move(added);
}

Result<void> FindJointsInBox(const SkeletonPose& pose, Span<const Optional<Vec2d>> pixels,
                             IntVec2 start, IntVec2 end, Array<bool>& out) noexcept {
    const Span<const SkeletonJoint> joints = pose.Joints();
    if (auto sized = ResizeFalse(out, joints.Size()); !sized) {
        return sized;
    }

    // 끝 픽셀까지 든다.
    const Vec2d low(static_cast<double>(math::Min(start.x, end.x)),
                    static_cast<double>(math::Min(start.y, end.y)));
    const Vec2d high(static_cast<double>(math::Max(start.x, end.x)) + 1.0,
                     static_cast<double>(math::Max(start.y, end.y)) + 1.0);
    for (usize joint = 0; joint < joints.Size(); ++joint) {
        if (!joints[joint].evaluated || !pixels[joint].HasValue()) {
            continue;
        }

        const Vec2d at = pixels[joint].Value();
        out[joint] = out[joint] || CrossesBox(at, at, low, high);
        const int32 parent = joints[joint].parent;
        const auto above = static_cast<usize>(parent);
        if (parent >= 0 && joints[above].evaluated && pixels[above].HasValue() &&
            CrossesBox(pixels[above].Value(), at, low, high)) {
            out[above] = true;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::editor
