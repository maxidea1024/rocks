#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "StaticMeshViewTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <EditorViewport/EditorViewportGizmoGuideView.h>

// 정적 메시 viewport의 gizmo 시험이다(Docs/Design/MeshEditor 16.7절): 대상과 틀, 모드, 끌기의 값과
// 실행 취소, Alt 복제, 끌기를 끊는 일들.
namespace static_mesh_gizmo_tests_file {

using namespace static_mesh_view_test;
using editor::EditorViewportGizmoFrame;
using editor::EditorViewportGizmoMode;
using editor::EditorViewportGizmoPart;
using editor::EditorViewportPointer;
using editor::EditorViewportProjection;

namespace {

constexpr uint32 Muzzle = 0;
constexpr uint32 Grip = 1;
constexpr double ValueTolerance = 1.0e-6;
// 부위의 가운데가 원점에서 떨어진 거리다(gizmo 단위): 이동 축의 화살표, 크기 축의 머리, 회전 고리.
constexpr double TranslateHandle = 79.0;
constexpr double ScaleHandle = 82.0;
constexpr double RotateRing = 70.0;
// 크기가 두 배가 되는 끌기 거리(픽셀)다(UE AxisOffsetFromCenter 20 + AxisLength 62 × 1.5).
constexpr double ScalePixels = 20.0 + 62.0 * 1.5;

constexpr StringView SimpleCollisionField = "simpleCollision";
constexpr CollisionShapeRef SphereShape{.kind = SimpleCollisionShapeKind::Sphere, .index = 0};
constexpr CollisionShapeRef BoxShape{.kind = SimpleCollisionShapeKind::Box, .index = 0};

// gizmo를 잡고 끄는 시험대다. 카메라가 위에서 내려다보는 직교라 메시 공간의 X·Y로 끈다.
struct GizmoBench : ViewBench {
    GizmoBench() noexcept {
        ready = ready && Draw();
        records = ready ? UndoCount() : 0;
    }

    editor::StaticMeshGizmo& Gizmo() noexcept {
        return tool.Gizmo();
    }

    usize UndoCount() noexcept {
        return scene.boxDoc->History().UndoCount();
    }

    // 기록이 하나 늘었고 제목이 title인지다. 센 수를 새로 잡는다.
    bool Recorded(StringView title) noexcept {
        const bool added = UndoCount() == records + 1;
        records = UndoCount();
        return added && scene.boxDoc->History().NextUndoTitle() == title;
    }

    bool Unchanged() noexcept {
        return UndoCount() == records && !scene.boxDoc->History().IsOpen();
    }

    bool Undo() noexcept {
        const bool undone = scene.commands.Undo(scene.Header(scene.boxDoc)).IsSuccess();
        records = UndoCount();
        return undone;
    }

    bool SelectSockets(Span<const uint32> sockets) noexcept {
        Array<uint32> next(scene.allocator);
        const bool copied = next.TryAppend(sockets).IsOk();
        Sockets().Select(Move(next));
        return copied && Draw();
    }

    bool SelectShapes(Span<const CollisionShapeRef> shapes) noexcept {
        Array<CollisionShapeRef> next(scene.allocator);
        const bool copied = next.TryAppend(shapes).IsOk();
        collision.Select(Move(next));
        return copied && Draw();
    }

    EditorViewportPointer At(const Vec3d& point) noexcept {
        const editor::EditorViewportView& view = Viewport().View();
        const auto projection =
            EditorViewportProjection::Make(view.Navigation().Camera(), view.PixelSize());
        EditorViewportPointer pointer;
        pointer.dpiScale = view.DpiScale();
        if (projection.HasValue()) {
            pointer.pixel = projection.Value().WorldToPixel(point).ValueOr(Vec2d());
        }

        return pointer;
    }

    // 고른 것의 틀에서 (x, y) 방향으로 units 떨어진 자리다.
    Vec3d HandlePoint(double x, double y, double units) noexcept {
        const EditorViewportGizmoFrame frame = Gizmo().Frame().ValueOr(EditorViewportGizmoFrame{});
        const double unit = editor::EditorViewportGizmoSizeCoefficient *
                            static_cast<double>(Viewport().View().DpiScale());
        return frame.origin + (frame.axisX * x + frame.axisY * y) * (units * unit);
    }

