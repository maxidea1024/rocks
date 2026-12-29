#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "GenericCommandsTestSupport.h"
#include "SkeletalMeshViewTestSupport.h"

#include "../Private/Skeleton/SkeletonCommands.h"
#include "../Private/Skeleton/SkeletonEditing.h"

#include <Core/Text/StringBuilder.h>
#include <SkeletonView/MeshWire.h>
#include <SkeletonView/SkeletonViewPainter.h>
#include <SkeletonView/SkeletonWire.h>
#include <TestSupport/Test.h>

// 스킨 메시 viewport 도구의 시험이다(Docs/Design/MeshEditor 17.5절): 그리기, 클릭과 사각형으로
// 고르기, 맞추기, 이름, 본 크기, 칠하기 도구로 넘기기.
namespace skeletal_mesh_view_tool_tests_file {

using namespace skeletal_mesh_view_test;
using editor::MeshSectionRef;
using editor::SkeletonSocketFilter;
using settings_section_test::UserFolder;

namespace {

constexpr usize AxisLines = 3;
// 고르기 id가 있는 소켓의 선이다(부모까지의 선과 축은 고를 수 없다).
constexpr usize SocketLines = editor::MeshWireSocketLines;

} // namespace

// 처음에는 고른 본만 그린다. 구와 축, 자식으로 가는 뿔, 부모에서 오는 뿔이고, 이름은 번호 없이
// 보인다. 고른 것이 없으면 아무것도 없다.
TEST(SkeletalMeshViewTool_DrawsSelected) {
    ViewBench bench;
    REQUIRE(bench.ready);
    CHECK(bench.Viewport().Tool() == &bench.Tool());
    CHECK(bench.Draw() && bench.Lines() == 0u && bench.Tool().Overlay()->Names().IsEmpty());

    REQUIRE(bench.Selection().SelectOne(bench.Bone("spine")));
    REQUIRE(bench.Draw());
    const usize cones = editor::BoneConeLines * 3;
    CHECK(bench.LinesOf(SkeletonJointElement(SpineJoint)) ==
          editor::BoneSphereLines + AxisLines + cones);
    CHECK(bench.Lines() == bench.LinesOf(SkeletonJointElement(SpineJoint)));
    CHECK(bench.Tool().Overlay()->Names().Size() == 1u && bench.Names("spine", {}));

    // 지금 LOD가 자세를 구하지 않는 본은 골라도 보이지 않는다.
    bench.pose.joints[HandJoint].evaluated = false;
    REQUIRE(bench.Selection().SelectOne(bench.Bone("hand")));
    CHECK(bench.Draw() && bench.Lines() == 0u && bench.Tool().Overlay()->Names().IsEmpty());

    // 그리는 메시가 없어지면 모두 지운다.
    REQUIRE(bench.Selection().SelectOne(bench.Bone("spine")));
    REQUIRE(bench.Draw() && bench.Lines() > 0u);
    bench.pose.key = {};
    CHECK(bench.Draw() && bench.Lines() == 0u && bench.Tool().Overlay()->Names().IsEmpty());
}

// 고른 본에는 gizmo의 선이 더해진다. gizmo 위의 클릭은 끌기가 가져가고 고르기로 가지 않는다.
TEST(SkeletalMeshViewTool_BoneGizmo) {
    ViewBench bench(nullptr, nullptr, true, nullptr, true);
    REQUIRE(bench.ready);
    CHECK(bench.Draw() && bench.Lines() == 0u);
    REQUIRE(bench.Selection().SelectOne(bench.Bone("spine")) && bench.Draw());
    CHECK(bench.Lines() > bench.LinesOf(SkeletonJointElement(SpineJoint)));

    editor::EditorViewportPointer pointer;
    pointer.dpiScale = bench.Viewport().View().DpiScale();
    pointer.pixel = bench.PixelOf(Vec3d(100.0, 0.0, 0.0));
    CHECK(bench.Tool().OnPress(pointer));
    bench.Tool().OnRelease(pointer);
    const SkeletonItemRef spine[] = {bench.Bone("spine")};
    CHECK(bench.Picked(spine));
}

// 고른 것이나 모델, 보기 값이 바뀌면 다시 그리기를 청한다.
TEST(SkeletalMeshViewTool_RequestsRedraw) {
    ViewBench bench;
    REQUIRE(bench.ready);
    uint64 redraws = bench.Viewport().View().RedrawChanges();
    const auto redrawn = [&]() noexcept {
        const uint64 before = redraws;
        redraws = bench.Viewport().View().RedrawChanges();
        return redraws != before;
    };
    REQUIRE(bench.Selection().SelectOne(bench.Bone("spine")));
    CHECK(redrawn());
    bench.State().SetSocketFilter(SkeletonSocketFilter::None);
    CHECK(redrawn());
    bench.Tool().SetSocketsShown(true);
    CHECK(redrawn());
    bench.Tool().SetBoneNamesShown(true);
    CHECK(redrawn());
    bench.Tool().SetBoneNamesShown(true);
    CHECK(!redrawn());
    bench.Tool().BoneSize().Preview(3.0);
    CHECK(redrawn());

    // 놓은 뒤에는 묻는 함수가 아무 일도 하지 않는다.
    bench.Tool().Release();
    CHECK(bench.Viewport().Tool() == nullptr && !bench.Tool().Focus());
    CHECK(!bench.Tool().CanEditOptions() && !bench.Tool().BoneSize().CanEdit());
}

// 자세를 읽지 못하면 아무것도 그리지 않고 한 번만 알린다. 다시 읽히면 새로 알릴 수 있다.
TEST(SkeletalMeshViewTool_ReadFailure) {
    ViewBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.Selection().SelectOne(bench.Bone("spine")));
    WarningCapture warnings;
    bench.pose.readError = ErrorCode::OutOfMemory;
    CHECK(bench.Draw() && bench.Lines() == 0u && warnings.Take() == 1u);
    CHECK(bench.Draw() && warnings.Take() == 0u);
    bench.pose.readError = ErrorCode::None;
    CHECK(bench.Draw() && bench.Lines() > 0u && warnings.Take() == 0u);
    bench.pose.readError = ErrorCode::OutOfMemory;
    CHECK(bench.Draw() && warnings.Take() == 1u);
}

