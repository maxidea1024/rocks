#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "StaticMeshViewTool.h"

#include "../Collision/CollisionViewState.h"
#include "../Collision/MeshCollisionEditing.h"
#include "../EditorMeshLog.h"
#include "../Preview/MeshPreviewState.h"
#include "../Sockets/MeshSocketEditing.h"
#include "../Sockets/SocketPose.h"
#include "../Sockets/SocketViewState.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorFramework/Rendering/SceneViewElements.h>
#include <EditorViewport/EditorPreviewViewport.h>
#include <EditorViewport/EditorViewportGizmo.h>
#include <EditorViewport/EditorViewportGizmoGuideView.h>
#include <EditorViewport/EditorViewportProjection.h>
#include <EditorViewport/EditorViewportView.h>
#include <EditorViewport/PickedElement.h>
#include <MeshTools/LightmapUvTexels.h>
#include <Object/ObjectRegistry.h>
#include <RenderData/RenderSimpleElements.h>
#include <UiCore/KeyEvent.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Layout/Overlay.h>
#include <UiFramework/Text/TextShaper.h>
#include <WorldIntegration/Meshes/MeshLodSelection.h>

namespace rocks::editor {

namespace static_mesh_view_tool_file {

namespace {

using render::RenderDepthGroup;
using render::RenderSimpleColor;

// UE StaticMeshEditorViewportClient.cpp의 색이다.
constexpr uint32 SimpleSelectedColor = RenderSimpleColor(20, 220, 20);
constexpr uint32 SimpleColor = RenderSimpleColor(0, 125, 0);
constexpr uint32 ComplexColor = RenderSimpleColor(0, 0, 125);
constexpr uint32 SocketSelectedColor = RenderSimpleColor(255, 220, 220);
constexpr uint32 SocketColor = RenderSimpleColor(255, 128, 128);
constexpr uint32 EdgeColor = RenderSimpleColor(255, 255, 0);
constexpr uint32 NormalColor = RenderSimpleColor(0, 255, 0);
constexpr uint32 TangentColor = RenderSimpleColor(255, 0, 0);
constexpr uint32 BinormalColor = RenderSimpleColor(0, 0, 255);
constexpr uint32 VertexColor = RenderSimpleColor(0, 255, 0);
constexpr uint32 BoundsColor = RenderSimpleColor(72, 72, 255);
constexpr uint32 SphereColor = RenderSimpleColor(255, 255, 0);

// 법선·접선·종법선의 길이, 정점 상자의 반 크기, 소켓을 맞출 때의 여유다(cm).
constexpr double BasisLength = 5.0;
constexpr double VertexHalfSize = 2.0;
constexpr double SocketFocusMargin = 30.0;
constexpr usize BoxLines = 12;
constexpr double ScreenSizeSteps = 1000.0;

// 고르기 id다. 상태를 두지 않게 종류와 번호를 그대로 싣는다. 종류 None은 소켓이고, 0은 고를 수
// 없는 것이다.
constexpr uint32 ElementIndexBits = 16;
constexpr uint32 ElementIndexLimit = 1u << ElementIndexBits;
// 정점의 요소 id는 이 값 더하기 번호다. 형상 종류가 쓰는 자리 뒤이고, 정점 보기의 선 상한이 정점
// 수를 id의 상한(1 << 20)보다 먼저 막는다.
constexpr uint32 FirstVertexElement =
    ((static_cast<uint32>(SimpleCollisionShapeKind::Convex) + 1) << ElementIndexBits) + 1;
static_assert(FirstVertexElement + StaticMeshMaxLines / BoxLines < (1u << 20));

constexpr uint32 ElementId(SimpleCollisionShapeKind kind, usize index) noexcept {
    return index >= ElementIndexLimit
               ? 0
               : ((static_cast<uint32>(kind) << ElementIndexBits) | static_cast<uint32>(index)) + 1;
}

Vec3d ToWorld(const Vec3& value) noexcept {
    return Vec3d(value.x, value.y, value.z);
}

Result<void> AddLines(SceneViewElements& out, RenderDepthGroup group,
                      Span<const MeshWireLine> lines, uint32 color, uint32 element = 0) noexcept {
    Result<void> added = Result<void>::Success();
    for (const MeshWireLine& line : lines) {
        if (added) {
            added = out.AddLine(
                group, {.start = line.start, .end = line.end, .color = color, .hitProxy = element});
        }
    }

    return added;
}

// 화면의 짧은 변에 견준 경계 구의 지름이다(LOD를 고르는 값과 같다).
double ScreenSize(const EditorViewportCamera& camera, IntVec2 pixels, const Vec3d& center,
                  double radius) noexcept {
    const auto width = static_cast<double>(pixels.x);
    const auto height = static_cast<double>(pixels.y);
    const bool isPerspective = camera.IsPerspective();
    const double across = isPerspective
                              ? 1.0 / math::Tan(math::DegreesToRadians(camera.fovDegrees) * 0.5)
                              : 2.0 / (width * camera.OrthoUnitsPerPixel());
    MeshLodView view;
    view.origin = camera.ViewLocation();
    view.isPerspective = isPerspective;
    view.screenMultiple = 0.5 * math::Max(across, across * width / height);
    return MeshScreenSize(view, center, radius);
}

bool IsFinite(const Vec2& uv) noexcept {
    return math::IsFinite(uv.x) && math::IsFinite(uv.y);
}

} // namespace

} // namespace static_mesh_view_tool_file

using namespace static_mesh_view_tool_file;

bool StaticMeshViewTool::Budget::Take(StaticMeshLayer layer, usize count) noexcept {
    if (count > lines) {
        skipped |= 1u << static_cast<uint32>(layer);
        return false;
    }

    lines -= count;
    return true;
}

StaticMeshViewTool::StaticMeshViewTool(Allocator& allocator) noexcept
    : allocator_(allocator), seenSockets_(allocator), shapes_(allocator), gizmo_(allocator),
      geometry_(allocator), complexLines_(allocator), edges_(allocator), labels_(allocator) {
}

StaticMeshViewTool::~StaticMeshViewTool() noexcept {
    Release();
}

Result<void> StaticMeshViewTool::Start(StartArgs&& args) noexcept {
    if (started_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (args.document == nullptr || args.commands == nullptr || args.mesh.IsNull() ||
        args.viewport == nullptr || !args.shaper || !args.source || args.preview == nullptr ||
        args.sockets == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto overlay = SharedPtr<StaticMeshOverlay>::TryMake(allocator_, allocator_, args.shaper);
    if (!overlay) {
        return Result<void>::Failure(overlay.Error());
    }

    auto guide =
        SharedPtr<EditorViewportGizmoGuideView>::TryMake(allocator_, allocator_, args.shaper);
    if (!guide) {
        return Result<void>::Failure(guide.Error());
    }

    if (auto made = guide.Value()->Initialize(); !made) {
        return made;
    }

    // 여기서부터 실패하면 Release가 건 것을 푼다.
    args_ = Move(args);
    sockets_ = &args_.sockets->State();
    collision_ = args_.collision != nullptr ? &args_.collision->State() : nullptr;
    started_ = true;
    overlay_ = Move(overlay.Value());
    guide_ = Move(guide.Value());
    shapes_.Start(*args_.document, *args_.commands, args_.mesh);
    gizmo_.Start({.document = args_.document,
                  .commands = args_.commands,
                  .sockets = args_.sockets,
                  .collision = args_.collision,
                  .shapes = &shapes_,
                  .viewport = args_.viewport,
                  .guide = guide_.Get()});
    Result<void> ready = args_.document->AddListener(*this);
    if (ready) {
        auto heard = sockets_->OnChanged().TryAddRaw(this, &StaticMeshViewTool::OnSocketsChanged);
        if (heard) {
            socketsChanged_ = heard.Value();
        } else {
            ready = Result<void>::Failure(heard.Error());
        }
    }

    if (ready) {
        ready = MountOverlay();
    }

    if (!ready) {
        Release();
        return ready;
    }

    views_.SetOnChanged(Delegate<void()>::CreateRaw(this, &StaticMeshViewTool::Redraw));
    if (collision_ != nullptr) {
        collision_->SetOnChanged(
            Delegate<void()>::CreateRaw(this, &StaticMeshViewTool::OnCollisionChanged));
    }

    args_.viewport->SetOnPick(EditorPreviewViewport::PickHandler::CreateLambda(
        [this](const EditorPreviewPick& pick) noexcept { OnPick(pick); }));
    args_.viewport->SetOnFocus(
        EditorPreviewViewport::FocusHandler::CreateLambda([this]() noexcept { return Focus(); }));
    args_.viewport->SetTool(this);
    return Result<void>::Success();
}

void StaticMeshViewTool::Release() noexcept {
    if (!started_) {
        return;
    }

    // 끄는 중이면 지금 값으로 끝난다.
    gizmo_.Release();
    started_ = false;
    args_.viewport->SetTool(nullptr);
    args_.viewport->SetOnPick({});
    args_.viewport->SetOnFocus({});
    (void)args_.viewport->SetOverlay({});
    if (collision_ != nullptr) {
        collision_->SetOnChanged({});
    }

    (void)sockets_->OnChanged().Remove(socketsChanged_);
    socketsChanged_ = {};
    args_.document->RemoveListener(*this);
    views_.SetOnChanged({});
    overlay_->ClearAll();
    shapes_.Release();
    FollowMesh({});
    click_ = {};
    seenSockets_.Clear();
    sockets_ = nullptr;
    collision_ = nullptr;
    args_ = {};
}

Result<void> StaticMeshViewTool::MountOverlay() noexcept {
    auto layers = SharedPtr<ui::Overlay>::TryMake(allocator_, allocator_);
    if (!layers) {
        return Result<void>::Failure(layers.Error());
    }

    layers.Value()->SetVisibility(ui::Visibility::HitTestInvisible);
    Result<void> added = layers.Value()->TryAddSlot(SharedPtr<ui::Element>(overlay_), 0);
    if (added) {
        added = layers.Value()->TryAddSlot(SharedPtr<ui::Element>(guide_), 1);
    }

    return added ? args_.viewport->SetOverlay(SharedPtr<ui::Element>(layers.Value())) : Move(added);
}

void StaticMeshViewTool::OnRevisionChanged(const EditDocument& document, uint64 revision) noexcept {
    (void)document;
    (void)revision;
    gizmo_.OnTargetChanged();
    Redraw();
}

void StaticMeshViewTool::OnCollisionChanged() noexcept {
    gizmo_.OnTargetChanged();
    Redraw();
}

void StaticMeshViewTool::OnSocketsChanged() noexcept {
    const Span<const uint32> selected = sockets_->Selected();
    if (!SameSockets(selected, seenSockets_.View())) {
        seenSockets_.Clear();
        // 담지 못하면 다음 알림에서 한 번 더 새로 고른 것으로 볼 뿐이다.
        (void)seenSockets_.TryAppend(selected);
        if (!selected.IsEmpty()) {
            edges_.Clear();
            uvSelectionDirty_ = true;
            gizmo_.OnSocketsPicked();
        }
    }

    gizmo_.OnTargetChanged();
    Redraw();
}

void StaticMeshViewTool::Redraw() noexcept {
    args_.viewport->View().RequestRedraw();
}

bool StaticMeshViewTool::IsCollisionShown() const noexcept {
    return collision_ != nullptr && collision_->IsShown();
}

void StaticMeshViewTool::ToggleCollision() noexcept {
    if (collision_ != nullptr) {
        collision_->SetShown(!collision_->IsShown());
    }
}

Optional<MeshDrawInfo> StaticMeshViewTool::DrawInfo() const noexcept {
    return started_ ? args_.source->Info() : Optional<MeshDrawInfo>();
}

uint32 StaticMeshViewTool::UvChannelCount() const noexcept {
    const Optional<MeshDrawInfo> info = DrawInfo();
    return info.HasValue() ? info.Value().uvChannels : 0;
}

// ---- 그리는 메시 ----

void StaticMeshViewTool::FollowMesh(const Optional<MeshDrawInfo>& info) noexcept {
    const Optional<MeshDrawKey> key =
        info.HasValue() ? Optional<MeshDrawKey>(info.Value().key) : Optional<MeshDrawKey>();
    if (key == drawn_) {
        return;
    }

    drawn_ = key;
    geometry_.Clear();
    geometryRead_ = false;
    geometryReady_ = false;
    complexLines_.Clear();
    complexRead_ = false;
    complexReady_ = false;
    complexTooMany_ = false;
    edges_.Clear();
    uvDirty_ = true;
    ClearUvMarks();
}

bool StaticMeshViewTool::ReadyGeometry() noexcept {
    if (geometryRead_) {
        return geometryReady_;
    }

    geometryRead_ = true;
    const auto read = args_.source->ReadGeometry(geometry_);
    geometryReady_ = read.IsOk();
    if (!read) {
        Log::Warning(LogEditorMesh, "The viewport cannot read the vertices of the mesh ({Error})",
                     ErrorCodeName(read.Error()));
    }

    return geometryReady_;
}

bool StaticMeshViewTool::ReadyComplexLines() noexcept {
    if (complexRead_) {
        return complexReady_;
    }

    complexRead_ = true;
    MeshCollisionTriangles triangles(allocator_);
    Result<void> read = args_.source->ReadCollision(triangles);
    // 닫힌 메시는 변이 삼각형보다 많다. 어차피 그리지 못할 메시의 변을 모으지 않는다.
    complexTooMany_ = read && triangles.indices.Size() / 3 > StaticMeshMaxLines;
    if (read && !complexTooMany_) {
        Array<MeshEdge> edges(allocator_);
        read = CollectMeshEdges(triangles.indices.View(), edges);
        if (read) {
            read = complexLines_.TryReserve(edges.Size());
        }

        for (const MeshEdge& edge : edges) {
            if (read) {
                read = complexLines_.TryPushBack(
                    {triangles.vertices[edge.a], triangles.vertices[edge.b]});
            }
        }
    }

    complexReady_ = read.IsOk();
    if (!read) {
        complexLines_.Clear();
        Log::Warning(LogEditorMesh,
                     "The viewport cannot read the complex collision of the mesh ({Error})",
                     ErrorCodeName(read.Error()));
    }

    return complexReady_;
}

// ---- 그리기 ----

Result<void> StaticMeshViewTool::DrawElements(const render::ViewDesc& view,
                                              SceneViewElements& out) noexcept {
    (void)view;
    shapes_.Refresh();
    const Optional<MeshDrawInfo> info = args_.source->Info();
    FollowMesh(info);
    const EditorViewportView& shown = args_.viewport->View();
    const auto projection =
        EditorViewportProjection::Make(shown.Navigation().Camera(), shown.PixelSize());
    if (!info.HasValue() || !projection.HasValue()) {
        overlay_->ClearAll();
        gizmo_.Hide();
        // 다시 보일 때 상자를 새로 만든다.
        uvDirty_ = true;
        return Result<void>::Success();
    }

    const bool basis = views_.IsShown(StaticMeshView::Normals) ||
                       views_.IsShown(StaticMeshView::Tangents) ||
                       views_.IsShown(StaticMeshView::Binormals);
    const bool needsGeometry = basis || views_.IsShown(StaticMeshView::Vertices);
    const bool hasGeometry = needsGeometry && ReadyGeometry();
    Budget budget;
    Result<void> drawn = DrawSockets(out, budget);
    if (drawn) {
        drawn = DrawSimpleCollision(out, budget);
    }

    if (drawn && views_.IsShown(StaticMeshView::ComplexCollision) &&
        !shapes_.UsesSimpleAsComplex() && ReadyComplexLines()) {
        drawn = DrawComplexCollision(out, budget);
    }

    if (drawn) {
        drawn = DrawSelectedEdges(out, budget);
    }

    if (drawn && hasGeometry) {
        drawn = DrawBasis(out, budget);
    }

    if (drawn && hasGeometry && views_.IsShown(StaticMeshView::Vertices)) {
        drawn = DrawVertices(out, budget);
    }

    if (drawn && views_.IsShown(StaticMeshView::Pivot)) {
        drawn = AppendEditorViewportGizmo(projection.Value(), {.dpiScale = shown.DpiScale()}, out);
    }

    if (drawn && views_.IsShown(StaticMeshView::Bounds)) {
        drawn = DrawBounds(info.Value(), out);
    }

    if (drawn) {
        drawn = gizmo_.Append(projection.Value(), info.Value().boundsRadius, out);
    }

    if (!UpdateUvEdges(info.Value())) {
        budget.skipped |= 1u << static_cast<uint32>(StaticMeshLayer::UvEdges);
    }

    UpdateUvMarks(info.Value());
    UpdateOverlay(info.Value(), projection.Value(), budget.skipped);
    return drawn;
}

Result<void> StaticMeshViewTool::DrawSockets(SceneViewElements& out,
                                             Budget& budget) const noexcept {
    // 마름모의 변은 열둘이다.
    const Span<const StaticMeshShapes::Socket> sockets = shapes_.Sockets();
    if (!views_.IsShown(StaticMeshView::Sockets) ||
        !budget.Take(StaticMeshLayer::Sockets, sockets.Size() * MeshWireSocketLines)) {
        return Result<void>::Success();
    }

    Array<MeshWireLine> lines(allocator_);
    for (usize index = 0; index < sockets.Size(); ++index) {
        lines.Clear();
        Result<void> added = AppendSocketWire(sockets[index].pose, lines);
        if (added) {
            const bool selected = sockets_->IsSelected(static_cast<uint32>(index));
            added = AddLines(out, RenderDepthGroup::Foreground, lines.View(),
                             selected ? SocketSelectedColor : SocketColor,
                             ElementId(SimpleCollisionShapeKind::None, index));
        }

        if (!added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> StaticMeshViewTool::DrawSimpleCollision(SceneViewElements& out,
                                                     Budget& budget) const noexcept {
    const bool asComplex =
        views_.IsShown(StaticMeshView::ComplexCollision) && shapes_.UsesSimpleAsComplex();
    if (collision_ == nullptr || (!collision_->IsShown() && !asComplex)) {
        return Result<void>::Success();
    }

    usize count = 0;
    for (const StaticMeshShapes::Shape& shape : shapes_.Shapes()) {
        count += shape.lineCount;
    }

    if (!budget.Take(StaticMeshLayer::SimpleCollision, count)) {
        return Result<void>::Success();
    }

    for (const StaticMeshShapes::Shape& shape : shapes_.Shapes()) {
        const bool selected = collision_->IsSelected(shape.ref);
        if (auto added = AddLines(out, RenderDepthGroup::World, shapes_.Lines(shape),
                                  selected ? SimpleSelectedColor : SimpleColor,
                                  ElementId(shape.ref.kind, shape.ref.index));
            !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> StaticMeshViewTool::DrawComplexCollision(SceneViewElements& out,
                                                      Budget& budget) const noexcept {
    const usize count = complexTooMany_ ? StaticMeshMaxLines + 1 : complexLines_.Size();
    return budget.Take(StaticMeshLayer::ComplexCollision, count)
               ? AddLines(out, RenderDepthGroup::World, complexLines_.View(), ComplexColor)
               : Result<void>::Success();
}

Result<void> StaticMeshViewTool::DrawSelectedEdges(SceneViewElements& out,
                                                   Budget& budget) const noexcept {
    // 고른 변이 있으면 푼 사본도 있다.
    if (!budget.Take(StaticMeshLayer::SelectedEdges, edges_.Edges().Size())) {
        return Result<void>::Success();
    }

    for (const MeshEdge& edge : edges_.Edges()) {
        if (auto added =
                out.AddLine(RenderDepthGroup::World, {.start = ToWorld(geometry_.positions[edge.a]),
                                                      .end = ToWorld(geometry_.positions[edge.b]),
                                                      .color = EdgeColor});
            !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> StaticMeshViewTool::DrawBasis(SceneViewElements& out, Budget& budget) const noexcept {
    struct Axis {
        StaticMeshView view;
        StaticMeshLayer layer;
        const Array<Vec3>& directions;
        uint32 color;
    };

    const Axis axes[] = {
        {StaticMeshView::Normals, StaticMeshLayer::Normals, geometry_.normals, NormalColor},
        {StaticMeshView::Tangents, StaticMeshLayer::Tangents, geometry_.tangents, TangentColor},
        {StaticMeshView::Binormals, StaticMeshLayer::Binormals, geometry_.binormals,
         BinormalColor}};
    for (const Axis& axis : axes) {
        if (!views_.IsShown(axis.view) || !budget.Take(axis.layer, axis.directions.Size())) {
            continue;
        }

        Result<void> added = out.Reserve(RenderDepthGroup::World, axis.directions.Size());
        for (usize vertex = 0; added && vertex < axis.directions.Size(); ++vertex) {
            const Vec3d start = ToWorld(geometry_.positions[vertex]);
            added = out.AddLine(RenderDepthGroup::World,
                                {.start = start,
                                 .end = start + ToWorld(axis.directions[vertex]) * BasisLength,
                                 .color = axis.color});
        }

        if (!added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> StaticMeshViewTool::DrawVertices(SceneViewElements& out,
                                              Budget& budget) const noexcept {
    const usize count = geometry_.positions.Size() * BoxLines;
    if (!budget.Take(StaticMeshLayer::Vertices, count)) {
        return Result<void>::Success();
    }

    // 원점에 놓인 상자의 선을 정점마다 옮긴다.
    const Vec3d half(VertexHalfSize, VertexHalfSize, VertexHalfSize);
    Array<MeshWireLine> box(allocator_);
    Result<void> added = AppendBoxWire({-half, half}, Transform(), box);
    if (added) {
        added = out.Reserve(RenderDepthGroup::World, count);
    }

    const bool pickable = SnapsToVertices();
    for (usize vertex = 0; vertex < geometry_.positions.Size(); ++vertex) {
        const Vec3d center = ToWorld(geometry_.positions[vertex]);
        const uint32 element = pickable ? FirstVertexElement + static_cast<uint32>(vertex) : 0;
        for (const MeshWireLine& line : box) {
            if (added) {
                added = out.AddLine(RenderDepthGroup::World, {.start = center + line.start,
                                                              .end = center + line.end,
                                                              .color = VertexColor,
                                                              .hitProxy = element});
            }
        }
    }

    return added;
}

Result<void> StaticMeshViewTool::DrawBounds(const MeshDrawInfo& info,
                                            SceneViewElements& out) const noexcept {
    Array<MeshWireLine> lines(allocator_);
    Result<void> added = AppendBoxWire(info.bounds, Transform(), lines);
    if (added) {
        added = AddLines(out, RenderDepthGroup::World, lines.View(), BoundsColor);
    }

    lines.Clear();
    const Vec3d center = info.bounds.Center();
    const Vec3d axes[] = {{1.0, 0.0, 0.0}, {0.0, 1.0, 0.0}, {0.0, 0.0, 1.0}};
    for (usize axis = 0; axis < 3; ++axis) {
        if (added) {
            added = AppendCircleWire(center, axes[axis], axes[(axis + 1) % 3], info.boundsRadius,
                                     lines);
        }
    }

    return added ? AddLines(out, RenderDepthGroup::World, lines.View(), SphereColor) : Move(added);
}

// ---- 화면 글과 UV ----

void StaticMeshViewTool::UpdateOverlay(const MeshDrawInfo& info,
                                       const EditorViewportProjection& projection,
                                       uint32 skipped) noexcept {
    const EditorViewportView& shown = args_.viewport->View();
    const double size = ScreenSize(shown.Navigation().Camera(), shown.PixelSize(),
                                   info.bounds.Center(), info.boundsRadius);
    const Vec3d extent = info.bounds.max - info.bounds.min;
    const int32 selectedLod = args_.preview->Lod();
    const int32 minimumLod = shapes_.MinimumLod();
    const bool below = selectedLod != MeshPreviewState::AutoLod && selectedLod < minimumLod;
    overlay_->SetStats(StaticMeshStats{
        .lod = info.key.lod,
        .violatedMinimumLod = below ? Optional<int32>(minimumLod) : Optional<int32>(),
        // 화면에 보이는 자릿수까지만 견줘 카메라가 조금 움직일 때 글을 다시 짓지 않는다.
        .screenSize = math::Round(size * ScreenSizeSteps) / ScreenSizeSteps,
        .triangleCount = info.triangleCount,
        .vertexCount = info.vertexCount,
        .uvChannels = info.uvChannels,
        .size = IntVec3(static_cast<int32>(extent.x), static_cast<int32>(extent.y),
                        static_cast<int32>(extent.z)),
        .collisionPrimitives = static_cast<uint32>(shapes_.Shapes().Size()),
        .sectionsHidden =
            args_.preview->IsolatedSection().HasValue() || args_.preview->IsolatedSlot().HasValue(),
        .skippedLayers = skipped,
        .uvChannel = views_.UvChannel(),
        .lightmapResolution = uvMarksShown_ ? uvMarked_.Value().resolution : 0,
        .overlappingTexels = uvMarksShown_ ? overlappingTexels_ : 0,
        .crowdedTexels = uvMarksShown_ ? crowdedTexels_ : 0,
        .polyte = info.polyte});
    UpdateSocketNames(projection);
}

void StaticMeshViewTool::UpdateSocketNames(const EditorViewportProjection& projection) noexcept {
    NamePool* const names = args_.document->History().Registry().Names();
    if (names == nullptr) {
        return;
    }

    labels_.Clear();
    if (views_.IsShown(StaticMeshView::Sockets)) {
        for (const StaticMeshShapes::Socket& socket : shapes_.Sockets()) {
            const Optional<Vec2d> pixel = projection.WorldToPixel(socket.pose.translation);
            if (pixel.HasValue() &&
                !labels_.TryPushBack({.name = socket.name, .pixel = pixel.Value()})) {
                Log::Warning(LogEditorMesh, "Not enough memory to show the socket names");
                labels_.Clear();
                break;
            }
        }
    }

    overlay_->SetSockets(labels_.View(), *names, args_.viewport->View().DpiScale());
}

bool StaticMeshViewTool::UpdateUvEdges(const MeshDrawInfo& info) noexcept {
    const Optional<uint32>& channel = views_.UvChannel();
    const bool changed = channel != uvChannel_ || uvDirty_;
    if (!changed && !uvSelectionDirty_) {
        return !uvTooMany_;
    }

    uvChannel_ = channel;
    uvDirty_ = false;
    uvSelectionDirty_ = false;
    Array<StaticMeshUvEdge> all(allocator_);
    Array<StaticMeshUvEdge> selected(allocator_);
    const bool shown = channel.HasValue() && channel.Value() < info.uvChannels && ReadyGeometry();
    if (!shown) {
        uvTooMany_ = false;
        uvShown_ = false;
        (void)overlay_->SetUvEdges(Move(all), Move(selected), false);
        return true;
    }

    const Span<const Vec2> uvs = geometry_.Uvs(channel.Value());
    const auto append = [&uvs](Span<const MeshEdge> edges, Array<StaticMeshUvEdge>& out) noexcept {
        Result<void> added = out.TryReserve(edges.Size());
        for (const MeshEdge& edge : edges) {
            if (added && IsFinite(uvs[edge.a]) && IsFinite(uvs[edge.b])) {
                added = out.TryPushBack({uvs[edge.a], uvs[edge.b]});
            }
        }

        return added;
    };

    // 고른 변만 바뀌었으면 전체 변은 그대로다. 큰 메시의 변을 클릭마다 모으지 않는다.
    Result<void> built = Result<void>::Success();
    if (changed) {
        Array<MeshEdge> edges(allocator_);
        uvTooMany_ = geometry_.triangles.Size() / 3 > StaticMeshMaxUvEdges;
        if (!uvTooMany_) {
            built = CollectMeshEdges(geometry_.triangles.View(), edges);
            uvTooMany_ = built && edges.Size() > StaticMeshMaxUvEdges;
        }

        if (built && !uvTooMany_) {
            built = append(edges.View(), all);
        }
    }

    if (built && !uvTooMany_) {
        built = append(edges_.Edges(), selected);
    }

    if (!built) {
        Log::Warning(LogEditorMesh, "The UV channel could not be shown ({Error})",
                     ErrorCodeName(built.Error()));
    }

    if (changed || !built) {
        uvShown_ = overlay_->SetUvEdges(Move(all), Move(selected), built && !uvTooMany_);
    } else {
        overlay_->SetSelectedUvEdges(Move(selected));
    }

    return !uvTooMany_;
}

void StaticMeshViewTool::UpdateUvMarks(const MeshDrawInfo& info) noexcept {
    uvMarksShown_ =
        uvShown_ && info.lightmap.HasValue() && uvChannel_ == info.lightmap.Value().channel;
    overlay_->ShowUvMarks(uvMarksShown_);
    if (!uvMarksShown_ || info.lightmap == uvMarked_) {
        return;
    }

    ClearUvMarks();
    uvMarked_ = info.lightmap;
    if (auto found = FindUvMarks(info.lightmap.Value()); !found) {
        Log::Warning(LogEditorMesh, "The lightmap texels could not be checked ({Error})",
                     ErrorCodeName(found.Error()));
    }
}

Result<void> StaticMeshViewTool::FindUvMarks(const MeshDrawLightmap& lightmap) noexcept {
    LightmapUvTexels texels(allocator_);
    Array<LightmapUvMark> marks(allocator_);
    Result<void> found = FindLightmapUvTexels({.positions = geometry_.positions.View(),
                                               .uvs = geometry_.Uvs(lightmap.channel),
                                               .indices = geometry_.triangles.View()},
                                              lightmap.resolution, texels);
    if (found) {
        found = CollectLightmapUvMarks(texels, marks);
    }

    if (found && overlay_->SetUvMarks(Move(marks))) {
        overlappingTexels_ = texels.overlappingCount;
        crowdedTexels_ = texels.crowdedCount;
    }

    return found;
}

void StaticMeshViewTool::ClearUvMarks() noexcept {
    uvMarked_ = {};
    overlappingTexels_ = 0;
    crowdedTexels_ = 0;
    if (overlay_) {
        (void)overlay_->SetUvMarks(Array<LightmapUvMark>(allocator_));
    }
}

// ---- 고르기 ----

void StaticMeshViewTool::OnClick(const EditorViewportClick& click) noexcept {
    click_ = {};
    const EditorViewportView& shown = args_.viewport->View();
    const auto projection =
        EditorViewportProjection::Make(shown.Navigation().Camera(), shown.PixelSize());
    if (!projection.HasValue() || !drawn_.HasValue()) {
        return;
    }

    click_ = PendingClick{.revision = args_.document->Revision(),
                          .mesh = drawn_.Value(),
                          .ray = {.ray = projection.Value().PixelToRay(click.pointer.pixel),
                                  .perspective = projection.Value().IsPerspective(),
                                  .eye = projection.Value().ViewLocation()}};
}

void StaticMeshViewTool::OnPick(const EditorPreviewPick& pick) noexcept {
    if (!click_.HasValue() || pick.click.button != EditorViewportButton::Left) {
        return;
    }

    const PendingClick click = click_.Value();
    click_ = {};
    // 답이 오는 사이 문서나 그리는 메시가 바뀌었으면 번호가 다른 것을 가리킨다.
    if (click.revision != args_.document->Revision() || drawn_ != Optional(click.mesh)) {
        return;
    }

    const uint32 element = NearestPickedElement(pick.result, pick.point);
    if (element >= FirstVertexElement) {
        // 답이 오는 사이 소켓을 놓았으면 없던 일이다.
        if (SnapsToVertices()) {
            SnapSockets(element - FirstVertexElement);
        }

        return;
    }

    if (element != 0) {
        PickElement(element, pick.click.pointer.modifiers.control);
    } else {
        PickEdges(click, pick.click.pointer.modifiers);
    }

    uvSelectionDirty_ = true;
    Redraw();
}

void StaticMeshViewTool::PickElement(uint32 element, bool toggle) noexcept {
    const auto kind = static_cast<SimpleCollisionShapeKind>((element - 1) >> ElementIndexBits);
    const uint32 index = (element - 1) & (ElementIndexLimit - 1);
    edges_.Clear();
    if (kind != SimpleCollisionShapeKind::None) {
        if (collision_ == nullptr) {
            return;
        }

        const CollisionShapeRef shape{.kind = kind, .index = index};
        sockets_->Clear();
        if (toggle && collision_->IsSelected(shape)) {
            collision_->Remove(shape);
            return;
        }

        if (!toggle) {
            collision_->Clear();
        }

        if (auto added = collision_->Add(shape); !added) {
            WarnPick(added.Error());
        }

        gizmo_.OnShapePicked();

        return;
    }

    if (index >= sockets_->Entries().Size()) {
        return;
    }

    if (collision_ != nullptr) {
        collision_->Clear();
    }

    Array<uint32> next(sockets_->GetAllocator());
    Result<void> added = Result<void>::Success();
    const bool removes = toggle && sockets_->IsSelected(index);
    if (toggle) {
        for (const uint32 socket : sockets_->Selected()) {
            if (added && socket != index) {
                added = next.TryPushBack(socket);
            }
        }
    }

    if (added && !removes) {
        added = next.TryPushBack(index);
    }

    if (!added) {
        WarnPick(added.Error());
        return;
    }

    sockets_->Select(Move(next));
}

bool StaticMeshViewTool::SnapsToVertices() const noexcept {
    return views_.IsShown(StaticMeshView::Sockets) && views_.IsShown(StaticMeshView::Vertices) &&
           !sockets_->Selected().IsEmpty() && args_.sockets->CanEdit();
}

void StaticMeshViewTool::SnapSockets(uint32 vertex) noexcept {
    if (!ReadyGeometry() || vertex >= geometry_.positions.Size() ||
        vertex >= geometry_.normals.Size() || vertex >= geometry_.tangents.Size()) {
        return;
    }

    const Optional<Rotator<double>> rotation = SocketRotationOnSurface(
        ToWorld(geometry_.normals[vertex]), ToWorld(geometry_.tangents[vertex]));
    Array<SocketPose> poses(allocator_);
    if (auto read = args_.sockets->ReadPoses(poses); !read) {
        WarnPick(read.Error());
        return;
    }

    for (SocketPose& pose : poses) {
        pose.location = ToWorld(geometry_.positions[vertex]);
        // 법선이 없는 메시면 자리만 옮긴다.
        pose.rotation = rotation.ValueOr(pose.rotation);
    }

    // 실패는 소켓 편집이 알린다.
    (void)args_.sockets->SetPoses(poses.View(), "Snap Socket to Vertex");
}

void StaticMeshViewTool::PickEdges(const PendingClick& click,
                                   const EditorViewportModifiers& modifiers) noexcept {
    sockets_->Clear();
    if (collision_ != nullptr) {
        collision_->Clear();
    }

    if (!modifiers.control && !modifiers.shift) {
        edges_.Clear();
    }

    if (!ReadyGeometry()) {
        return;
    }

    Array<bool> twoSided(allocator_);
    Result<void> picked = twoSided.TryReserve(geometry_.sections.Size());
    for (const MeshDrawSection& section : geometry_.sections) {
        if (picked) {
            picked = twoSided.TryPushBack(args_.source->IsTwoSided(section.material));
        }
    }

    Array<MeshEdge> found(allocator_);
    if (picked) {
        picked = FindMeshEdges(geometry_, twoSided.View(), click.ray, found);
    }

    if (picked) {
        picked = modifiers.control ? edges_.Toggle(found.View()) : edges_.Add(found.View());
    }

    if (!picked) {
        WarnPick(picked.Error());
    }
}

void StaticMeshViewTool::WarnPick(ErrorCode error) const noexcept {
    Log::Warning(LogEditorMesh, "The click could not select anything ({Error})",
                 ErrorCodeName(error));
}

// ---- 맞추기와 키 ----

bool StaticMeshViewTool::Focus() noexcept {
    shapes_.Refresh();
    Optional<Box<double>> box;
    const auto include = [&box](const Box<double>& part) noexcept {
        box = box.HasValue() ? box.Value().Union(part) : part;
    };
    for (const uint32 socket : sockets_->Selected()) {
        if (socket < shapes_.Sockets().Size()) {
            const Vec3d place = shapes_.Sockets()[socket].pose.translation;
            const Vec3d margin(SocketFocusMargin, SocketFocusMargin, SocketFocusMargin);
            include({place - margin, place + margin});
        }
    }

    if (!box.HasValue() && collision_ != nullptr) {
        for (const StaticMeshShapes::Shape& shape : shapes_.Shapes()) {
            if (collision_->IsSelected(shape.ref) && shape.bounds.HasValue()) {
                include(shape.bounds.Value());
            }
        }
    }

    if (!box.HasValue()) {
        return false;
    }

    if (auto framed =
            args_.viewport->View().FrameBox(box.Value().Center(), box.Value().HalfExtents());
        !framed) {
        Log::Warning(LogEditorMesh, "The preview could not frame the selection ({Error})",
                     ErrorCodeName(framed.Error()));
    }

    return true;
}

bool StaticMeshViewTool::OnKeyEvent(const ui::KeyEvent& key) noexcept {
    if (gizmo_.IsDragging() && key.input.type == input::InputEventType::KeyDown) {
        // Delete나 실행 취소가 끌기에 섞이지 않게 삼킨다.
        return true;
    }

    return key.input.type == input::InputEventType::KeyDown && args_.editCommands &&
           args_.editCommands->Process(key.chord, key.input.repeat);
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