    // (x, y) 방향의 부위를 잡는다.
    bool Grab(double x, double y, double units, bool alt = false) noexcept {
        grabbed = HandlePoint(x, y, units);
        EditorViewportPointer pointer = At(grabbed);
        pointer.modifiers.alt = alt;
        return tool.OnPress(pointer);
    }

    bool GrabX(bool alt = false) noexcept {
        return Grab(1.0, 0.0, TranslateHandle, alt);
    }

    // 잡은 자리에서 offset만큼 떨어진 곳으로 끈다.
    void Drag(const Vec3d& offset) noexcept {
        tool.OnDrag(At(grabbed + offset));
    }

    void Drop(const Vec3d& offset) noexcept {
        tool.OnRelease(At(grabbed + offset));
    }

    // 소켓 index를 fn(소켓)으로 본다.
    template <class Fn>
    bool Socket(uint32 index, Fn&& fn) noexcept {
        return scene.ReadBox([&](const StaticMesh& value) noexcept {
            return index < value.sockets.Size() && fn(value.sockets[index]);
        });
    }

    bool SocketAt(uint32 index, const Vec3d& place) noexcept {
        return Socket(index, [&place](const MeshSocket& socket) noexcept {
            return socket.relativeLocation.Equals(place, ValueTolerance);
        });
    }

    bool SocketYaw(uint32 index, double yaw) noexcept {
        return Socket(index, [yaw](const MeshSocket& socket) noexcept {
            const Rotator<double>& rotation = socket.relativeRotation;
            return math::Abs(rotation.yaw - yaw) <= ValueTolerance &&
                   math::Abs(rotation.pitch) <= ValueTolerance &&
                   math::Abs(rotation.roll) <= ValueTolerance;
        });
    }

    bool HasSockets(usize count) noexcept {
        return scene.ReadBox(
            [count](const StaticMesh& value) noexcept { return value.sockets.Size() == count; });
    }

    // 상자 0을 fn(상자)으로 본다.
    template <class Fn>
    bool Box(Fn&& fn) noexcept {
        return scene.ReadBox(
            [&](const StaticMesh& value) noexcept { return fn(value.simpleCollision.boxes[0]); });
    }

    bool HasSpheres(usize count) noexcept {
        return scene.ReadBox([count](const StaticMesh& value) noexcept {
            return value.simpleCollision.spheres.Size() == count;
        });
    }

    bool SphereAt(uint32 index, const Vec3d& place) noexcept {
        return scene.ReadBox([&](const StaticMesh& value) noexcept {
            return index < value.simpleCollision.spheres.Size() &&
                   value.simpleCollision.spheres[index].center.Equals(place, ValueTolerance);
        });
    }

    // 소켓 Muzzle의 yaw를 바꾼다. 기록 수를 새로 잡는다.
    bool TurnMuzzle(double yaw) noexcept {
        const bool turned =
            scene.EditBox(mesh_socket_test::SocketFieldsOfMesh, [yaw](StaticMesh& value) noexcept {
                value.sockets[Muzzle].relativeRotation.yaw = yaw;
            });
        records = UndoCount();
        return turned && Draw();
    }