// 클릭은 앞에 고른 것과 섹션 강조를 지우고 하나를 고른다. Ctrl은 더하고 빼기만 한다. 오른쪽 클릭은
// Ctrl이 있어도 하나를 고른다.
TEST(SkeletalMeshViewTool_ClickSelects) {
    ViewBench bench;
    REQUIRE(bench.ready);
    editor::MeshPreviewState& preview = bench.screen->State();
    preview.HighlightSection(MeshSectionRef{.lod = 0, .section = 0});
    REQUIRE(bench.Pick(SkeletonJointElement(SpineJoint)));
    const SkeletonItemRef spine[] = {bench.Bone("spine")};
    CHECK(bench.Picked(spine) && !preview.HighlightedSection().HasValue());

    preview.HighlightSection(MeshSectionRef{.lod = 0, .section = 0});
    REQUIRE(bench.Pick(SkeletonJointElement(HandJoint), input::MouseButton::Left, true));
    const SkeletonItemRef both[] = {bench.Bone("spine"), bench.Bone("hand")};
    CHECK(bench.Picked(both) && preview.HighlightedSection().HasValue());
    REQUIRE(bench.Pick(SkeletonJointElement(SpineJoint), input::MouseButton::Left, true));
    const SkeletonItemRef hand[] = {bench.Bone("hand")};
    CHECK(bench.Picked(hand));

    REQUIRE(bench.Pick(SkeletonJointElement(VirtualJoint), input::MouseButton::Right, true));
    const SkeletonItemRef virtualHand[] = {
        bench.assets.Ref(SkeletonItemKind::VirtualBone, "VB hand")};
    CHECK(bench.Picked(virtualHand) && !preview.HighlightedSection().HasValue());
    CHECK(bench.Viewport().ContextMenu() == nullptr);

    // Ctrl은 빗나가도 아무것도 지우지 않는다.
    preview.HighlightSection(MeshSectionRef{.lod = 0, .section = 0});
    REQUIRE(bench.Pick(0, input::MouseButton::Left, true));
    CHECK(bench.Picked(virtualHand) && preview.HighlightedSection().HasValue());

    // 빈 곳은 모두 놓는다.
    REQUIRE(bench.Pick(0));
    CHECK(bench.Picked({}));
}

