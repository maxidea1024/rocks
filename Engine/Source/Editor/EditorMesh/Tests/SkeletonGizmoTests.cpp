#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/Skeleton/SkeletonBonePose.h"
#include "../Private/Skeleton/SkeletonGizmo.h"
#include "../Private/Viewport/MeshWire.h"
#include "SkeletalMeshViewTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Rotator.h>
#include <EditorViewport/EditorViewportGizmoGuideView.h>
#include <UiFramework/Application/Commands.h>

// 스킨 메시 viewport의 소켓과 본 gizmo 시험이다(Docs/Design/MeshEditor 17.8절 3·4, 17.13절 5):
// 대상과 틀, 모드, 끌기의 미리 보기와 기록 하나, Alt 복제, 끌기를 끊는 일들, 칠하기와의 입력
// 나누기.
namespace skeleton_gizmo_tests_file {

using namespace skeletal_mesh_view_test;
using editor::EditorViewportGizmoFrame;
using editor::EditorViewportGizmoMode;
using editor::EditorViewportGizmoPart;
using editor::EditorViewportPointer;

namespace {

constexpr SkeletonItemKind OnSkeleton = SkeletonItemKind::SkeletonSocket;
constexpr SkeletonItemKind OnMesh = SkeletonItemKind::MeshSocket;
constexpr double ValueTolerance = 1.0e-6;
// 돌아간 관절은 float 회전을 거친다.
constexpr double RotatedTolerance = 1.0e-4;
// 부위의 가운데가 원점에서 떨어진 거리다(gizmo 단위): 이동 축의 화살표, 크기 축의 머리, 회전 고리.
constexpr double TranslateHandle = 79.0;
constexpr double ScaleHandle = 82.0;
constexpr double RotateRing = 70.0;
// 크기가 두 배가 되는 끌기 거리(픽셀)다(UE AxisOffsetFromCenter 20 + AxisLength 62 × 1.5).
constexpr double ScalePixels = 20.0 + 62.0 * 1.5;

// 카메라가 위에서 내려다보는 직교라 메시 공간의 X·Y로 끈다. 소켓 "Back"은 (100, 0), "Grip"은
// (200, 0)에 있다.
struct GizmoBench : ViewBench {
    explicit GizmoBench(editor::ClothValueTool* paint = nullptr) noexcept
        : ViewBench(nullptr, paint, true, nullptr, true) {
        ready = ready && Draw();
        records = ready ? History().UndoCount() : 0;
    }

    editor::TransactionHistory& History() noexcept {
        return assets.scene.bodyDoc->History();
    }

    // 기록이 하나 늘었고 제목이 title인지다. 센 수를 새로 잡는다.
    bool Recorded(StringView title) noexcept {
        const bool added = History().UndoCount() == records + 1;
        records = History().UndoCount();
        return added && History().NextUndoTitle() == title;
    }

    bool Unchanged() noexcept {
        return History().UndoCount() == records && !History().IsOpen() &&
               !State().Preview().HasValue() && !Bones().IsPreviewing();
    }

    bool Undo() noexcept {
        const bool undone = assets.Undo();
        records = History().UndoCount();
        return undone;
    }

    bool Select(SkeletonItemKind kind, StringView name, EditorViewportGizmoMode mode) noexcept {
        const bool selected = Selection().SelectOne(assets.Ref(kind, name)).IsOk();
        if (editor::EditorViewportGizmoModes* const modes = Tool().GizmoModes()) {
            modes->SetMode(mode);
        }

        return selected && Draw() && Tool().Gizmo().Mode() == mode;
    }

    EditorViewportPointer At(const Vec3d& point) noexcept {
        EditorViewportPointer pointer;
        pointer.dpiScale = Viewport().View().DpiScale();
        pointer.pixel = PixelOf(point);
        return pointer;
    }

    // 고른 소켓의 틀에서 (x, y) 방향으로 units 떨어진 자리다.
    Vec3d HandlePoint(double x, double y, double units) noexcept {
        const EditorViewportGizmoFrame frame =
            Tool().Gizmo().Frame().ValueOr(EditorViewportGizmoFrame{});
        const double unit = editor::EditorViewportGizmoSizeCoefficient *
                            static_cast<double>(Viewport().View().DpiScale());
        return frame.origin + (frame.axisX * x + frame.axisY * y) * (units * unit);
    }

    // (x, y) 방향의 부위를 잡는다.
    bool Grab(double x, double y, double units, bool alt = false) noexcept {
        grabbed = HandlePoint(x, y, units);
        EditorViewportPointer pointer = At(grabbed);
        pointer.modifiers.alt = alt;
        return Tool().OnPress(pointer);
    }