    Vec3d grabbed{};
    usize records = 0;
};

bool AtOrigin(const Optional<EditorViewportGizmoFrame>& frame, const Vec3d& origin) noexcept {
    return frame.HasValue() && frame.Value().origin.Equals(origin, ValueTolerance);
}

} // namespace

// 소켓은 처음 고른 것, 형상은 마지막으로 고른 것에 선다. 축은 그것의 회전이고 소켓이 먼저다.
TEST(StaticMeshGizmo_Frame) {
    GizmoBench bench;
    REQUIRE(bench.ready);
    CHECK(!bench.Gizmo().Frame().HasValue());
    CHECK(bench.out.Triangles(RenderDepthGroup::Foreground).IsEmpty());

    const CollisionShapeRef shapes[] = {SphereShape, BoxShape};
    REQUIRE(bench.scene.EditBox(
        Span<const StringView>(&SimpleCollisionField, 1), [](StaticMesh& mesh) noexcept {
            mesh.simpleCollision.boxes[0].rotation = Rotator<double>(0.0, 90.0, 0.0);
        }));
    REQUIRE(bench.SelectShapes(shapes));
    const auto box = bench.Gizmo().Frame();
    CHECK(AtOrigin(box, Vec3d(0.0, 400.0, 0.0)));
    CHECK(box.Value().axisX.Equals(Vec3d::UnitY(), ValueTolerance) &&
          box.Value().axisY.Equals(-Vec3d::UnitX(), ValueTolerance) &&
          box.Value().axisZ.Equals(Vec3d::UnitZ(), ValueTolerance));
    CHECK(!bench.out.Triangles(RenderDepthGroup::Foreground).IsEmpty());

    REQUIRE(bench.TurnMuzzle(90.0));
    const uint32 both[] = {Grip, Muzzle};
    REQUIRE(bench.SelectSockets(both));
    CHECK(AtOrigin(bench.Gizmo().Frame(), Vec3d(20.0, 0.0, 0.0)));
    const uint32 turned[] = {Muzzle, Grip};
    REQUIRE(bench.SelectSockets(turned));
    const auto socket = bench.Gizmo().Frame();
    CHECK(AtOrigin(socket, Vec3d(10.0, 0.0, 0.0)));
    CHECK(socket.Value().axisX.Equals(Vec3d::UnitY(), ValueTolerance));

    // 소켓 보기를 꺼도 남고, 고른 것이 없으면 사라진다.
    bench.tool.Views().Toggle(StaticMeshView::Sockets);
    REQUIRE(bench.Draw());
    CHECK(!bench.out.Triangles(RenderDepthGroup::Foreground).IsEmpty());
    bench.Sockets().Clear();
    bench.collision.SetShown(false);
    REQUIRE(bench.Draw());
    CHECK(!bench.Gizmo().Frame().HasValue() && bench.out.IsEmpty());
}

// 진짜 클릭이 gizmo에 닿으면 끌기가 되고 고르기는 요청하지 않는다. 형상을 고르면 Select가
// Translate로 바뀐다.
TEST(StaticMeshGizmo_TakesRoutedPress) {
    GizmoBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.SelectShapes(Span<const CollisionShapeRef>(&SphereShape, 1)));
    // 구를 누를 자리로 옮긴다. 이동 gizmo의 가운데 부위가 그 자리에 온다.
    const Optional<Vec3d> spot = bench.Spot();
    REQUIRE(spot.HasValue());
    const Vec3d place(spot.Value().x, spot.Value().y, 0.0);
    REQUIRE(bench.scene.EditBox(
        Span<const StringView>(&SimpleCollisionField, 1),
        [&place](StaticMesh& mesh) noexcept { mesh.simpleCollision.spheres[0].center = place; }));
    bench.records = bench.UndoCount();
    REQUIRE(bench.Draw());
    bench.Click();
    CHECK(!bench.Viewport().IsPickPending() && !bench.Gizmo().IsDragging());
    CHECK(bench.Unchanged() && bench.collision.IsSelected(SphereShape));

    bench.Gizmo().SetMode(EditorViewportGizmoMode::Select);
    bench.Click();
    CHECK(bench.Viewport().IsPickPending());
    bench.Gizmo().OnShapePicked();
    CHECK(bench.Gizmo().Mode() == EditorViewportGizmoMode::Translate);
}

// 고른 것이 바뀌면 가리킨 부위를 비운다(gizmo가 옮겨 갔다).
TEST(StaticMeshGizmo_HoverFollowsSelection) {
    GizmoBench bench;
    REQUIRE(bench.ready && bench.SelectShapes(Span<const CollisionShapeRef>(&BoxShape, 1)));
    bench.tool.OnHover(
        Optional<EditorViewportPointer>(bench.At(bench.HandlePoint(1.0, 0.0, TranslateHandle))));
    CHECK(bench.Gizmo().Hovered() == EditorViewportGizmoPart::TranslateX);
    REQUIRE(bench.SelectShapes(Span<const CollisionShapeRef>(&SphereShape, 1)));
    CHECK(bench.Gizmo().Hovered() == EditorViewportGizmoPart::None);
}

// 그리는 메시가 없으면 gizmo도 없고 잡히지 않는다.
TEST(StaticMeshGizmo_NeedsDrawnMesh) {
    GizmoBench bench;
    const uint32 grip[] = {Grip};
    REQUIRE(bench.ready && bench.SelectSockets(grip));
    const Optional<MeshDrawInfo> info = bench.mesh.info;
    bench.mesh.info = {};
    REQUIRE(bench.Draw());
    CHECK(bench.out.IsEmpty() && !bench.GrabX());
    bench.mesh.info = info;
    REQUIRE(bench.Draw());
    CHECK(bench.GrabX());
    bench.Drop({});
    CHECK(bench.Unchanged());
}

