#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "SkeletonModelTestSupport.h"
#include "SkeletonPoseTestSupport.h"

#include <Core/Math/Color.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <EditorFramework/Rendering/SceneViewElements.h>
#include <RenderData/RenderSimpleElements.h>
#include <SkeletonView/SkeletonDraw.h>
#include <SkeletonView/SkeletonSelection.h>
#include <SkeletonView/SkeletonWire.h>
#include <TestSupport/Test.h>

// 스켈레톤 viewport의 순수한 그리기 규칙 시험이다(Docs/Design/MeshEditor 17.5절 3–8): 그리는 본,
// 색과 고르기 id, 뿔의 자리, 소켓, 사각형.
namespace skeleton_draw_tests_file {

using namespace rocks;
using editor::BoneDrawMode;
using editor::LocalAxesMode;
using editor::MeshWireLine;
using editor::SkeletonItemKind;
using editor::SkeletonItemRef;
using editor::SkeletonSocketFilter;
using skeleton_model_test::BoneSpec;
using skeleton_model_test::ModelRig;
using skeleton_pose_test::FillPose;
using skeleton_pose_test::JointSpec;

namespace {

constexpr uint32 Root = 0;
constexpr uint32 Spine = 1;
constexpr uint32 Hand = 2;
constexpr uint32 Tail = 3;
constexpr uint32 VirtualHand = 4;
constexpr usize JointCount = 5;

uint32 Encoded(float r, float g, float b) noexcept {
    const Color color = LinearColor(r, g, b).ToSRGB();
    return render::RenderSimpleColor(color.r, color.g, color.b);
}

bool Near(const Vec3d& a, const Vec3d& b) noexcept {
    return (a - b).Length() < 1.0e-4;
}

// 관절 다섯의 자세와 고르기다: root(원점) → spine(위 10) → hand(위 20), tail(자세를 구하지 않음),
// spine의 가상 본.
struct DrawBench {
    DrawBench() noexcept
        : rig(allocator), pose(allocator), selection(allocator), selected(allocator),
          drawn(allocator), elements(allocator) {
        const JointSpec joints[] = {
            {.name = rig.Of("root")},
            {.name = rig.Of("spine"), .parent = 0, .place = {0.0f, 0.0f, 10.0f}},
            {.name = rig.Of("hand"), .parent = 1, .place = {0.0f, 0.0f, 20.0f}},
            {.name = rig.Of("tail"), .parent = 0, .place = {5.0f, 0.0f, 0.0f}, .evaluated = false},
            {.name = rig.Of("VB hand"),
             .parent = 1,
             .place = {0.0f, 8.0f, 10.0f},
             .isVirtual = true}};
        ready = rig.ready && FillPose(joints, {.generation = 1}, pose);
    }

    bool Pick(Span<const uint32> joints) noexcept {
        selection.Clear();
        for (const uint32 joint : joints) {
            if (!selection.Toggle(pose.Joints()[joint].ref)) {
                return false;
            }
        }

        return true;
    }

    // 고른 관절로 mode의 그리는 관절을 비트로 준다.
    uint32 Drawn(BoneDrawMode mode) noexcept {
        if (!MarkSelectedJoints(pose, selection, selected) ||
            !FindDrawnJoints(pose, selected.View(), mode, accents, drawn)) {
            return ~0u;
        }

        uint32 bits = 0;
        for (uint32 joint = 0; joint < drawn.Size(); ++joint) {
            bits |= drawn[joint] ? 1u << joint : 0u;
        }

        return bits;
    }

    bool Draw(BoneDrawMode mode, bool multiColor = false) noexcept {
        elements.Clear();
        return Drawn(mode) != ~0u &&
               DrawSkeletonJoints(
                   pose, selected.View(), drawn.View(),
                   {.mode = mode, .multiColor = multiColor, .size = 1.0, .accents = accents},
                   elements)
                   .IsOk();
    }

    Span<const render::RenderSimpleLine> Lines() const noexcept {
        return elements.Lines(render::RenderDepthGroup::Foreground);
    }

    // element의 color 선의 수다.
    usize Count(uint32 element, uint32 color) const noexcept {
        usize count = 0;
        for (const render::RenderSimpleLine& line : Lines()) {
            count += line.hitProxy == element && line.color == color ? 1 : 0;
        }

        return count;
    }