// 답이 오는 사이 그리는 메시나 스켈레톤이 바뀌었으면 없던 일이다. 없는 번호와 이름을 모르는 본도
// 아무것도 바꾸지 않는다.
TEST(SkeletalMeshViewTool_LateAnswer) {
    ViewBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.Selection().SelectOne(bench.Bone("root")));
    const SkeletonItemRef root[] = {bench.Bone("root")};

    REQUIRE(bench.Draw());
    bench.Click();
    bench.pose.key = SkeletonPoseKey{.generation = 1, .lod = 1};
    REQUIRE(bench.Draw() && bench.Answer(SkeletonJointElement(SpineJoint)));
    CHECK(bench.Picked(root));

    bench.Click();
    REQUIRE(bench.assets.Edit<Skeleton>(bench.assets.skeleton, [&](Skeleton& value) noexcept {
        return bench.assets.AddSocket(value.sockets, "Hat", "root");
    }));
    REQUIRE(bench.Answer(SkeletonJointElement(SpineJoint)));
    CHECK(bench.Picked(root));

    REQUIRE(bench.Pick(SkeletonJointElement(VirtualJoint + 1)));
    CHECK(bench.Picked(root));
    bench.pose.joints[SpineJoint].name = {};
    REQUIRE(bench.Pick(SkeletonJointElement(SpineJoint)));
    CHECK(bench.Picked(root));
}

// 누른 뒤 답이 오기 전에 칠하기를 켰으면 고르지 않는다.
TEST(SkeletalMeshViewTool_PaintBeforeAnswer) {
    CountingPaint paint;
    ViewBench bench(nullptr, &paint);
    REQUIRE(bench.ready && bench.Draw());
    bench.Click();
    paint.painting = true;
    REQUIRE(bench.Answer(SkeletonJointElement(SpineJoint)));
    CHECK(bench.Picked({}));
}

// 소켓은 켜야 보인다. 마름모만 클릭을 받고, Skeleton 탭의 거르기를 따른다. 고른 소켓의 이름은
// 보기를 꺼도 남는다.
TEST(SkeletalMeshViewTool_Sockets) {
    ViewBench bench;
    REQUIRE(bench.ready);
    const uint32 back = bench.SocketElement(SkeletonItemKind::SkeletonSocket, "Back");
    const uint32 meshGrip = bench.SocketElement(SkeletonItemKind::MeshSocket, "Grip");
    const uint32 grip = bench.SocketElement(SkeletonItemKind::SkeletonSocket, "Grip");
    CHECK(bench.Draw() && bench.LinesOf(back) == 0u);
    bench.Tool().SetSocketsShown(true);
    REQUIRE(bench.Draw());
    // 처음 거르기 Active는 메시 소켓이 덮은 스켈레톤 소켓을 감춘다.
    CHECK(bench.LinesOf(back) == SocketLines && bench.LinesOf(meshGrip) == SocketLines &&
          bench.LinesOf(grip) == 0u);
    bench.State().SetSocketFilter(SkeletonSocketFilter::Skeleton);
    REQUIRE(bench.Draw());
    CHECK(bench.LinesOf(meshGrip) == 0u && bench.LinesOf(grip) == SocketLines);

    REQUIRE(bench.Pick(back));
    const SkeletonItemRef picked[] = {bench.assets.Ref(SkeletonItemKind::SkeletonSocket, "Back")};
    CHECK(bench.Picked(picked));
    bench.Tool().SetSocketsShown(false);
    CHECK(bench.Draw() && bench.LinesOf(back) == 0u && bench.Names("Back", {}));
    bench.State().SetSocketFilter(SkeletonSocketFilter::None);
    CHECK(bench.Draw() && bench.Tool().Overlay()->Names().IsEmpty());

    // 지금 LOD가 자세를 구하지 않는 본의 소켓도 감춘다.
    bench.Tool().SetSocketsShown(true);
    bench.State().SetSocketFilter(SkeletonSocketFilter::All);
    REQUIRE(bench.Draw() && bench.LinesOf(back) == SocketLines);
    bench.pose.joints[SpineJoint].evaluated = false;
    CHECK(bench.Draw() && bench.LinesOf(back) == 0u && bench.LinesOf(meshGrip) == SocketLines);
}