// 고른 것에 따라 켜지는 모드가 다르고, 소켓을 고르면 쓸 수 없는 모드에서 벗어난다. 명령이 같은 값을
// 본다.
TEST(StaticMeshGizmo_Modes) {
    constexpr EditorViewportGizmoMode Modes[] = {
        EditorViewportGizmoMode::Select, EditorViewportGizmoMode::Translate,
        EditorViewportGizmoMode::Rotate, EditorViewportGizmoMode::Scale};
    GizmoBench bench;
    REQUIRE(bench.ready && bench.Viewport().Commands() != nullptr);
    editor::StaticMeshGizmo& gizmo = bench.Gizmo();
    const ui::CommandList& commands = *bench.Viewport().Commands();
    for (const EditorViewportGizmoMode mode : Modes) {
        CHECK(!gizmo.IsModeActive(mode) && !gizmo.CanSetMode(mode));
    }

    CHECK(!gizmo.CanCycleMode() &&
          !commands.IsEnabled(editor::EditorViewportCycleGizmoModeCommand));
    REQUIRE(bench.SelectShapes(Span<const CollisionShapeRef>(&BoxShape, 1)));
    CHECK(gizmo.IsModeActive(EditorViewportGizmoMode::Translate));
    for (const EditorViewportGizmoMode mode : Modes) {
        CHECK(gizmo.CanSetMode(mode));
    }

    // 순환은 Translate → Rotate → Scale → Translate다.
    for (const EditorViewportGizmoMode next :
         {EditorViewportGizmoMode::Rotate, EditorViewportGizmoMode::Scale,
          EditorViewportGizmoMode::Translate}) {
        CHECK(commands.Execute(editor::EditorViewportCycleGizmoModeCommand) &&
              gizmo.IsModeActive(next));
    }

    CHECK(commands.Execute(editor::EditorViewportScaleModeCommand) &&
          commands.IsChecked(editor::EditorViewportScaleModeCommand) &&
          !commands.IsChecked(editor::EditorViewportTranslateModeCommand));
    const uint32 grip[] = {Grip};
    REQUIRE(bench.SelectSockets(grip));
    CHECK(gizmo.IsModeActive(EditorViewportGizmoMode::Translate) &&
          !gizmo.CanSetMode(EditorViewportGizmoMode::Scale) &&
          !commands.IsEnabled(editor::EditorViewportScaleModeCommand));
    gizmo.CycleMode();
    CHECK(gizmo.IsModeActive(EditorViewportGizmoMode::Rotate));
    gizmo.CycleMode();
    CHECK(gizmo.IsModeActive(EditorViewportGizmoMode::Translate));

    // Select에는 gizmo가 없다. 다른 소켓을 고르면 Translate로 돌아온다.
    gizmo.SetMode(EditorViewportGizmoMode::Select);
    REQUIRE(bench.Draw());
    CHECK(bench.out.Triangles(RenderDepthGroup::Foreground).IsEmpty() && !bench.GrabX());
    const uint32 muzzle[] = {Muzzle};
    REQUIRE(bench.SelectSockets(muzzle));
    CHECK(gizmo.IsModeActive(EditorViewportGizmoMode::Translate));

    // 끄는 중에는 바꾸지 못한다.
    REQUIRE(bench.GrabX());
    CHECK(!gizmo.CanCycleMode() && !gizmo.CanSetMode(EditorViewportGizmoMode::Rotate) &&
          !commands.IsEnabled(editor::EditorViewportRotateModeCommand));
    bench.Drop({});
}