    SystemAllocator allocator;
    ModelRig rig;
    editor::SkeletonPose pose;
    editor::SkeletonSelection selection;
    Array<bool> selected;
    Array<bool> drawn;
    Span<const uint32> accents{};
    editor::SceneViewElements elements;
    bool ready = false;
};

constexpr uint32 Bit(uint32 joint) noexcept {
    return 1u << joint;
}

} // namespace

// 관절은 종류와 이름으로 찾는다. 부모가 뒤에 있는 관절과 수가 다른 변환은 받지 않는다.
TEST(SkeletonPose_FindsJointsAndChecksInput) {
    DrawBench bench;
    REQUIRE(bench.ready);
    const auto find = [&](SkeletonItemKind kind, StringView name) noexcept {
        return bench.pose.Find({.kind = kind, .name = bench.rig.Of(name)});
    };
    CHECK(find(SkeletonItemKind::Bone, "hand") == Hand &&
          find(SkeletonItemKind::VirtualBone, "VB hand") == VirtualHand);
    CHECK(find(SkeletonItemKind::MeshSocket, "hand") == editor::NoSkeletonJoint &&
          find(SkeletonItemKind::Bone, "foot") == editor::NoSkeletonJoint);
    const Transform3f one[] = {Transform3f()};
    CHECK(bench.pose.SetTransforms(one).Error() == ErrorCode::InvalidArgument &&
          bench.pose.Joints().Size() == JointCount);

    const JointSpec wrong[] = {{.name = bench.rig.Of("root"), .parent = 0}};
    CHECK(!FillPose(wrong, {.generation = 2}, bench.pose));
    CHECK(!bench.pose.Key().HasValue() && bench.pose.Joints().IsEmpty() &&
          find(SkeletonItemKind::Bone, "hand") == editor::NoSkeletonJoint);
}

// 보기 여섯이 그리는 본이다. 자세를 구하지 않는 본은 언제나 빠진다.
TEST(SkeletonDraw_DrawnJoints) {
    DrawBench bench;
    REQUIRE(bench.ready);
    const uint32 spine[] = {Spine};
    REQUIRE(bench.Pick(spine));
    CHECK(bench.Drawn(BoneDrawMode::None) == 0u);
    CHECK(bench.Drawn(BoneDrawMode::Selected) == Bit(Spine));
    CHECK(bench.Drawn(BoneDrawMode::SelectedAndParents) == (Bit(Root) | Bit(Spine)));
    CHECK(bench.Drawn(BoneDrawMode::SelectedAndChildren) ==
          (Bit(Spine) | Bit(Hand) | Bit(VirtualHand)));
    CHECK(bench.Drawn(BoneDrawMode::SelectedAndParentsAndChildren) ==
          (Bit(Root) | Bit(Spine) | Bit(Hand) | Bit(VirtualHand)));
    CHECK(bench.Drawn(BoneDrawMode::All) ==
          (Bit(Root) | Bit(Spine) | Bit(Hand) | Bit(VirtualHand)));

    // 여럿을 고르면 합친 것이다.
    const uint32 both[] = {Hand, Tail};
    REQUIRE(bench.Pick(both));
    CHECK(bench.Drawn(BoneDrawMode::Selected) == Bit(Hand));
    CHECK(bench.Drawn(BoneDrawMode::SelectedAndParents) == (Bit(Root) | Bit(Spine) | Bit(Hand)));
    REQUIRE(bench.Pick({}));
    CHECK(bench.Drawn(BoneDrawMode::SelectedAndParentsAndChildren) == 0u);
}

// 고른 본, 자손, 고른 본으로 가는 뿔, 가상 본의 색과 고르기 id다.
TEST(SkeletonDraw_ColorsAndElements) {
    DrawBench bench;
    REQUIRE(bench.ready);
    const uint32 normal = Encoded(0.0f, 0.0f, 0.025f);
    const uint32 green = Encoded(0.2f, 1.0f, 0.2f);
    const uint32 white = Encoded(1.0f, 1.0f, 1.0f);
    const uint32 orange = Encoded(0.85f, 0.45f, 0.12f);
    const uint32 violet = Encoded(0.4f, 0.4f, 1.0f);
    const uint32 red = render::RenderSimpleColor(255, 0, 0);
    REQUIRE(bench.Draw(BoneDrawMode::All));
    const auto element = [](uint32 joint) noexcept { return editor::SkeletonJointElement(joint); };
    // root는 구 하나와 spine으로 가는 뿔이다. 자세를 구하지 않는 tail에는 뿔이 없다. 원점에 있어
    // 빨간 뿔도 없다.
    CHECK(bench.Count(element(Root), normal) == 38u && bench.Count(element(Root), red) == 0u);
    CHECK(bench.Count(element(Spine), normal) == 46u && bench.Count(element(Hand), normal) == 30u);
    CHECK(bench.Count(element(VirtualHand), violet) == 30u);
    CHECK(bench.Lines().Size() == 144u);

    const uint32 spine[] = {Spine};
    REQUIRE(bench.Pick(spine) && bench.Draw(BoneDrawMode::All));
    CHECK(bench.Count(element(Root), normal) == 30u && bench.Count(element(Root), orange) == 8u);
    CHECK(bench.Count(element(Spine), green) == 46u && bench.Count(element(Hand), white) == 30u &&
          bench.Count(element(VirtualHand), white) == 30u);
    // 고른 본과 자손의 축이다.
    CHECK(bench.Count(element(Spine), render::RenderSimpleColor(255, 80, 80)) == 1u &&
          bench.Count(element(Hand), render::RenderSimpleColor(80, 80, 255)) == 1u &&
          bench.Count(element(Root), render::RenderSimpleColor(80, 255, 80)) == 0u);

    // 부모를 그리지 않는 보기에서는 고른 본이 부모에서 오는 뿔을 갖는다.
    REQUIRE(bench.Draw(BoneDrawMode::Selected));
    CHECK(bench.Count(element(Spine), orange) == 8u && bench.Count(element(Root), normal) == 0u);
    REQUIRE(bench.Draw(BoneDrawMode::SelectedAndParents));
    CHECK(bench.Count(element(Spine), orange) == 0u && bench.Count(element(Root), orange) == 8u);
    CHECK(bench.Lines().Size() <= editor::CountSkeletonJointLines(bench.drawn.View()));
}

// 여러 색은 번호마다 다르고, 가상 본과 고른 본에는 쓰지 않는다.
TEST(SkeletonDraw_MultiColor) {
    DrawBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.Pick({}) && bench.Draw(BoneDrawMode::All, true));
    const LinearColor first = LinearColor(0.0f, 0.75f, 1.0f, 1.0f).HSVToLinearRGB();
    const LinearColor second = LinearColor(145.62305f, 0.75f, 1.0f, 1.0f).HSVToLinearRGB();
    CHECK(bench.Count(editor::SkeletonJointElement(Root), Encoded(first.r, first.g, first.b)) ==
          38u);
    CHECK(bench.Count(editor::SkeletonJointElement(Spine), Encoded(second.r, second.g, second.b)) ==
          46u);
    CHECK(bench.Count(editor::SkeletonJointElement(VirtualHand), Encoded(0.4f, 0.4f, 1.0f)) == 30u);
}

