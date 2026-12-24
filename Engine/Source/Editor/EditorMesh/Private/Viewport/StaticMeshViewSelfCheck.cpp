#include "StaticMeshViewSelfCheck.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Collision/MeshCollisionTools.h"
#include "../EditorMeshLog.h"
#include "../MeshEditorWindow.h"
#include "../Preview/MeshPreview.h"
#include "../Sockets/MeshSocketEditing.h"
#include "../Sockets/MeshSocketTools.h"
#include "../Sockets/SocketViewState.h"
#include "PreviewMeshReader.h"
#include "StaticMeshViewTool.h"

#include <Base/InitializerList.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Optional.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringView.h>
#include <EditorBackend/AssetEditing/RecordedEdit.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorFramework/Shell/PanelSelfCheckContext.h>
#include <EditorViewport/EditorPreviewViewport.h>
#include <EditorViewport/EditorViewportGizmo.h>
#include <EditorViewport/EditorViewportProjection.h>
#include <EditorViewport/EditorViewportView.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <Mesh/StaticMesh/StaticMesh.h>
#include <Object/ObjectRegistry.h>
#include <ToolElements/ToolBars/ToolBarComboButton.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::editor {

namespace static_mesh_view_self_check_file {

namespace {

constexpr StringView GizmoCaptureName = "StaticMeshViewportGizmo.ppm";
constexpr StringView ShapesCaptureName = "StaticMeshViewportShapes.ppm";
constexpr StringView ShowMenuCaptureName = "StaticMeshViewportShowMenu.ppm";
constexpr StringView UvCaptureName = "StaticMeshViewportUv.ppm";
constexpr StringView CheckSocketName = "SelfTestSocket";
constexpr StringView LodComboText = "LOD Auto";
// 클릭의 답이 와야 하는 프레임 수다. 답은 readback 몇 프레임 뒤에 온다.
constexpr uint32 AnswerFrames = 60;
// 이동 축의 화살표가 원점에서 떨어진 거리(gizmo 단위)와, 그것을 끄는 거리(픽셀)다.
constexpr double ArrowUnits = 79.0;
constexpr double DragPixels = 40.0;

bool ExpectView(bool condition, StringView what, bool& passed) noexcept {
    if (!condition) {
        Log::Error(LogEditorMesh, "Static mesh viewport self check failed: {Check}", what);
        passed = false;
    }

    return condition;
}

// 요소는 다음 장면 프레임에 실리고 그 프레임의 그림은 한 번 더 그린 뒤에 보인다.
bool DrawScene(const PanelSelfCheckContext& context) noexcept {
    return context.drawFrames.Execute() && context.drawFrames.Execute();
}

// place에 소켓을, center에 반지름 radius인 구를 더한다.
Result<void> AddShapes(const StaticMeshViewSelfCheckArgs& args, const Vec3d& place,
                       const Vec3d& center, double radius) noexcept {
    ObjectRegistry& registry = args.history.Registry();
    NamePool* const names = registry.Names();
    if (names == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    const auto add = [&]() noexcept -> Result<void> {
        auto borrowed = registry.ResolveForWrite<StaticMesh>(args.history.Access(), args.mesh);
        if (!borrowed) {
            return Result<void>::Failure(borrowed.Error());
        }

        auto resolved = borrowed.Value().Get();
        auto name = names->TryIntern(CheckSocketName);
        if (!resolved || !name) {
            return Result<void>::Failure(!resolved ? resolved.Error() : name.Error());
        }

        StaticMesh& mesh = *resolved.Value();
        MeshSocket socket(mesh.sockets.GetAllocator());
        socket.name = name.Value();
        socket.relativeLocation = place;
        CollisionSphere sphere;
        sphere.center = center;
        sphere.radius = static_cast<float>(radius);
        auto added = mesh.sockets.TryPushBack(Move(socket));
        return added ? mesh.simpleCollision.spheres.TryPushBack(sphere) : Move(added);
    };
    return EditRecorded(args.history, args.packages, "Show Shapes",
                        Span<const ObjectHandle>(&args.mesh, 1), RecordedWrite::CreateLambda(add));
}

bool ShowsText(const ui::Element& root, StringView text) noexcept {
    const auto* label = ui::ElementCast<ui::TextLabel>(&root);
    if (label != nullptr && label->GetText() == text) {
        return true;
    }

    for (usize index = 0; index < root.ChildCount(); ++index) {
        if (const ui::Element* child = root.ChildAt(index);
            child != nullptr && ShowsText(*child, text)) {
            return true;
        }
    }

    return false;
}

// 툴바의 차례로 LOD 콤보 바로 앞의 콤보, 곧 Show 단추를 찾는다. previous는 마지막에 지나간
// 콤보다. LOD 콤보에 닿으면 참이다.
bool FindShowCombo(ui::Element& root, ui::ToolBarComboButton*& previous) noexcept {
    if (auto* combo = ui::ElementCast<ui::ToolBarComboButton>(&root); combo != nullptr) {
        if (ShowsText(*combo, LodComboText)) {
            return true;
        }

        previous = combo;
        return false;
    }

    for (usize index = 0; index < root.ChildCount(); ++index) {
        if (ui::Element* child = root.ChildAt(index);
            child != nullptr && FindShowCombo(*child, previous)) {
            return true;
        }
    }

    return false;
}

Optional<EditorViewportProjection> ProjectionOf(const EditorPreviewViewport& viewport) noexcept {
    return EditorViewportProjection::Make(viewport.View().Navigation().Camera(),
                                          viewport.View().PixelSize());
}

// viewport의 픽셀 pixel에 왼쪽 단추의 마우스 이벤트를 보낸다.
bool SendPointer(const EditorPreviewViewport& viewport, ui::PointerEventType type,
                 const Vec2d& pixel) noexcept {
    const EditorViewportView& view = viewport.View();
    ui::Application* const app = ui::Application::Find(view);
    const auto bounds = view.GetGeometry().WindowBounds();
    if (app == nullptr || !bounds) {
        return false;
    }

    const Vec2 size = bounds.Value().max - bounds.Value().min;
    const Vec2 at =
        bounds.Value().min + Vec2(static_cast<float>(pixel.x / view.PixelSize().x) * size.x,
                                  static_cast<float>(pixel.y / view.PixelSize().y) * size.y);
    return app->RoutePointer({.type = type, .position = at, .button = input::MouseButton::Left})
        .IsOk();
}

// point가 보이는 자리를 왼쪽 단추로 누르고 답이 올 때까지 프레임을 돌린다.
bool ClickAt(const EditorPreviewViewport& viewport, const Vec3d& point,
             const PanelSelfCheckContext& context) noexcept {
    const Optional<EditorViewportProjection> projection = ProjectionOf(viewport);
    const Optional<Vec2d> pixel =
        projection.HasValue() ? projection.Value().WorldToPixel(point) : Optional<Vec2d>();
    if (!pixel.HasValue() || !SendPointer(viewport, ui::PointerEventType::Down, pixel.Value()) ||
        !SendPointer(viewport, ui::PointerEventType::Up, pixel.Value())) {
        return false;
    }

    for (uint32 frame = 0; frame < AnswerFrames && viewport.IsPickPending(); ++frame) {
        if (!context.drawFrames.Execute()) {
            break;
        }
    }

    return !viewport.IsPickPending();
}

// 카메라에 앞을 보이는 삼각형의 첫 변 가운데다. 변 고르기는 메시에 가렸는지는 보지 않는다.
Optional<Vec3d> VisibleEdgeMiddle(const MeshDrawGeometry& geometry,
                                  const EditorViewportProjection& projection) noexcept {
    for (usize at = 0; at + 3 <= geometry.triangles.Size(); at += 3) {
        const Vec3d a(geometry.positions[geometry.triangles[at]]);
        const Vec3d b(geometry.positions[geometry.triangles[at + 1]]);
        const Vec3d c(geometry.positions[geometry.triangles[at + 2]]);
        if (Dot(Cross(b - a, c - a), a - projection.ViewLocation()) > 0.0) {
            return (a + b) * 0.5;
        }
    }

    return {};
}

// 고른 소켓의 gizmo를 캡처하고, 화면에서 가장 긴 축을 끌어 소켓을 옮긴 뒤 실행 취소한다. 화살표나
// 끌 자리가 화면 밖인 축은 누를 수 없으니 뺀다.
bool CheckGizmo(const EditorPreviewViewport& viewport, StaticMeshViewTool& tool,
                TransactionHistory& history, const PanelSelfCheckContext& context) noexcept {
    bool passed = true;
    ExpectView(DrawScene(context) && context.capture.Execute(GizmoCaptureName),
               "the capture of the gizmo is written", passed);
    const Optional<EditorViewportProjection> projection = ProjectionOf(viewport);
    const Optional<EditorViewportGizmoFrame> frame = tool.Gizmo().Frame();
    if (!ExpectView(projection.HasValue() && frame.HasValue(), "the socket has a gizmo", passed)) {
        return false;
    }

    const Vec3d origin = frame.Value().origin;
    const double arrow = ArrowUnits * EditorViewportGizmoSizeCoefficient *
                         static_cast<double>(viewport.View().DpiScale()) *
                         projection.Value().WorldPerPixel(origin);
    const Vec2d center = projection.Value().WorldToPixel(origin).ValueOr(Vec2d());
    const auto size = viewport.View().PixelSize();
    const auto inside = [&size](const Vec2d& pixel) noexcept {
        return pixel.x > 0.0 && pixel.y > 0.0 && pixel.x < size.x && pixel.y < size.y;
    };
    Vec2d grabbed = center;
    Vec2d target = center;
    for (const Vec3d& axis : {frame.Value().axisX, frame.Value().axisY, frame.Value().axisZ}) {
        const Vec2d tip = projection.Value().WorldToPixel(origin + axis * arrow).ValueOr(center);
        const double length = (tip - center).Length();
        if (length <= (grabbed - center).Length()) {
            continue;
        }

        const Vec2d end = tip + (tip - center) * (DragPixels / length);
        if (inside(tip) && inside(end)) {
            grabbed = tip;
            target = end;
        }
    }

    if (!ExpectView(grabbed != center, "the gizmo has a visible axis", passed)) {
        return false;
    }

    const usize records = history.UndoCount();
    ExpectView(
        SendPointer(viewport, ui::PointerEventType::Down, grabbed) && tool.Gizmo().IsDragging() &&
            SendPointer(viewport, ui::PointerEventType::Move, target) &&
            context.drawFrames.Execute() &&
            SendPointer(viewport, ui::PointerEventType::Up, target) && !tool.Gizmo().IsDragging(),
        "the gizmo takes a drag", passed);
    const Optional<EditorViewportGizmoFrame> moved = tool.Gizmo().Frame();
    ExpectView(moved.HasValue() && (moved.Value().origin - origin).Length() > 0.0 &&
                   history.UndoCount() == records + 1,
               "the drag moves the socket", passed);
    ExpectView(history.UndoCount() == records + 1 && history.Undo().IsOk(),
               "the drag can be undone", passed);
    const Optional<EditorViewportGizmoFrame> restored = tool.Gizmo().Frame();
    ExpectView(restored.HasValue() && restored.Value().origin == origin,
               "undo returns the socket to its place", passed);
    return passed;
}

// UV 채널 0을 펴고 변 하나를 눌러 고른 화면을 캡처한다.
bool CheckUvAndEdge(const EditorPreviewViewport& viewport, const PreviewMeshReader& reader,
                    StaticMeshViewTool& tool, Allocator& allocator,
                    const PanelSelfCheckContext& context) noexcept {
    bool passed = true;
    MeshDrawGeometry geometry(allocator);
    const Optional<EditorViewportProjection> projection = ProjectionOf(viewport);
    const Optional<Vec3d> middle = reader.ReadGeometry(geometry) && projection.HasValue()
                                       ? VisibleEdgeMiddle(geometry, projection.Value())
                                       : Optional<Vec3d>();
    if (!ExpectView(middle.HasValue(), "the mesh has a visible edge", passed)) {
        return false;
    }

    tool.Views().SetUvChannel(Optional<uint32>(0));
    ExpectView(ClickAt(viewport, middle.Value(), context) && !tool.SelectedEdges().IsEmpty(),
               "a click selects an edge", passed);
    ExpectView(DrawScene(context) && !tool.Overlay()->UvEdges().IsEmpty() &&
                   !tool.Overlay()->SelectedUvEdges().IsEmpty() &&
                   context.capture.Execute(UvCaptureName),
               "the capture of the UV channel is written", passed);
    tool.Views().SetUvChannel({});
    return passed;
}

} // namespace

} // namespace static_mesh_view_self_check_file

using namespace static_mesh_view_self_check_file;

bool CheckStaticMeshView(const StaticMeshViewSelfCheckArgs& args,
                         const PanelSelfCheckContext& context) noexcept {
    if (!context.drawFrames.IsBound() || !context.capture.IsBound()) {
        return true;
    }

    MeshEditorWindow& window = args.window;
    StaticMeshViewTool* const tool = window.ViewTool();
    bool passed = true;
    if (!ExpectView(tool != nullptr && tool->HasCollision() && window.Sockets() != nullptr &&
                        window.Preview() != nullptr,
                    "the window has a viewport tool", passed)) {
        return false;
    }

    const PreviewMeshReader reader(*window.Preview());
    const EditorPreviewViewport& viewport = *window.Preview()->Viewport();
    const Optional<MeshDrawInfo> info = reader.Info();
    if (!ExpectView(info.HasValue() && !tool->Overlay()->Lines().IsEmpty(),
                    "the viewport shows the mesh statistics", passed)) {
        return false;
    }

    SocketViewState& sockets = window.Sockets()->Editing().State();
    const usize untouched = args.history.UndoCount();
    const auto socket = static_cast<uint32>(sockets.Entries().Size());
    const Box<double>& bounds = info.Value().bounds;
    const Vec3d place = bounds.Center() + Vec3d(0.0, 0.0, bounds.HalfExtents().z);
    ExpectView(AddShapes(args, place, bounds.Center(), info.Value().boundsRadius).IsOk(),
               "the mesh gets a socket and a sphere", passed);
    tool->Views().Toggle(StaticMeshView::Normals);
    tool->ToggleCollision();
    ExpectView(DrawScene(context) && !tool->Overlay()->Sockets().IsEmpty() &&
                   context.capture.Execute(ShapesCaptureName),
               "the capture of the shapes is written", passed);
    // 마름모의 위 꼭짓점에서 선 넷이 만난다.
    ExpectView(ClickAt(viewport, place + Vec3d(0.0, 0.0, MeshWireSocketSize), context) &&
                   sockets.IsSelected(socket),
               "a click selects the socket", passed);
    passed = CheckGizmo(viewport, *tool, args.history, context) && passed;
    sockets.Clear();
    tool->ToggleCollision();
    tool->Views().Toggle(StaticMeshView::Normals);
    tool->Views().Toggle(StaticMeshView::Sockets);
    passed = CheckUvAndEdge(viewport, reader, *tool, sockets.GetAllocator(), context) && passed;
    tool->Views().Toggle(StaticMeshView::Sockets);

    // 툴바는 viewport 안에 있다.
    ui::ToolBarComboButton* show = nullptr;
    if (ExpectView(FindShowCombo(*window.Viewport(), show) && show != nullptr &&
                       show->Open().IsOk() && context.drawFrames.Execute() && show->IsOpen(),
                   "the Show menu opens", passed)) {
        ExpectView(context.capture.Execute(ShowMenuCaptureName),
                   "the capture of the Show menu is written", passed);
        // 그리는 동안 툴바가 다시 지어질 수 있어 콤보를 다시 찾는다.
        show = nullptr;
        if (FindShowCombo(*window.Viewport(), show) && show != nullptr) {
            show->Close();
        }
    }

    while (args.history.UndoCount() > untouched && args.history.Undo().IsOk()) {
    }

    ExpectView(args.history.UndoCount() == untouched && context.drawFrames.Execute(),
               "the mesh returns to its content", passed);
    return passed;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