// 고른 것이 모두 같은 양을 옮겨 가고, 여러 걸음이 실행 취소 하나다.
TEST(StaticMeshGizmo_TranslatesSockets) {
    GizmoBench bench;
    const uint32 both[] = {Grip, Muzzle};
    REQUIRE(bench.ready && bench.SelectSockets(both) && bench.GrabX());
    CHECK(bench.Gizmo().IsDragging());
    bench.Drag(Vec3d(70.0, 3.0, 0.0));
    CHECK(bench.SocketAt(Grip, Vec3d(90.0, 0.0, 0.0)) &&
          bench.SocketAt(Muzzle, Vec3d(80.0, 0.0, 0.0)));
    CHECK(bench.tool.Guide()->Guide().HasValue() && bench.scene.boxDoc->History().IsOpen());
    bench.Drag(Vec3d(-15.0, 0.0, 0.0));
    bench.Drop(Vec3d(30.0, 7.0, 0.0));
    CHECK(!bench.Gizmo().IsDragging() && bench.Recorded("Translate Socket"));
    CHECK(bench.SocketAt(Grip, Vec3d(50.0, 0.0, 0.0)) &&
          bench.SocketAt(Muzzle, Vec3d(40.0, 0.0, 0.0)) &&
          bench.SocketAt(2, Vec3d(20.0, 5.0, 0.0)));

    // 놓은 자리의 부위가 밝아지고, 커서가 나가면 가이드도 사라진다.
    bench.tool.OnHover(
        Optional<EditorViewportPointer>(bench.At(bench.HandlePoint(1.0, 0.0, 79.0))));
    CHECK(bench.Gizmo().Hovered() == EditorViewportGizmoPart::TranslateX);
    bench.tool.OnHover({});
    CHECK(bench.Gizmo().Hovered() == EditorViewportGizmoPart::None &&
          !bench.tool.Guide()->Guide().HasValue());

    REQUIRE(bench.Undo());
    CHECK(bench.SocketAt(Grip, Vec3d(20.0, 0.0, 0.0)) &&
          bench.SocketAt(Muzzle, Vec3d(10.0, 0.0, 0.0)));
}

// 회전은 고른 것마다 제자리에서 돈다. 각은 시작한 각에 이어진다.
TEST(StaticMeshGizmo_RotatesSockets) {
    GizmoBench bench;
    const uint32 both[] = {Muzzle, Grip};
    REQUIRE(bench.ready && bench.TurnMuzzle(350.0) && bench.SelectSockets(both));
    bench.Gizmo().SetMode(EditorViewportGizmoMode::Rotate);
    REQUIRE(bench.Draw());
    // 고리 위의 45°에서 135°까지다.
    const double side = math::Sqrt(0.5);
    const Vec3d end = bench.HandlePoint(-side, side, RotateRing);
    REQUIRE(bench.Grab(side, side, RotateRing));
    bench.Drag(end - bench.grabbed);
    bench.Drop(end - bench.grabbed);
    CHECK(bench.Recorded("Rotate Socket"));
    CHECK(bench.SocketYaw(Muzzle, 440.0) && bench.SocketYaw(Grip, 90.0));
    CHECK(bench.SocketAt(Muzzle, Vec3d(10.0, 0.0, 0.0)) &&
          bench.SocketAt(Grip, Vec3d(20.0, 0.0, 0.0)));
    REQUIRE(bench.Undo());
    CHECK(bench.SocketYaw(Muzzle, 350.0) && bench.SocketYaw(Grip, 0.0));
}

TEST(StaticMeshGizmo_MovesAndTurnsShapes) {
    GizmoBench bench;
    const CollisionShapeRef shapes[] = {SphereShape, BoxShape};
    REQUIRE(bench.ready && bench.SelectShapes(shapes) && bench.GrabX());
    bench.Drop(Vec3d(-40.0, 0.0, 0.0));
    CHECK(bench.Recorded("Translate Collision"));
    CHECK(bench.SphereAt(0, Vec3d(260.0, 0.0, 0.0)) && bench.Box([](const CollisionBox& box) {
        return box.center.Equals(Vec3d(-40.0, 400.0, 0.0), ValueTolerance);
    }));

    bench.Gizmo().SetMode(EditorViewportGizmoMode::Rotate);
    REQUIRE(bench.Draw());
    const double side = math::Sqrt(0.5);
    const Vec3d end = bench.HandlePoint(-side, side, RotateRing);
    REQUIRE(bench.Grab(side, side, RotateRing));
    bench.Drop(end - bench.grabbed);
    CHECK(bench.Recorded("Rotate Collision"));
    CHECK(bench.Box([](const CollisionBox& box) {
        return math::Abs(box.rotation.yaw - 90.0) <= ValueTolerance &&
               box.center.Equals(Vec3d(-40.0, 400.0, 0.0), ValueTolerance);
    }));
    REQUIRE(bench.Undo() && bench.Undo());
    CHECK(bench.SphereAt(0, Vec3d(300.0, 0.0, 0.0)) && bench.Box([](const CollisionBox& box) {
        return box.center == Vec3d(0.0, 400.0, 0.0) && box.rotation == Rotator<double>();
    }));
}