// 강조한 본은 고르지 않아도 그리고, 고른 본의 자손이어도 강조색이다. 고른 본의 색이 먼저다.
TEST(SkeletonDraw_Accents) {
    DrawBench bench;
    REQUIRE(bench.ready);
    const uint32 blue = editor::SkeletonAccentColor(LinearColor(0.0f, 0.0f, 1.0f));
    const uint32 green = Encoded(0.2f, 1.0f, 0.2f);
    CHECK(blue == Encoded(0.0f, 0.0f, 1.0f) &&
          editor::SkeletonAccentColor(LinearColor(0.0f, 0.0f, 0.0f)) != 0);
    // tail은 자세를 구하지 않으므로 강조해도 그리지 않는다. 가상 본은 목록이 짧아 강조가 없다.
    const uint32 accents[] = {0, blue, blue, blue};
    bench.accents = accents;
    CHECK(bench.Drawn(BoneDrawMode::Selected) == (Bit(Spine) | Bit(Hand)));
    CHECK(bench.Drawn(BoneDrawMode::None) == 0u);

    const uint32 spine[] = {Spine};
    REQUIRE(bench.Pick(spine) && bench.Draw(BoneDrawMode::Selected));
    CHECK(bench.Count(editor::SkeletonJointElement(Spine), blue) == 0u &&
          bench.Count(editor::SkeletonJointElement(Spine), green) > 0u);
    CHECK(bench.Count(editor::SkeletonJointElement(Hand), blue) == 30u);
    REQUIRE(bench.Draw(BoneDrawMode::All, true));
    CHECK(bench.Count(editor::SkeletonJointElement(Hand), blue) == 30u &&
          bench.Count(editor::SkeletonJointElement(VirtualHand), blue) == 0u);
}