// 사각형은 닿은 본을 모두 고르고 앞에 고른 것과 섹션 강조를 지운다. 그리지 않은 본도 든다. 닿은
// 본이 없으면 그대로 둔다.
TEST(SkeletalMeshViewTool_Marquee) {
    ViewBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.Selection().SelectOne(bench.Bone("root")));
    bench.screen->State().HighlightSection(MeshSectionRef{.lod = 0, .section = 0});
    REQUIRE(bench.Draw());
    const auto around = [&](const Vec3d& point, int32 margin) noexcept {
        const Vec2d pixel = bench.PixelOf(point);
        const IntVec2 at(static_cast<int32>(pixel.x), static_cast<int32>(pixel.y));
        return editor::EditorViewportMarquee{.start = at - IntVec2(margin, margin),
                                             .end = at + IntVec2(margin, margin),
                                             .orthographic = true};
    };
    bench.Tool().OnMarquee(around(Vec3d(200.0, 0.0, 0.0), 10));
    // spine에서 hand까지의 선도 상자를 지난다.
    const SkeletonItemRef expected[] = {bench.Bone("spine"), bench.Bone("hand")};
    CHECK(bench.Picked(expected) && !bench.screen->State().HighlightedSection().HasValue());

    bench.screen->State().HighlightSection(MeshSectionRef{.lod = 0, .section = 0});
    bench.Tool().OnMarquee(around(Vec3d(0.0, 100.0, 0.0), 10));
    CHECK(bench.Picked(expected) && bench.screen->State().HighlightedSection().HasValue());
}

// F는 고른 본과 소켓을 맞춘다. 맞출 것이 없으면 메시에 맡긴다.
TEST(SkeletalMeshViewTool_Focus) {
    ViewBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.Draw());
    CHECK(!bench.Tool().Focus());
    REQUIRE(bench.Selection().SelectOne(bench.Bone("hand")));
    REQUIRE(bench.Tool().Focus());
    const Vec3d center = bench.Viewport().View().Navigation().Camera().ortho.location;
    CHECK(math::Abs(center.x - 200.0) < 1.0 && math::Abs(center.y) < 1.0);

    // 여럿이면 모두 담는 상자다. 소켓 "Back"은 spine에 있다.
    Array<SkeletonItemRef> both(bench.assets.scene.allocator);
    REQUIRE(both.TryPushBack(bench.Bone("root")) &&
            both.TryPushBack(bench.assets.Ref(SkeletonItemKind::SkeletonSocket, "Back")));
    bench.Selection().Select(Move(both));
    REQUIRE(bench.Tool().Focus());
    const Vec3d middle = bench.Viewport().View().Navigation().Camera().ortho.location;
    CHECK(math::Abs(middle.x - 50.0) < 1.0 && math::Abs(middle.y) < 1.0);

    REQUIRE(bench.Selection().SelectOne(bench.Bone("hand")));
    bench.pose.joints[HandJoint].evaluated = false;
    CHECK(!bench.Tool().Focus());
}

// Bone Names는 그린 본의 이름을 번호와 함께 쓴다. 가상 본도 쓰고, 고른 본을 두 번 쓰지 않는다.
TEST(SkeletalMeshViewTool_BoneNames) {
    UserFolder folder("bone-view");
    PaintRig rig(folder.Options());
    REQUIRE(rig.ready);
    ViewBench bench(&rig);
    REQUIRE(bench.ready);
    bench.Tool().SetBoneDrawMode(BoneDrawMode::All);
    bench.Tool().SetBoneNamesShown(true);
    REQUIRE(bench.Selection().SelectOne(bench.Bone("spine")));
    REQUIRE(bench.Draw());
    CHECK(bench.Tool().Overlay()->Names().Size() == 4u && bench.Names("root", RootJoint) &&
          bench.Names("spine", SpineJoint) && bench.Names("hand", HandJoint) &&
          bench.Names("VB hand", VirtualJoint));

    // 그리지 않는 본은 고른 것만, 번호 없이 쓴다.
    bench.Tool().SetBoneDrawMode(BoneDrawMode::None);
    REQUIRE(bench.Draw());
    CHECK(bench.Lines() == 0u && bench.Tool().Overlay()->Names().Size() == 1u &&
          bench.Names("spine", {}));
    // 본을 그리지 않는 보기에서는 사각형이 고르지 않는다.
    bench.Tool().OnMarquee({.start = {0, 0}, .end = {2000, 2000}, .orthographic = true});
    const SkeletonItemRef spine[] = {bench.Bone("spine")};
    CHECK(bench.Picked(spine));
}