// 구만 돌리면 바꿀 것이 없어 기록이 남지 않는다.
TEST(StaticMeshGizmo_TurningSphereChangesNothing) {
    GizmoBench bench;
    REQUIRE(bench.ready && bench.SelectShapes(Span<const CollisionShapeRef>(&SphereShape, 1)));
    bench.Gizmo().SetMode(EditorViewportGizmoMode::Rotate);
    REQUIRE(bench.Draw());
    const double side = math::Sqrt(0.5);
    const Vec3d end = bench.HandlePoint(-side, side, RotateRing);
    REQUIRE(bench.Grab(side, side, RotateRing));
    bench.Drag(end - bench.grabbed);
    CHECK(bench.Gizmo().IsDragging());
    bench.Drop(end - bench.grabbed);
    CHECK(bench.Unchanged() && bench.SphereAt(0, Vec3d(300.0, 0.0, 0.0)));
}

// 여러 형상의 크기는 같은 배율로 함께 바뀌고 기록은 하나다.
TEST(StaticMeshGizmo_ScalesShapesTogether) {
    GizmoBench bench;
    const CollisionShapeRef shapes[] = {SphereShape, BoxShape};
    REQUIRE(bench.ready && bench.SelectShapes(shapes));
    bench.Gizmo().SetMode(EditorViewportGizmoMode::Scale);
    REQUIRE(bench.Draw() && bench.Grab(1.0, 0.0, ScaleHandle));
    const double perPixel = bench.Viewport().View().Navigation().Camera().OrthoUnitsPerPixel();
    bench.Drop(Vec3d(ScalePixels * perPixel, 0.0, 0.0));
    CHECK(bench.Recorded("Scale Collision"));
    CHECK(bench.Box([](const CollisionBox& box) { return box.size.x > 100.0; }));
    CHECK(bench.scene.ReadBox([](const StaticMesh& mesh) noexcept {
        return mesh.simpleCollision.spheres[0].radius > 25.0f;
    }));
    REQUIRE(bench.Undo());
    CHECK(bench.Box([](const CollisionBox& box) { return box.size == Vec3d(20.0, 40.0, 60.0); }));
    CHECK(bench.scene.ReadBox([](const StaticMesh& mesh) noexcept {
        return mesh.simpleCollision.spheres[0].radius == 25.0f;
    }));
}

// 크기는 경계 구 반지름(60)에 견준 배율이고, 하한에 닿았다 돌아와도 시작한 크기에서 셈한다.
TEST(StaticMeshGizmo_ScalesShape) {
    GizmoBench bench;
    REQUIRE(bench.ready && bench.SelectShapes(Span<const CollisionShapeRef>(&BoxShape, 1)));
    bench.Gizmo().SetMode(EditorViewportGizmoMode::Scale);
    REQUIRE(bench.Draw() && bench.Grab(1.0, 0.0, ScaleHandle));
    const double perPixel = bench.Viewport().View().Navigation().Camera().OrthoUnitsPerPixel();
    const Vec3d twice(ScalePixels * perPixel, 0.0, 0.0);
    bench.Drag(twice * -9.0);
    CHECK(bench.Box([](const CollisionBox& box) {
        return box.size.x > 0.0 && box.size.x < 1.0 && box.size.y == 40.0 && box.size.z == 60.0;
    }));
    bench.Drag(twice);
    bench.Drop(twice);
    CHECK(bench.Recorded("Scale Collision"));
    CHECK(bench.Box([](const CollisionBox& box) {
        return box.size.Equals(Vec3d(140.0, 40.0, 60.0), 1.0e-3) &&
               box.center == Vec3d(0.0, 400.0, 0.0);
    }));
    REQUIRE(bench.Undo());
    CHECK(bench.Box([](const CollisionBox& box) { return box.size == Vec3d(20.0, 40.0, 60.0); }));
}

// 움직이지 않은 누름은 기록이 없다. 읽기 전용이면 보이지만 잡히지 않는다.
TEST(StaticMeshGizmo_PressWithoutEdit) {
    GizmoBench bench;
    const uint32 grip[] = {Grip};
    REQUIRE(bench.ready && bench.SelectSockets(grip) && bench.GrabX());
    bench.Drag({});
    bench.Drop({});
    CHECK(bench.Unchanged());
    // 부위가 아닌 자리의 누름은 카메라의 것이다.
    CHECK(!bench.Grab(-1.0, 0.0, TranslateHandle) && bench.Unchanged());

    bench.scene.boxDoc->SetReadOnly(true);
    REQUIRE(bench.Draw());
    CHECK(!bench.out.Triangles(RenderDepthGroup::Foreground).IsEmpty() && !bench.GrabX());
    bench.tool.OnHover(Optional<EditorViewportPointer>(bench.At(bench.grabbed)));
    CHECK(bench.Gizmo().Hovered() == EditorViewportGizmoPart::None && bench.Unchanged());
    bench.scene.boxDoc->SetReadOnly(false);
}