// 원점에서 떨어진 뿌리는 원점까지 빨간 뿔로 잇는다.
TEST(SkeletonDraw_RootConnection) {
    DrawBench bench;
    REQUIRE(bench.ready);
    const JointSpec joints[] = {{.name = bench.rig.Of("root"), .place = {0.0f, 0.0f, 9.0f}}};
    REQUIRE(FillPose(joints, {.generation = 2}, bench.pose));
    REQUIRE(bench.Draw(BoneDrawMode::All));
    CHECK(bench.Count(editor::SkeletonJointElement(Root), render::RenderSimpleColor(255, 0, 0)) ==
          8u);
}

// 구의 점은 모두 반지름만큼 떨어져 있고 회전을 따른다. 뿔은 두 구 사이에 있다.
TEST(SkeletonWire_SphereAndCone) {
    SystemAllocator allocator;
    Array<MeshWireLine> lines(allocator);
    const Vec3d center(1.0, 2.0, 3.0);
    const Quatd turn = Quatd::FromUnitAxisAngle(Vec3d::UnitZ(), math::HalfPi<double>);
    REQUIRE(editor::AppendBoneSphereWire(center, turn, 2.0, lines));
    REQUIRE(lines.Size() == editor::BoneSphereLines);
    for (const MeshWireLine& line : lines) {
        CHECK(math::Abs((line.start - center).Length() - 2.0) < 1.0e-9);
    }

    CHECK(Near(lines[0].start, center + turn.RotateVector(Vec3d::UnitX()) * 2.0));

    lines.Clear();
    REQUIRE(editor::AppendBoneConeWire({}, Vec3d(0.0, 0.0, 10.0), 1.0, true, lines));
    REQUIRE(lines.Size() == editor::BoneConeLines);
    for (const MeshWireLine& line : lines) {
        CHECK(line.start.z >= 1.0 - 1.0e-9 && line.start.z <= 9.0 + 1.0e-9 &&
              line.end.z >= 1.0 - 1.0e-9 && line.end.z < 2.0);
    }

    CHECK(Near(lines[0].start, Vec3d(0.0, 0.0, 9.0)));
    lines.Clear();
    REQUIRE(editor::AppendBoneConeWire({}, Vec3d(10.0, 0.0, 0.0), 1.0, false, lines));
    REQUIRE(lines.Size() == editor::BoneConeLines);
    CHECK(Near(lines[0].start, Vec3d(10.0, 0.0, 0.0)));

    // 같은 자리와, 두 구가 맞닿아 길이가 0인 뿔은 없다.
    lines.Clear();
    CHECK(editor::AppendBoneConeWire(center, center, 1.0, true, lines) &&
          editor::AppendBoneConeWire({}, Vec3d(2.0, 0.0, 0.0), 1.0, true, lines) &&
          lines.IsEmpty());
}