// 이름이나 선이 너무 많으면 그것만 빼고 까닭을 화면에 쓴다.
TEST(SkeletalMeshViewTool_TooMany) {
    UserFolder folder("bone-view");
    PaintRig rig(folder.Options());
    REQUIRE(rig.ready);
    ViewBench bench(&rig);
    REQUIRE(bench.ready);
    bench.Tool().SetBoneDrawMode(BoneDrawMode::All);
    bench.Tool().SetBoneNamesShown(true);
    const auto grow = [&](usize count) noexcept {
        for (usize index = bench.pose.joints.Size(); index < count; ++index) {
            StringBuilder<32> name(bench.assets.scene.allocator);
            if (!name.TryAppendFormat("joint{}", index) ||
                !bench.pose.joints.TryPushBack(
                    {.name = bench.assets.scene.Intern(name.View()), .parent = 0})) {
                return false;
            }
        }

        return true;
    };
    REQUIRE(bench.Selection().SelectOne(bench.Bone("spine")));
    REQUIRE(grow(editor::SkeletonViewMaxNames) && bench.Draw());
    const auto skips = [&](SkeletonViewLayer layer) noexcept {
        return bench.Tool().Overlay()->Skipped() == 1u << static_cast<uint32>(layer);
    };
    CHECK(bench.Tool().Overlay()->Skipped() == 0u &&
          bench.Tool().Overlay()->Names().Size() == editor::SkeletonViewMaxNames);

    REQUIRE(grow(editor::SkeletonViewMaxNames + 1) && bench.Draw());
    CHECK(skips(SkeletonViewLayer::BoneNames) && bench.Lines() > 0u);
    CHECK(bench.Tool().Overlay()->Names().Size() == 1u && bench.Names("spine", {}));

    // 고른 이름도 같은 수에서 멈춘다.
    bench.Tool().SetBoneNamesShown(false);
    Array<SkeletonItemRef> all(bench.assets.scene.allocator);
    for (const JointSpec& joint : bench.pose.joints) {
        const SkeletonItemKind kind =
            joint.isVirtual ? SkeletonItemKind::VirtualBone : SkeletonItemKind::Bone;
        REQUIRE(all.TryPushBack({.kind = kind, .name = joint.name}));
    }

    bench.Selection().Select(Move(all));
    CHECK(bench.Draw() && skips(SkeletonViewLayer::BoneNames) &&
          bench.Tool().Overlay()->Names().IsEmpty());
    REQUIRE(bench.Selection().SelectOne(bench.Bone("spine")));

    REQUIRE(grow(editor::SkeletonViewMaxLines / editor::BoneSphereLines) && bench.Draw());
    CHECK(skips(SkeletonViewLayer::Bones) && bench.Lines() == 0u);
    bench.Tool().SetBoneDrawMode(BoneDrawMode::Selected);
    CHECK(bench.Draw() && bench.Tool().Overlay()->Skipped() == 0u && bench.Lines() > 0u);
}