// 끄는 동안의 키는 버린다. 놓으면 다시 편집 명령이 받는다.
TEST(StaticMeshGizmo_SwallowsKeysWhileDragging) {
    GizmoBench bench;
    const uint32 grip[] = {Grip};
    REQUIRE(bench.ready && bench.SelectSockets(grip) && bench.GrabX());
    const ui::KeyEvent remove{.input = input::InputEvent::KeyDown(input::Key::Delete),
                              .chord = {.key = input::Key::Delete}};
    CHECK(bench.tool.OnKeyEvent(remove) && bench.deletes == 0u);
    bench.Drop({});
    CHECK(bench.tool.OnKeyEvent(remove) && bench.deletes == 1u);
}

// 끄는 중에 다른 쪽이 메시를 고치면 그 편집을 지키고 끌기를 끝낸다.
TEST(StaticMeshGizmo_StopsWhenDocumentChanges) {
    for (const bool moved : {false, true}) {
        GizmoBench bench;
        const uint32 grip[] = {Grip};
        REQUIRE(bench.ready && bench.SelectSockets(grip) && bench.GrabX());
        if (moved) {
            bench.Drag(Vec3d(10.0, 0.0, 0.0));
        }

        REQUIRE(bench.scene.EditBox(mesh_socket_test::SocketFieldsOfMesh,
                                    [](StaticMesh& mesh) noexcept {
                                        mesh.sockets[Grip].relativeLocation = Vec3d(1.0, 2.0, 3.0);
                                    }));
        bench.Drag(Vec3d(20.0, 0.0, 0.0));
        CHECK(!bench.Gizmo().IsDragging() && !bench.scene.boxDoc->History().IsOpen());
        bench.Drop(Vec3d(30.0, 0.0, 0.0));
        CHECK(bench.SocketAt(Grip, Vec3d(1.0, 2.0, 3.0)));
    }
}

// 쓰지 못하면 한 번 알리고 모두 되돌린다. 복제하던 중이면 앞에 고른 것을 다시 고른다.
TEST(StaticMeshGizmo_RevertsWhenWriteFails) {
    for (const bool alt : {false, true}) {
        GizmoBench bench;
        const uint32 grip[] = {Grip};
        REQUIRE(bench.ready && bench.SelectSockets(grip) && bench.GrabX(alt));
        bench.Drag(Vec3d(10.0, 0.0, 0.0));
        CHECK(bench.HasSockets(alt ? 4 : 3));
        WarningCapture warnings;
        bench.scene.boxDoc->SetReadOnly(true);
        bench.Drag(Vec3d(20.0, 0.0, 0.0));
        const uint32 warned = warnings.Take();
        CHECK(warned > 0u && !bench.Gizmo().IsDragging());
        bench.Drag(Vec3d(25.0, 0.0, 0.0));
        bench.Drop(Vec3d(30.0, 0.0, 0.0));
        CHECK(warnings.Take() == 0u);
        bench.scene.boxDoc->SetReadOnly(false);
        CHECK(bench.Unchanged() && bench.HasSockets(3) &&
              bench.SocketAt(Grip, Vec3d(20.0, 0.0, 0.0)));
        CHECK(editor::SameSockets(bench.Sockets().Selected(), grip));
    }
}

// 복제한 형상을 되돌리면 앞에 고른 형상을 다시 고른다.
TEST(StaticMeshGizmo_RevertReselectsShapes) {
    GizmoBench bench;
    REQUIRE(bench.ready && bench.SelectShapes(Span<const CollisionShapeRef>(&SphereShape, 1)) &&
            bench.GrabX(true));
    bench.Drag(Vec3d(-10.0, 0.0, 0.0));
    REQUIRE(bench.HasSpheres(2) && !bench.collision.IsSelected(SphereShape));
    bench.scene.boxDoc->SetReadOnly(true);
    bench.Drag(Vec3d(-20.0, 0.0, 0.0));
    bench.scene.boxDoc->SetReadOnly(false);
    CHECK(!bench.Gizmo().IsDragging() && bench.Unchanged() && bench.HasSpheres(1));
    CHECK(bench.collision.Selected().Size() == 1u && bench.collision.IsSelected(SphereShape));
}