// 소켓은 거르기에 맞는 것만 부모 본에서 이어진다. 메시에 없는 본의 소켓은 그리지 않는다.
TEST(SkeletonDraw_Sockets) {
    DrawBench bench;
    REQUIRE(bench.ready);
    ModelRig& rig = bench.rig;
    const BoneSpec bones[] = {{"root"}, {"spine", 0}, {"hand", 1}};
    const BoneSpec more[] = {{"root"}, {"spine", 0}, {"hand", 1}, {"extra", 0}};
    REQUIRE(rig.MeshBones(bones) && rig.SkeletonBones(more) &&
            rig.AddSocket(rig.skeleton.sockets, "Grip", "hand") &&
            rig.AddSocket(rig.skeleton.sockets, "Lost", "extra") &&
            rig.AddSocket(rig.skeleton.sockets, "Free", "nothing") &&
            rig.AddSocket(rig.meshSockets, "Grip", "hand"));
    rig.meshSockets[0].relativeLocation = Vec3d(3.0, 0.0, 0.0);
    REQUIRE(rig.Build(rig.model));
    const auto item = [&](SkeletonItemKind kind, StringView name) noexcept {
        return rig.model.Find({.kind = kind, .name = rig.Of(name)});
    };
    const uint32 meshGrip = item(SkeletonItemKind::MeshSocket, "Grip");
    const uint32 grip = item(SkeletonItemKind::SkeletonSocket, "Grip");
    const uint32 lost = item(SkeletonItemKind::SkeletonSocket, "Lost");
    const uint32 free = item(SkeletonItemKind::SkeletonSocket, "Free");
    const auto place = [&](uint32 socket, SkeletonSocketFilter filter) noexcept {
        return editor::SkeletonSocketPose(rig.model, bench.pose, socket, filter);
    };
    const auto shown = place(meshGrip, SkeletonSocketFilter::Active);
    REQUIRE(shown.HasValue());
    CHECK(Near(shown.Value().translation, Vec3d(3.0, 0.0, 20.0)));
    CHECK(!place(grip, SkeletonSocketFilter::Active).HasValue() &&
          place(grip, SkeletonSocketFilter::All).HasValue() &&
          !place(lost, SkeletonSocketFilter::All).HasValue() &&
          place(free, SkeletonSocketFilter::Skeleton).HasValue() &&
          !place(0, SkeletonSocketFilter::All).HasValue());

    const uint32 red = render::RenderSimpleColor(255, 0, 0);
    const uint32 white = render::RenderSimpleColor(255, 255, 255);
    const uint32 orange = Encoded(1.0f, 0.34f, 0.0f);
    const auto draw = [&](LocalAxesMode axes, SkeletonSocketFilter filter) noexcept {
        bench.elements.Clear();
        return editor::DrawSkeletonSockets(rig.model, bench.pose, bench.selection, filter, axes,
                                           bench.elements)
            .IsOk();
    };
    REQUIRE(draw(LocalAxesMode::All, SkeletonSocketFilter::Active));
    CHECK(bench.Count(editor::FirstSkeletonSocketElement + meshGrip, red) == 12u &&
          bench.Count(editor::FirstSkeletonSocketElement + free, white) == 12u);
    // 소켓 둘의 부모 선, 마름모, 축이다.
    CHECK(bench.Lines().Size() == 32u);
    REQUIRE(draw(LocalAxesMode::Selected, SkeletonSocketFilter::Active));
    CHECK(bench.Lines().Size() == 2u);

    REQUIRE(
        bench.selection.SelectOne({.kind = SkeletonItemKind::MeshSocket, .name = rig.Of("Grip")}));
    REQUIRE(draw(LocalAxesMode::Selected, SkeletonSocketFilter::Active));
    CHECK(bench.Lines().Size() == 17u &&
          bench.Count(editor::FirstSkeletonSocketElement + meshGrip, orange) == 12u);
    // 고른 소켓은 로컬 축을 끈 보기에서도 누를 수 있다.
    REQUIRE(draw(LocalAxesMode::None, SkeletonSocketFilter::Active));
    CHECK(bench.Lines().Size() == 17u);
    REQUIRE(draw(LocalAxesMode::None, SkeletonSocketFilter::None));
    CHECK(bench.Lines().IsEmpty());
}

// 관절이 상자에 들거나 자식까지의 선이 지나면 고른다. 화면에 없는 관절과 자세를 구하지 않는 관절은
// 빠진다.
TEST(SkeletonDraw_JointsInBox) {
    DrawBench bench;
    REQUIRE(bench.ready);
    const Optional<Vec2d> pixels[] = {
        Vec2d(10.0, 10.0), Vec2d(110.0, 10.0), Vec2d(110.0, 110.0), Vec2d(50.0, 10.0), {}};
    static_assert(sizeof(pixels) / sizeof(pixels[0]) == JointCount);
    const auto pick = [&](IntVec2 start, IntVec2 end) noexcept {
        if (!editor::FindJointsInBox(bench.pose, pixels, start, end, bench.drawn)) {
            return ~0u;
        }

        uint32 bits = 0;
        for (uint32 joint = 0; joint < bench.drawn.Size(); ++joint) {
            bits |= bench.drawn[joint] ? Bit(joint) : 0u;
        }

        return bits;
    };
    CHECK(pick({0, 0}, {20, 20}) == Bit(Root));
    // 거꾸로 끈 상자도 같다. root와 spine 사이의 선이 지난다.
    CHECK(pick({60, 20}, {40, 0}) == Bit(Root));
    CHECK(pick({100, 50}, {120, 60}) == Bit(Spine));
    CHECK(pick({0, 0}, {200, 200}) == (Bit(Root) | Bit(Spine) | Bit(Hand)));
    CHECK(pick({30, 60}, {60, 90}) == 0u);
    // 끝 픽셀까지 든다.
    CHECK(pick({5, 5}, {10, 10}) == Bit(Root));
}

} // namespace skeleton_draw_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