// 본 크기는 끄는 동안 화면에만 있고, 확정할 때 기록 하나로 메시에 쓴다. 실행 취소하면 따라온다.
TEST(SkeletalMeshViewTool_BoneSize) {
    ViewBench bench;
    REQUIRE(bench.ready);
    editor::BoneDrawSize& size = bench.Tool().BoneSize();
    const editor::TransactionHistory& history = bench.assets.scene.bodyDoc->History();
    const usize records = history.UndoCount();
    const auto saved = [&]() noexcept {
        float value = 0.0f;
        CHECK(bench.assets.Change<SkeletalMesh>(bench.assets.scene.body,
                                                [&value](SkeletalMesh& mesh) noexcept {
                                                    value = mesh.boneDrawSize;
                                                    return true;
                                                }));
        return value;
    };
    REQUIRE(size.CanEdit() && size.Value() == 1.0);
    size.Preview(4.0);
    size.Preview(5.0);
    CHECK(size.Value() == 5.0 && saved() == 1.0f && history.UndoCount() == records);

    // 그린 구의 크기다.
    REQUIRE(bench.Selection().SelectOne(bench.Bone("root")) && bench.Draw());
    double farthest = 0.0;
    for (const render::RenderSimpleLine& line : bench.out.Lines(RenderDepthGroup::Foreground)) {
        farthest = math::Max(farthest, line.start.y);
    }

    CHECK(math::Abs(farthest - 5.0) < 0.3);

    size.Commit(5.0);
    CHECK(size.Value() == 5.0 && saved() == 5.0f && history.UndoCount() == records + 1);
    size.Commit(5.0);
    CHECK(history.UndoCount() == records + 1);
    REQUIRE(bench.assets.Undo());
    CHECK(size.Value() == 1.0);
    REQUIRE(bench.assets.Redo());
    CHECK(size.Value() == 5.0);

    size.Preview(0.0);
    CHECK(size.Value() == editor::MinBoneDrawSize);
    size.CancelPreview();
    CHECK(size.Value() == 5.0);
}

// 고칠 수 없는 창에서는 본 크기를 쓰지 않는다.
TEST(SkeletalMeshViewTool_BoneSizeReadOnly) {
    {
        ViewBench bench(nullptr, nullptr, false);
        REQUIRE(bench.ready);
        editor::BoneDrawSize& size = bench.Tool().BoneSize();
        const usize records = bench.assets.scene.bodyDoc->History().UndoCount();
        CHECK(!size.CanEdit());
        size.Commit(3.0);
        CHECK(size.Value() == 1.0 && bench.assets.scene.bodyDoc->History().UndoCount() == records);
    }

    // 읽기 전용 문서도 같다.
    ViewBench locked;
    REQUIRE(locked.ready);
    locked.assets.scene.bodyDoc->SetReadOnly(true);
    CHECK(!locked.Tool().BoneSize().CanEdit());
    locked.Tool().BoneSize().Commit(3.0);
    CHECK(locked.Tool().BoneSize().Value() == 1.0);
    locked.assets.scene.bodyDoc->SetReadOnly(false);
}

// 칠하는 동안에는 그리기와 입력이 모두 칠하기 도구의 것이다. 키와 포인터의 자리는 늘 준다.
TEST(SkeletalMeshViewTool_HostsPaint) {
    CountingPaint paint;
    ViewBench bench(nullptr, &paint);
    REQUIRE(bench.ready);
    REQUIRE(bench.Selection().SelectOne(bench.Bone("spine")));
    SkeletalMeshViewTool& tool = bench.Tool();
    CHECK(bench.Draw() && bench.Lines() > 0u && paint.draws == 0u && !tool.BlocksPicking());
    const uint32 hovers = paint.hovers;
    tool.OnHover({});
    CHECK(paint.hovers == hovers + 1u);
    const input::InputEvent press = input::InputEvent::KeyDown(input::Key::X);
    const ui::KeyEvent key{.input = press, .chord = {.key = input::Key::X}};
    const uint32 keys = paint.keys;
    CHECK(!tool.OnKeyEvent(key) && paint.keys == keys + 1u);
    CHECK(!tool.OnPress({}) && paint.downs == 1u);

    paint.painting = true;
    CHECK(tool.BlocksPicking() && bench.Draw() && bench.Lines() == 0u && paint.draws == 1u);
    CHECK(tool.Overlay()->Names().IsEmpty() && !tool.Focus());
    CHECK(tool.OnKeyEvent(key) && tool.OnPress({}));
    tool.OnDrag({});
    tool.OnRelease({});
    tool.OnOtherButtonDown(editor::EditorViewportButton::Right);
    const uint32 losses = paint.losses;
    tool.OnPressLost();
    CHECK(paint.others == 1u && paint.losses == losses + 1u);
    tool.OnMarquee({.start = {0, 0}, .end = {2000, 2000}, .orthographic = true});
    const uint32 focusLosses = paint.focusLosses;
    tool.OnViewFocusLost();
    const SkeletonItemRef spine[] = {bench.Bone("spine")};
    CHECK(paint.drags == 1u && paint.ups == 1u && paint.marquees == 1u &&
          paint.focusLosses == focusLosses + 1u && bench.Picked(spine));

    paint.painting = false;
    CHECK(bench.Draw() && bench.Lines() > 0u && paint.draws == 1u && bench.Names("spine", {}));
}