    bool GrabX(bool alt = false) noexcept {
        return Grab(1.0, 0.0, TranslateHandle, alt);
    }

    // 잡은 자리에서 offset만큼 떨어진 곳으로 끈다.
    void Drag(const Vec3d& offset) noexcept {
        Tool().OnDrag(At(grabbed + offset));
    }

    void Drop(const Vec3d& offset) noexcept {
        Tool().OnRelease(At(grabbed + offset));
    }

    // 그 에셋의 소켓 name을 fn(소켓)으로 본다. 없으면 거짓이다.
    template <class Fn>
    bool Socket(SkeletonItemKind kind, StringView name, Fn&& fn) noexcept {
        const auto found = Window().Skeleton()->Editing()->ReadSocket(assets.Ref(kind, name));
        return found && fn(found.Value());
    }

    bool SocketAt(SkeletonItemKind kind, StringView name, const Vec3d& place) noexcept {
        return Socket(kind, name, [&place](const BoneSocket& socket) noexcept {
            return socket.relativeLocation.Equals(place, ValueTolerance);
        });
    }

    // 모델이 화면에 주는 자리다.
    bool ShownAt(SkeletonItemKind kind, StringView name, const Vec3d& place) noexcept {
        const uint32 item = assets.Find(State(), kind, name);
        return item != editor::NoSkeletonItem &&
               State().Model().Items()[item].place.location.Equals(place, ValueTolerance);
    }

    // 본에 더한 자세다. 시험 자세는 이것을 따르지 않으므로 gizmo의 틀은 제자리에 있다.
    editor::SkeletonBonePose& Bones() noexcept {
        return *Window().Skeleton()->BonePose();
    }

    Transform Posed(StringView bone) noexcept {
        return Bones().Find(assets.scene.Intern(bone));
    }

    bool MovedTo(StringView bone, const Vec3d& place) noexcept {
        return Posed(bone).translation.Equals(place, ValueTolerance);
    }