// 마우스를 잃거나 창을 놓으면 그때까지의 값으로 끝난다.
TEST(StaticMeshGizmo_KeepsValueWhenInterrupted) {
    for (const bool released : {false, true}) {
        GizmoBench bench;
        const uint32 grip[] = {Grip};
        REQUIRE(bench.ready && bench.SelectSockets(grip) && bench.GrabX());
        bench.Drag(Vec3d(10.0, 0.0, 0.0));
        if (released) {
            bench.tool.Release();
        } else {
            bench.tool.OnPressLost();
        }

        CHECK(!bench.Gizmo().IsDragging() && bench.Recorded("Translate Socket"));
        CHECK(bench.SocketAt(Grip, Vec3d(30.0, 0.0, 0.0)) && bench.Unchanged());
    }
}

// Alt 끌기는 처음 움직일 때 복제하고 복제한 것을 옮긴다. 실행 취소 하나가 둘 다 되돌린다.
TEST(StaticMeshGizmo_AltDuplicatesSockets) {
    GizmoBench bench;
    const uint32 both[] = {Grip, Muzzle};
    REQUIRE(bench.ready && bench.SelectSockets(both) && bench.GrabX(true));
    bench.Drop({});
    CHECK(bench.Unchanged() && bench.HasSockets(3));

    REQUIRE(bench.GrabX(true));
    bench.Drag(Vec3d(30.0, 0.0, 0.0));
    bench.Drag(Vec3d(60.0, 0.0, 0.0));
    CHECK(bench.HasSockets(5));
    bench.Drop(Vec3d(50.0, 0.0, 0.0));
    CHECK(bench.Recorded("Translate Socket") && bench.HasSockets(5));
    const uint32 copies[] = {4, 3};
    CHECK(editor::SameSockets(bench.Sockets().Selected(), copies));
    CHECK(bench.SocketAt(Muzzle, Vec3d(10.0, 0.0, 0.0)) &&
          bench.SocketAt(Grip, Vec3d(20.0, 0.0, 0.0)) && bench.SocketAt(3, Vec3d(60.0, 0.0, 0.0)) &&
          bench.SocketAt(4, Vec3d(70.0, 0.0, 0.0)));
    REQUIRE(bench.Undo());
    CHECK(bench.HasSockets(3) && bench.SocketAt(Grip, Vec3d(20.0, 0.0, 0.0)));
}

// 형상도 같다. 회전 부위의 Alt는 뜻이 없다.
TEST(StaticMeshGizmo_AltDuplicatesShapes) {
    GizmoBench bench;
    REQUIRE(bench.ready && bench.SelectShapes(Span<const CollisionShapeRef>(&SphereShape, 1)) &&
            bench.GrabX(true));
    bench.Drag(Vec3d(-10.0, 0.0, 0.0));
    bench.Drop(Vec3d(-80.0, 0.0, 0.0));
    CHECK(bench.Recorded("Translate Collision") && bench.HasSpheres(2));
    CHECK(bench.SphereAt(0, Vec3d(300.0, 0.0, 0.0)) && bench.SphereAt(1, Vec3d(220.0, 0.0, 0.0)));
    CHECK(bench.collision.Selected().Size() == 1u &&
          bench.collision.IsSelected({.kind = SimpleCollisionShapeKind::Sphere, .index = 1}));
    REQUIRE(bench.Undo());
    CHECK(bench.HasSpheres(1));

    REQUIRE(bench.SelectShapes(Span<const CollisionShapeRef>(&BoxShape, 1)));
    bench.Gizmo().SetMode(EditorViewportGizmoMode::Rotate);
    const double side = math::Sqrt(0.5);
    REQUIRE(bench.Draw());
    const Vec3d end = bench.HandlePoint(-side, side, RotateRing);
    REQUIRE(bench.Grab(side, side, RotateRing, true));
    bench.Drop(end - bench.grabbed);
    CHECK(bench.Recorded("Rotate Collision"));
    CHECK(bench.scene.ReadBox(
        [](const StaticMesh& mesh) noexcept { return mesh.simpleCollision.boxes.Size() == 1u; }));
}

} // namespace static_mesh_gizmo_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