// 칠하는 동안에만 왼쪽 위 첫 줄에 천 값을 소수 셋째 자리까지 쓴다. 천을 가리키지 않으면 N/A다.
TEST(SkeletalMeshViewTool_ClothValue) {
    CountingPaint paint;
    ViewBench bench(nullptr, &paint);
    REQUIRE(bench.ready);
    const auto shows = [&bench](StringView text) noexcept {
        return bench.Draw() && bench.Tool().Overlay()->ClothValueLine() == text;
    };
    paint.value = 5.0f;
    CHECK(shows({}));

    paint.painting = true;
    CHECK(shows("Cloth Value: 5.000"));
    paint.value = 0.12345f;
    CHECK(shows("Cloth Value: 0.123") && shows("Cloth Value: 0.123"));
    paint.value = {};
    CHECK(shows("Cloth Value: N/A"));
    paint.value = 0.0f;
    CHECK(shows("Cloth Value: 0.000"));

    paint.painting = false;
    CHECK(shows({}));
    paint.painting = true;
    CHECK(shows("Cloth Value: 0.000"));
    const SharedPtr<editor::SkeletalMeshOverlay> overlay = bench.Tool().Overlay();
    bench.Tool().Release();
    CHECK(overlay->ClothValueLine().IsEmpty());
}

// 재료가 모자라면 아무것도 걸지 않는다.
TEST(SkeletalMeshViewTool_StartArguments) {
    ViewBench bench;
    REQUIRE(bench.ready);
    CHECK(bench.Tool().Start(bench.Args()).Error() == ErrorCode::AlreadyExists);
    bench.Tool().Release();
    auto args = bench.Args();
    args.source.Reset();
    CHECK(bench.Tool().Start(Move(args)).Error() == ErrorCode::InvalidArgument);
    CHECK(bench.Viewport().Tool() == nullptr);
    CHECK(bench.Tool().Start(bench.Args()));
}

// 칠하지 않을 때 viewport의 키가 소켓 명령을 부른다(17.7절 7).
TEST(SkeletalMeshViewTool_SocketKeys) {
    CountingPaint paint;
    ViewBench bench(nullptr, &paint);
    REQUIRE(bench.ready);
    Allocator& allocator = bench.assets.scene.allocator;
    mesh_editor_window_test::GenericCommands shell(allocator);
    auto commands = SharedPtr<editor::SkeletonCommands>::TryMake(allocator, allocator);
    REQUIRE(shell.ready && commands);
    const SharedPtr<editor::SkeletonEditing> editing = bench.Window().Skeleton()->Editing();
    REQUIRE(editing);
    REQUIRE(commands.Value()->Start(
        {.editing = editing,
         .shell = &shell.commands,
         .beginRename = Delegate<void(const editor::SkeletonItemRef&)>::CreateLambda(
             [](const auto&) noexcept {})}));
    bench.Tool().Release();
    auto args = bench.Args();
    args.socketCommands = commands.Value();
    REQUIRE(bench.Tool().Start(Move(args)));

    const input::InputEvent press = input::InputEvent::KeyDown(input::Key::Delete);
    const ui::KeyEvent key{.input = press, .chord = {.key = input::Key::Delete}};
    const auto back = [&]() noexcept {
        return bench.assets.Find(*bench.Window().Skeleton()->State(),
                                 SkeletonItemKind::SkeletonSocket, "Back");
    };
    CHECK(!bench.Tool().OnKeyEvent(key));
    REQUIRE(
        bench.Selection().SelectOne(bench.assets.Ref(SkeletonItemKind::SkeletonSocket, "Back")));
    paint.painting = true;
    CHECK(bench.Tool().OnKeyEvent(key) && back() != editor::NoSkeletonItem);
    paint.painting = false;
    CHECK(bench.Tool().OnKeyEvent(key) && back() == editor::NoSkeletonItem);
    bench.Tool().Release();
    commands.Value()->Release();
}

} // namespace skeletal_mesh_view_tool_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