    Vec3d grabbed{};
    usize records = 0;
};

bool AtOrigin(const Optional<EditorViewportGizmoFrame>& frame, const Vec3d& origin) noexcept {
    return frame.HasValue() && frame.Value().origin.Equals(origin, ValueTolerance);
}

} // namespace

// 마지막에 고른 것이 소켓이나 본이면 그 자리에 그 회전으로 선다. 소켓 보기를 꺼도 보인다.
TEST(SkeletonGizmo_Frame) {
    GizmoBench bench;
    REQUIRE(bench.ready);
    const editor::SkeletonGizmo& gizmo = bench.Tool().Gizmo();
    CHECK(!gizmo.Frame().HasValue() && bench.out.Triangles(RenderDepthGroup::Foreground).IsEmpty());
    REQUIRE(bench.assets.Edit<Skeleton>(bench.assets.skeleton, [](Skeleton& value) noexcept {
        value.sockets[1].relativeLocation = Vec3d(0.0, 30.0, 0.0);
        value.sockets[1].relativeRotation = Rotator<double>(0.0, 90.0, 0.0);
        return true;
    }));
    REQUIRE(bench.Select(OnSkeleton, "Back", EditorViewportGizmoMode::Translate));
    const auto frame = gizmo.Frame();
    CHECK(AtOrigin(frame, Vec3d(100.0, 30.0, 0.0)));
    CHECK(frame.Value().axisX.Equals(Vec3d::UnitY(), ValueTolerance) &&
          frame.Value().axisY.Equals(-Vec3d::UnitX(), ValueTolerance));
    CHECK(!bench.Tool().AreSocketsShown() &&
          !bench.out.Triangles(RenderDepthGroup::Foreground).IsEmpty());

    const SkeletonItemRef order[] = {bench.assets.Ref(OnSkeleton, "Back"),
                                     bench.assets.Ref(OnMesh, "Grip"), bench.Bone("root"),
                                     bench.assets.Ref(SkeletonItemKind::VirtualBone, "VB hand")};
    const Vec3d places[] = {Vec3d(200.0, 0.0, 0.0), Vec3d()};
    for (const usize count : {usize{2}, usize{3}, usize{4}}) {
        Array<SkeletonItemRef> next(bench.assets.scene.allocator);
        REQUIRE(next.TryAppend(Span<const SkeletonItemRef>(order, count)));
        bench.Selection().Select(Move(next));
        REQUIRE(bench.Draw());
        // 가상 본에는 없다.
        CHECK(count < 4 ? AtOrigin(gizmo.Frame(), places[count - 2]) : !gizmo.Frame().HasValue());
    }

    CHECK(bench.out.Triangles(RenderDepthGroup::Foreground).IsEmpty() && !bench.GrabX());
}

// 처음 모드는 Rotate다. viewport의 모드 명령이 같은 값을 보고, 칠하는 동안에는 꺼진다.
TEST(SkeletonGizmo_Modes) {
    CountingPaint paint;
    GizmoBench bench(&paint);
    REQUIRE(bench.ready && bench.Viewport().Commands() != nullptr);
    const editor::SkeletonGizmo& gizmo = bench.Tool().Gizmo();
    const ui::CommandList& commands = *bench.Viewport().Commands();
    CHECK(!commands.IsEnabled(editor::EditorViewportCycleGizmoModeCommand) &&
          !gizmo.IsModeActive(EditorViewportGizmoMode::Rotate));
    REQUIRE(bench.Selection().SelectOne(bench.assets.Ref(OnMesh, "Grip")));
    CHECK(commands.IsChecked(editor::EditorViewportRotateModeCommand));
    for (const EditorViewportGizmoMode next :
         {EditorViewportGizmoMode::Scale, EditorViewportGizmoMode::Translate,
          EditorViewportGizmoMode::Rotate}) {
        CHECK(commands.Execute(editor::EditorViewportCycleGizmoModeCommand) &&
              gizmo.IsModeActive(next));
    }

    CHECK(commands.Execute(editor::EditorViewportTranslateModeCommand) &&
          commands.IsChecked(editor::EditorViewportTranslateModeCommand));
    paint.painting = true;
    CHECK(!commands.IsEnabled(editor::EditorViewportRotateModeCommand) &&
          !commands.IsEnabled(editor::EditorViewportCycleGizmoModeCommand));
    paint.painting = false;

    // 끄는 중에는 바꾸지 못한다.
    REQUIRE(bench.Draw() && bench.GrabX());
    CHECK(!commands.IsEnabled(editor::EditorViewportRotateModeCommand));
    bench.Drop({});
    CHECK(bench.Unchanged());
}

// 끄는 동안에는 화면만 바뀌고, 놓을 때 고른 소켓의 에셋에 기록 하나로 쓴다.
TEST(SkeletonGizmo_Translates) {
    GizmoBench bench;
    REQUIRE(bench.ready && bench.Select(OnMesh, "Grip", EditorViewportGizmoMode::Translate) &&
            bench.GrabX());
    CHECK(bench.Tool().Gizmo().IsDragging());
    bench.Drag(Vec3d(70.0, 3.0, 0.0));
    CHECK(bench.ShownAt(OnMesh, "Grip", Vec3d(70.0, 0.0, 0.0)) &&
          bench.SocketAt(OnMesh, "Grip", Vec3d()) && bench.History().UndoCount() == bench.records);
    REQUIRE(bench.Draw());
    CHECK(AtOrigin(bench.Tool().Gizmo().Frame(), Vec3d(270.0, 0.0, 0.0)) &&
          bench.Tool().Guide()->Guide().HasValue());
    bench.Drag(Vec3d(-15.0, 0.0, 0.0));
    bench.Drop(Vec3d(30.0, 7.0, 0.0));
    CHECK(!bench.Tool().Gizmo().IsDragging() && bench.Recorded("Translate Socket") &&
          bench.Unchanged());
    CHECK(bench.SocketAt(OnMesh, "Grip", Vec3d(30.0, 0.0, 0.0)) &&
          bench.ShownAt(OnMesh, "Grip", Vec3d(30.0, 0.0, 0.0)) &&
          bench.SocketAt(OnSkeleton, "Grip", Vec3d()));

    // 커서가 나가면 가이드도 사라진다.
    bench.Tool().OnHover(
        Optional<EditorViewportPointer>(bench.At(bench.HandlePoint(1.0, 0.0, TranslateHandle))));
    CHECK(bench.Tool().Gizmo().Hovered() == EditorViewportGizmoPart::TranslateX);
    bench.Tool().OnHover({});
    CHECK(bench.Tool().Gizmo().Hovered() == EditorViewportGizmoPart::None &&
          !bench.Tool().Guide()->Guide().HasValue());
    REQUIRE(bench.Undo());
    CHECK(bench.SocketAt(OnMesh, "Grip", Vec3d()));

    // 제자리에 놓으면 쓰지 않는다.
    REQUIRE(bench.Draw() && bench.GrabX());
    bench.Drag(Vec3d(20.0, 0.0, 0.0));
    bench.Drop({});
    CHECK(bench.Unchanged());
}

// 진짜 클릭이 gizmo에 닿으면 끌기가 되고 고르기는 요청하지 않는다.
TEST(SkeletonGizmo_TakesRoutedPress) {
    GizmoBench bench;
    REQUIRE(bench.ready && bench.Select(OnMesh, "Grip", EditorViewportGizmoMode::Translate));
    // 누를 자리로 소켓을 옮긴다. 이동 gizmo의 가운데 부위가 그 자리에 온다.
    const editor::EditorViewportView& view = bench.Viewport().View();
    const auto projection =
        editor::EditorViewportProjection::Make(view.Navigation().Camera(), view.PixelSize());
    const auto bounds = view.GetGeometry().WindowBounds();
    REQUIRE(projection.HasValue() && bounds);
    const Vec2 at = SectionClickAt - bounds.Value().min;
    const Vec3d spot = projection.Value().PixelToRay(Vec2d(at.x, at.y)).origin;
    REQUIRE(bench.assets.Edit<SkeletalMesh>(
        bench.assets.scene.body, [&spot](SkeletalMesh& mesh) noexcept {
            mesh.sockets[0].relativeLocation = Vec3d(spot.x - 200.0, spot.y, 0.0);
            return true;
        }));
    bench.records = bench.History().UndoCount();
    REQUIRE(bench.Draw());
    bench.Click();
    CHECK(!bench.Viewport().IsPickPending() && !bench.Tool().Gizmo().IsDragging() &&
          bench.Unchanged());
    const SkeletonItemRef grip[] = {bench.assets.Ref(OnMesh, "Grip")};
    CHECK(bench.Picked(grip));
}

// 스켈레톤의 소켓도 같은 길이고, 회전과 크기는 기록의 제목이 다르다.
TEST(SkeletonGizmo_RotatesAndScales) {
    GizmoBench bench;
    REQUIRE(bench.ready && bench.Select(OnSkeleton, "Back", EditorViewportGizmoMode::Rotate));
    // 고리 위의 45°에서 135°까지다.
    const double side = math::Sqrt(0.5);
    const Vec3d end = bench.HandlePoint(-side, side, RotateRing);
    REQUIRE(bench.Grab(side, side, RotateRing));
    bench.Drop(end - bench.grabbed);
    CHECK(bench.Recorded("Rotate Socket") &&
          bench.Socket(OnSkeleton, "Back", [](const BoneSocket& socket) noexcept {
              const Rotator<double>& rotation = socket.relativeRotation;
              return math::Abs(rotation.yaw - 90.0) <= ValueTolerance &&
                     math::Abs(rotation.pitch) <= ValueTolerance &&
                     math::Abs(rotation.roll) <= ValueTolerance &&
                     socket.relativeLocation.Equals(Vec3d(), ValueTolerance);
          }));
    REQUIRE(bench.Undo());

    REQUIRE(bench.Select(OnSkeleton, "Back", EditorViewportGizmoMode::Scale) &&
            bench.Grab(1.0, 0.0, ScaleHandle));
    const double pixels = ScalePixels * static_cast<double>(bench.Viewport().View().DpiScale());
    bench.Drop(Vec3d(pixels, 0.0, 0.0));
    CHECK(bench.Recorded("Scale Socket") &&
          bench.Socket(OnSkeleton, "Back", [](const BoneSocket& socket) noexcept {
              return socket.relativeScale.Equals(Vec3d(2.0, 1.0, 1.0), ValueTolerance);
          }));
}

// Alt 끌기는 놓을 때 복제하고 복제본을 고른다. 끄는 동안 원래 소켓도 제자리에 보인다.
TEST(SkeletonGizmo_AltDuplicates) {
    GizmoBench bench;
    REQUIRE(bench.ready && bench.Select(OnMesh, "Grip", EditorViewportGizmoMode::Translate));
    bench.Tool().SetSocketsShown(true);
    REQUIRE(bench.Draw() && bench.GrabX(true));
    bench.Drop({});
    CHECK(bench.Unchanged());

    REQUIRE(bench.GrabX(true));
    bench.Drag(Vec3d(30.0, 0.0, 0.0));
    REQUIRE(bench.Draw());
    const usize both = bench.Lines();
    editor::SkeletonSocketPreview alone = bench.State().Preview().ValueOr({});
    CHECK(alone.duplicate);
    alone.duplicate = false;
    REQUIRE(bench.State().PreviewSocket(alone) && bench.Draw());
    // 부모까지의 선, 마름모, 축 셋이 더 있다.
    CHECK(both == bench.Lines() + 1 + editor::MeshWireSocketLines + 3);
    bench.Drop(Vec3d(50.0, 0.0, 0.0));
    CHECK(bench.Recorded("Translate Socket") && bench.SocketAt(OnMesh, "Grip", Vec3d()) &&
          bench.SocketAt(OnMesh, "Grip_0", Vec3d(50.0, 0.0, 0.0)));
    const SkeletonItemRef copy[] = {bench.assets.Ref(OnMesh, "Grip_0")};
    CHECK(bench.Picked(copy));
    REQUIRE(bench.Undo());
    CHECK(bench.assets.Find(bench.State(), OnMesh, "Grip_0") == editor::NoSkeletonItem);

    // 회전 부위의 Alt는 뜻이 없다.
    REQUIRE(bench.Select(OnMesh, "Grip", EditorViewportGizmoMode::Rotate));
    const double side = math::Sqrt(0.5);
    const Vec3d end = bench.HandlePoint(-side, side, RotateRing);
    REQUIRE(bench.Grab(side, side, RotateRing, true));
    bench.Drop(end - bench.grabbed);
    CHECK(bench.Recorded("Rotate Socket") &&
          bench.assets.Find(bench.State(), OnMesh, "Grip_0") == editor::NoSkeletonItem);
}

// 끄는 중에 다른 쪽이 에셋을 고치면 그 편집을 지키고 끌기를 끝낸다.
TEST(SkeletonGizmo_StopsWhenDocumentChanges) {
    for (const bool moved : {false, true}) {
        GizmoBench bench;
        REQUIRE(bench.ready && bench.Select(OnMesh, "Grip", EditorViewportGizmoMode::Translate) &&
                bench.GrabX());
        if (moved) {
            bench.Drag(Vec3d(10.0, 0.0, 0.0));
        }

        REQUIRE(bench.assets.Edit<SkeletalMesh>(
            bench.assets.scene.body, [](SkeletalMesh& mesh) noexcept {
                mesh.sockets[0].relativeLocation = Vec3d(1.0, 2.0, 3.0);
                return true;
            }));
        bench.records = bench.History().UndoCount();
        bench.Drag(Vec3d(20.0, 0.0, 0.0));
        CHECK(!bench.Tool().Gizmo().IsDragging());
        bench.Drop(Vec3d(30.0, 0.0, 0.0));
        CHECK(bench.Unchanged() && bench.SocketAt(OnMesh, "Grip", Vec3d(1.0, 2.0, 3.0)) &&
              bench.ShownAt(OnMesh, "Grip", Vec3d(1.0, 2.0, 3.0)));
    }
}

// 화면의 LOD나 소켓 거르기만 바뀌면 끌기는 이어진다.
TEST(SkeletonGizmo_KeepsDragWhenViewChanges) {
    GizmoBench bench;
    REQUIRE(bench.ready && bench.Select(OnMesh, "Grip", EditorViewportGizmoMode::Translate) &&
            bench.GrabX());
    bench.Drag(Vec3d(10.0, 0.0, 0.0));
    const Name root[] = {bench.assets.scene.Intern("root")};
    REQUIRE(bench.State().SetLodBones(root, root));
    bench.State().SetSocketFilter(editor::SkeletonSocketFilter::Mesh);
    CHECK(bench.Tool().Gizmo().IsDragging() && bench.State().Preview().HasValue());
    bench.Drop(Vec3d(20.0, 0.0, 0.0));
    CHECK(bench.Recorded("Translate Socket") &&
          bench.SocketAt(OnMesh, "Grip", Vec3d(20.0, 0.0, 0.0)));

    // 거르기에 걸러진 소켓에는 gizmo가 없으므로 모드 명령도 꺼진다.
    CHECK(bench.Tool().Gizmo().CanCycleMode());
    bench.State().SetSocketFilter(editor::SkeletonSocketFilter::Skeleton);
    CHECK(!bench.Tool().Gizmo().CanCycleMode() &&
          !bench.Tool().Gizmo().IsModeActive(EditorViewportGizmoMode::Translate));
}

// 마우스를 잃거나 창을 놓으면 그때까지의 값으로 끝난다. 쓰지 못하면 알리고 에셋의 자리로 돌아온다.
TEST(SkeletonGizmo_Ends) {
    for (const bool released : {false, true}) {
        GizmoBench bench;
        REQUIRE(bench.ready && bench.Select(OnMesh, "Grip", EditorViewportGizmoMode::Translate) &&
                bench.GrabX());
        bench.Drag(Vec3d(10.0, 0.0, 0.0));
        if (released) {
            bench.Tool().Release();
        } else {
            bench.Tool().OnPressLost();
        }

        CHECK(!bench.Tool().Gizmo().IsDragging() && bench.Recorded("Translate Socket") &&
              bench.SocketAt(OnMesh, "Grip", Vec3d(10.0, 0.0, 0.0)));
    }

    GizmoBench bench;
    REQUIRE(bench.ready && bench.Select(OnMesh, "Grip", EditorViewportGizmoMode::Translate) &&
            bench.GrabX());
    bench.Drag(Vec3d(10.0, 0.0, 0.0));
    bench.assets.scene.bodyDoc->SetReadOnly(true);
    WarningCapture warnings;
    bench.Drop(Vec3d(20.0, 0.0, 0.0));
    CHECK(warnings.Take() > 0u && bench.Unchanged() && bench.ShownAt(OnMesh, "Grip", Vec3d()) &&
          bench.SocketAt(OnMesh, "Grip", Vec3d()));
    // 고칠 수 없으면 잡히지 않는다.
    REQUIRE(bench.Draw());
    CHECK(!bench.GrabX());
    bench.assets.scene.bodyDoc->SetReadOnly(false);
}

// 칠하는 동안의 누름은 칠하기의 것이다. gizmo가 받은 누름은 그 사이 칠하기를 켜도 뗄 때까지 gizmo의
// 것이다.
TEST(SkeletonGizmo_SharesInputWithPaint) {
    CountingPaint paint;
    GizmoBench bench(&paint);
    REQUIRE(bench.ready && bench.Select(OnMesh, "Grip", EditorViewportGizmoMode::Translate));
    paint.painting = true;
    REQUIRE(bench.Draw());
    CHECK(bench.out.Triangles(RenderDepthGroup::Foreground).IsEmpty());
    CHECK(bench.GrabX() && paint.downs == 1u && !bench.Tool().Gizmo().IsDragging());
    bench.Drag(Vec3d(10.0, 0.0, 0.0));
    bench.Drop(Vec3d(10.0, 0.0, 0.0));
    CHECK(paint.drags == 1u && paint.ups == 1u && bench.Unchanged());

    paint.painting = false;
    REQUIRE(bench.Draw() && bench.GrabX());
    CHECK(paint.downs == 1u);
    const input::InputEvent press = input::InputEvent::KeyDown(input::Key::Delete);
    const ui::KeyEvent remove{.input = press, .chord = {.key = input::Key::Delete}};
    CHECK(bench.Tool().OnKeyEvent(remove) &&
          bench.assets.Find(bench.State(), OnMesh, "Grip") != editor::NoSkeletonItem);
    bench.Tool().OnOtherButtonDown(editor::EditorViewportButton::Right);
    paint.painting = true;
    bench.Drag(Vec3d(10.0, 0.0, 0.0));
    bench.Drop(Vec3d(20.0, 0.0, 0.0));
    CHECK(paint.others == 0u && paint.drags == 1u && paint.ups == 1u &&
          bench.Recorded("Translate Socket") &&
          bench.SocketAt(OnMesh, "Grip", Vec3d(20.0, 0.0, 0.0)));
}

// 그리는 메시가 없으면 gizmo도 없고, 고른 것이 바뀌면 가리킨 부위를 비운다.
TEST(SkeletonGizmo_NeedsDrawnMesh) {
    GizmoBench bench;
    REQUIRE(bench.ready && bench.Select(OnMesh, "Grip", EditorViewportGizmoMode::Translate));
    bench.Tool().OnHover(
        Optional<EditorViewportPointer>(bench.At(bench.HandlePoint(1.0, 0.0, TranslateHandle))));
    CHECK(bench.Tool().Gizmo().Hovered() == EditorViewportGizmoPart::TranslateX);
    REQUIRE(bench.Selection().SelectOne(bench.assets.Ref(OnSkeleton, "Back")));
    CHECK(bench.Tool().Gizmo().Hovered() == EditorViewportGizmoPart::None);

    REQUIRE(bench.Draw());
    const Vec3d handle = bench.HandlePoint(1.0, 0.0, TranslateHandle);
    const Optional<SkeletonPoseKey> key = bench.pose.key;
    bench.pose.key = {};
    REQUIRE(bench.Draw());
    CHECK(bench.out.IsEmpty() && !bench.Tool().OnPress(bench.At(handle)));
    bench.pose.key = key;
    REQUIRE(bench.Draw());
    CHECK(bench.Tool().OnPress(bench.At(handle)));
    bench.Tool().OnPressLost();
    CHECK(bench.Unchanged());
}

// 본을 끄는 동안에는 본의 자세만 바뀌고 놓을 때 기록 하나를 남긴다. 다음 끌기는 그 자세에서
// 이어진다. 제자리에 놓으면 기록이 없다.
TEST(SkeletonGizmo_TranslatesBone) {
    GizmoBench bench;
    REQUIRE(bench.ready &&
            bench.Select(SkeletonItemKind::Bone, "spine", EditorViewportGizmoMode::Translate) &&
            bench.GrabX());
    bench.Drag(Vec3d(70.0, 3.0, 0.0));
    CHECK(bench.Tool().Gizmo().IsDragging() && bench.Bones().IsPreviewing() &&
          bench.MovedTo("spine", Vec3d(70.0, 0.0, 0.0)) &&
          bench.History().UndoCount() == bench.records);
    REQUIRE(bench.Draw());
    CHECK(bench.Tool().Guide()->Guide().HasValue());
    bench.Drop(Vec3d(30.0, 7.0, 0.0));
    CHECK(bench.Recorded("Translate Bone") && bench.Unchanged() &&
          bench.MovedTo("spine", Vec3d(30.0, 0.0, 0.0)));

    // Alt의 복제는 소켓에만 있다.
    REQUIRE(bench.Draw() && bench.GrabX(true));
    bench.Drop(Vec3d(5.0, 0.0, 0.0));
    CHECK(bench.Recorded("Translate Bone") && bench.MovedTo("spine", Vec3d(35.0, 0.0, 0.0)));
    REQUIRE(bench.Undo());
    CHECK(bench.MovedTo("spine", Vec3d(30.0, 0.0, 0.0)));

    REQUIRE(bench.GrabX());
    bench.Drag(Vec3d(20.0, 0.0, 0.0));
    bench.Drop({});
    CHECK(bench.Unchanged() && bench.MovedTo("spine", Vec3d(30.0, 0.0, 0.0)));
}

// 여럿을 골랐어도 마지막 본만 돌고 커진다.
TEST(SkeletonGizmo_RotatesAndScalesBone) {
    GizmoBench bench;
    REQUIRE(bench.ready);
    const SkeletonItemRef two[] = {bench.Bone("spine"), bench.Bone("hand")};
    Array<SkeletonItemRef> items(bench.assets.scene.allocator);
    REQUIRE(items.TryAppend(two));
    bench.Selection().Select(Move(items));
    bench.Tool().GizmoModes()->SetMode(EditorViewportGizmoMode::Rotate);
    REQUIRE(bench.Draw());
    const double side = math::Sqrt(0.5);
    const Vec3d end = bench.HandlePoint(-side, side, RotateRing);
    REQUIRE(bench.Grab(side, side, RotateRing));
    bench.Drop(end - bench.grabbed);
    CHECK(bench.Recorded("Rotate Bone") && bench.Bones().Offsets().Size() == 1u &&
          AngularDistance(bench.Posed("hand").rotation,
                          Rotator<double>(0.0, 90.0, 0.0).ToQuaternion()) <= ValueTolerance &&
          bench.MovedTo("hand", Vec3d()));
    REQUIRE(bench.Undo());

    bench.Tool().GizmoModes()->SetMode(EditorViewportGizmoMode::Scale);
    REQUIRE(bench.Draw() && bench.Grab(1.0, 0.0, ScaleHandle));
    const double pixels = ScalePixels * static_cast<double>(bench.Viewport().View().DpiScale());
    bench.Drop(Vec3d(pixels, 0.0, 0.0));
    CHECK(bench.Recorded("Scale Bone") &&
          bench.Posed("hand").scale.Equals(Vec3d(2.0, 1.0, 1.0), ValueTolerance) &&
          bench.Bones().Offsets().Size() == 1u);
}

// 자세는 에셋이 아니라서 고칠 수 없는 메시에서도 잡힌다. 이 LOD가 평가하지 않는 본에는 gizmo가
// 없다.
TEST(SkeletonGizmo_BoneNeedsOnlyPose) {
    GizmoBench bench;
    REQUIRE(bench.ready);
    bench.assets.scene.bodyDoc->SetReadOnly(true);
    REQUIRE(bench.Select(SkeletonItemKind::Bone, "hand", EditorViewportGizmoMode::Translate) &&
            bench.GrabX());
    bench.Drop(Vec3d(12.0, 0.0, 0.0));
    CHECK(bench.Recorded("Translate Bone") && bench.MovedTo("hand", Vec3d(12.0, 0.0, 0.0)));
    bench.assets.scene.bodyDoc->SetReadOnly(false);

    bench.pose.joints[HandJoint].evaluated = false;
    REQUIRE(bench.Draw());
    CHECK(!bench.Tool().Gizmo().Frame().HasValue() && !bench.Tool().Gizmo().CanCycleMode() &&
          !bench.GrabX());
}

// 본의 이동은 자세를 더하지 않은 그 본의 공간에서 잰다. 그 공간은 잡을 때의 것이라 끄는 동안
// 미리보기가 움직여도 값이 튀지 않는다.
TEST(SkeletonGizmo_BoneDragKeepsStartSpace) {
    GizmoBench bench;
    REQUIRE(bench.ready);
    Quat& rotation = bench.pose.joints[SpineJoint].rotation;
    rotation = Quat::FromUnitAxisAngle(Vec3::UnitZ(), math::DegreesToRadians(90.0f));
    REQUIRE(bench.Draw() &&
            bench.Select(SkeletonItemKind::Bone, "spine", EditorViewportGizmoMode::Translate) &&
            bench.GrabX());
    // 본의 X는 메시 공간의 Y다.
    bench.Drag(Vec3d(0.0, 30.0, 0.0));
    CHECK(bench.Posed("spine").translation.Equals(Vec3d(30.0, 0.0, 0.0), RotatedTolerance));
    rotation = Quat::Identity();
    REQUIRE(bench.Draw());
    bench.Drop(Vec3d(0.0, 40.0, 0.0));
    CHECK(bench.Recorded("Translate Bone") &&
          bench.Posed("spine").translation.Equals(Vec3d(40.0, 0.0, 0.0), RotatedTolerance));
}

// 끄는 중에 에셋이 바뀌거나 실행 취소가 적용되면 끌기를 버린다. 마우스를 잃으면 그때까지의 값으로
// 끝난다.
TEST(SkeletonGizmo_BoneDragInterrupted) {
    // 잡기만 하고 움직이지 않은 때에도 그사이 바뀐 자세를 시작할 때의 값으로 덮어쓰지 않는다.
    for (const bool undoes : {false, true}) {
        GizmoBench bench;
        REQUIRE(bench.ready &&
                bench.Select(SkeletonItemKind::Bone, "spine", EditorViewportGizmoMode::Translate) &&
                bench.GrabX());
        bench.Drop(Vec3d(10.0, 0.0, 0.0));
        REQUIRE(bench.Recorded("Translate Bone") && bench.Draw() && bench.GrabX());
        REQUIRE(undoes ? bench.Undo() : bench.Bones().ResetAll().IsOk());
        bench.records = bench.History().UndoCount();
        bench.Drag(Vec3d(20.0, 0.0, 0.0));
        CHECK(!bench.Tool().Gizmo().IsDragging());
        bench.Drop(Vec3d(20.0, 0.0, 0.0));
        CHECK(bench.Unchanged() && bench.MovedTo("spine", Vec3d()));
    }

    for (const bool undoes : {false, true}) {
        GizmoBench bench;
        REQUIRE(bench.ready &&
                bench.Select(SkeletonItemKind::Bone, "spine", EditorViewportGizmoMode::Translate) &&
                bench.GrabX());
        bench.Drop(Vec3d(10.0, 0.0, 0.0));
        REQUIRE(bench.Recorded("Translate Bone") && bench.Draw() && bench.GrabX());
        bench.Drag(Vec3d(20.0, 0.0, 0.0));
        REQUIRE(bench.MovedTo("spine", Vec3d(30.0, 0.0, 0.0)));
        if (undoes) {
            REQUIRE(bench.Undo());
        } else {
            REQUIRE(bench.assets.Edit<SkeletalMesh>(
                bench.assets.scene.body, [](SkeletalMesh& mesh) noexcept {
                    mesh.sockets[0].relativeLocation = Vec3d(1.0, 2.0, 3.0);
                    return true;
                }));
            bench.records = bench.History().UndoCount();
        }

        bench.Drag(Vec3d(25.0, 0.0, 0.0));
        CHECK(!bench.Tool().Gizmo().IsDragging());
        bench.Drop(Vec3d(30.0, 0.0, 0.0));
        CHECK(bench.Unchanged() && bench.MovedTo("spine", Vec3d(undoes ? 0.0 : 10.0, 0.0, 0.0)));
    }

    GizmoBench bench;
    REQUIRE(bench.ready &&
            bench.Select(SkeletonItemKind::Bone, "spine", EditorViewportGizmoMode::Translate) &&
            bench.GrabX());
    bench.Drag(Vec3d(10.0, 0.0, 0.0));
    bench.Tool().OnPressLost();
    CHECK(!bench.Tool().Gizmo().IsDragging() && bench.Recorded("Translate Bone") &&
          bench.MovedTo("spine", Vec3d(10.0, 0.0, 0.0)));
}

} // namespace skeleton_gizmo_tests_file

#endif
