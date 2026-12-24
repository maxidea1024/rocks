#pragma once

#include "../Private/Collision/CollisionViewState.h"
#include "../Private/Collision/MeshCollisionEditing.h"
#include "../Private/Sockets/MeshSocketEditing.h"
#include "../Private/Sockets/MeshSocketTools.h"
#include "../Private/Viewport/MeshDrawSource.h"
#include "../Private/Viewport/StaticMeshViewTool.h"
#include "MeshPreviewSectionTestSupport.h"
#include "MeshSocketTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Move.h>
#include <EditorFramework/Rendering/SceneViewElements.h>
#include <EditorFramework/Commands/GenericCommandIds.h>
#include <EditorViewport/EditorViewportCommandIds.h>
#include <EditorViewport/EditorViewportProjection.h>
#include <EditorViewport/EditorViewportView.h>
#include <Localization/TextContext.h>
#include <RenderData/RenderSimpleElements.h>
#include <RenderData/ViewDesc.h>

// 정적 메시 viewport 도구 시험의 공용 재료다(Docs/Design/MeshEditor 16.6절 —
// StaticMeshViewToolTests· StaticMeshViewPickTests): 시험이 정하는 메시와, 그 메시를 읽는 도구를 건
// 정적 메시 창.
namespace static_mesh_view_test {

using namespace mesh_preview_section_test;
using editor::MeshDrawGeometry;
using editor::MeshDrawInfo;
using editor::SceneViewElements;
using editor::StaticMeshView;
using editor::StaticMeshViewTool;
using render::RenderDepthGroup;
using render::RenderSimpleColor;

inline constexpr uint32 SocketLines = 12;
inline constexpr uint32 SphereLines = 96;
inline constexpr uint32 BoxLines = 12;

// 시험이 값을 바꾸는 메시다. 도구가 빌린 뒤에도 시험이 쥔다.
struct FakeMesh {
    explicit FakeMesh(Allocator& allocator) noexcept
        : positions(allocator), uvs(allocator), triangles(allocator), collision(allocator) {
    }

    // 위(+Z)에서 앞이 보이는 네모다. 왼쪽 아래가 corner이고 변이 side다. 채널 둘의 UV를 준다.
    bool SetQuad(const Vec3& corner, float side) noexcept {
        const Vec3 corners[] = {corner, corner + Vec3(side, 0.0f, 0.0f),
                                corner + Vec3(side, side, 0.0f), corner + Vec3(0.0f, side, 0.0f)};
        const Vec2 coordinates[] = {{0.0f, 0.0f}, {1.0f, 0.0f}, {1.0f, 1.0f}, {0.0f, 1.0f},
                                    {0.5f, 0.5f}, {2.0f, 0.5f}, {2.0f, 2.0f}, {0.5f, 2.0f}};
        const uint32 indices[] = {0, 2, 1, 0, 3, 2};
        positions.Clear();
        uvs.Clear();
        triangles.Clear();
        return positions.TryAppend(corners).IsOk() && uvs.TryAppend(coordinates).IsOk() &&
               triangles.TryAppend(indices).IsOk();
    }

    Optional<MeshDrawInfo> info{};
    Array<Vec3> positions;
    Array<Vec2> uvs;
    Array<uint32> triangles;
    editor::MeshCollisionTriangles collision;
    ErrorCode readError = ErrorCode::None;
    bool twoSided = false;
    uint32 geometryReads = 0;
    uint32 collisionReads = 0;
};

class FakeMeshSource final : public editor::MeshDrawSource {
public:
    explicit FakeMeshSource(FakeMesh& mesh) noexcept : mesh_(mesh) {
    }

    Optional<MeshDrawInfo> Info() const noexcept override {
        return mesh_.info;
    }

    Result<void> ReadGeometry(MeshDrawGeometry& out) const noexcept override {
        ++mesh_.geometryReads;
        out.Clear();
        if (mesh_.readError != ErrorCode::None) {
            return Result<void>::Failure(mesh_.readError);
        }

        const usize count = mesh_.positions.Size();
        Result<void> read = out.positions.TryAppend(mesh_.positions.View());
        for (usize vertex = 0; vertex < count; ++vertex) {
            if (read) {
                read = out.normals.TryPushBack(Vec3(0.0f, 0.0f, 1.0f));
            }

            if (read) {
                read = out.tangents.TryPushBack(Vec3(1.0f, 0.0f, 0.0f));
            }

            if (read) {
                read = out.binormals.TryPushBack(Vec3(0.0f, 1.0f, 0.0f));
            }
        }

        if (read) {
            read = out.uvs.TryAppend(mesh_.uvs.View());
            out.uvChannels = count > 0 ? static_cast<uint32>(mesh_.uvs.Size() / count) : 0;
        }

        if (read) {
            read = out.triangles.TryAppend(mesh_.triangles.View());
        }

        return read ? out.sections.TryPushBack(
                          {.triangleCount = static_cast<uint32>(mesh_.triangles.Size() / 3)})
                    : Move(read);
    }

    Result<void> ReadCollision(editor::MeshCollisionTriangles& out) const noexcept override {
        ++mesh_.collisionReads;
        if (mesh_.readError != ErrorCode::None) {
            return Result<void>::Failure(mesh_.readError);
        }

        Result<void> read = out.vertices.TryAppend(mesh_.collision.vertices.View());
        return read ? out.indices.TryAppend(mesh_.collision.indices.View()) : Move(read);
    }

    bool IsTwoSided(uint32) const noexcept override {
        return mesh_.twoSided;
    }

private:
    FakeMesh& mesh_;
};

// 소켓 셋과 형상 둘(구 0, 상자 0)이 있는 Box 메시의 창에, 시험 메시를 읽는 도구를 건 시험대다.
// 카메라는 위에서 똑바로 내려다보는 직교이고 한 픽셀이 1 cm다.
struct ViewBench {
    // sessionAllocator는 에셋 세션이 쓰는 할당기다(할당 실패 시험 — null이면 장면의 것).
    explicit ViewBench(Allocator* sessionAllocator = nullptr) noexcept
        : scene(sessionAllocator), settings(worlds), mesh(scene.allocator),
          collisionEditing(scene.allocator), collision(collisionEditing.State()),
          set(scene.allocator), bindings(scene.allocator), tool(scene.allocator),
          out(scene.allocator) {
        if (!scene.ready || !worlds.registered || !settings.ready ||
            !mesh_socket_test::PutSockets(scene) || !PutShapes()) {
            return;
        }

        auto made = UniquePtr<SectionBench>::TryMake(scene.allocator, scene, MeshEditorKind::Static,
                                                     worlds);
        if (!made || !made.Value()->ready) {
            return;
        }

        screen = Move(made.Value());
        // 창이 건 도구 대신 시험 메시를 읽는 도구를 건다.
        editor::StaticMeshViewTool* const own = screen->window->window->ViewTool();
        if (own == nullptr || !MakeEditCommands()) {
            return;
        }

        own->Release();
        if (!collisionEditing.Start({.document = scene.boxDoc,
                                     .commands = &scene.commands,
                                     .mesh = scene.box,
                                     .assets = &scene.assets.session})) {
            return;
        }

        mesh.info = MeshDrawInfo{.key = {.mesh = scene.box, .lod = 0},
                                 .vertexCount = 4,
                                 .triangleCount = 2,
                                 .uvChannels = 2,
                                 .bounds = {Vec3d(-50.0, -20.0, 0.0), Vec3d(50.0, 20.5, 30.0)},
                                 .boundsRadius = 60.0};
        ready = mesh.SetQuad({}, 100.0f) && LookDown() && Start().IsOk();
    }

    ~ViewBench() noexcept {
        tool.Release();
        collisionEditing.Release();
        screen.Reset();
    }

    bool PutShapes() noexcept {
        const StringView fields[] = {"simpleCollision"};
        bool added = true;
        return scene.EditBox(fields, [&](StaticMesh& value) noexcept {
            CollisionSphere sphere;
            sphere.center = Vec3d(300.0, 0.0, 0.0);
            sphere.radius = 25.0f;
            CollisionBox box;
            box.center = Vec3d(0.0, 400.0, 0.0);
            box.size = Vec3d(20.0, 40.0, 60.0);
            added = value.simpleCollision.spheres.TryPushBack(sphere).IsOk() &&
                    value.simpleCollision.boxes.TryPushBack(box).IsOk();
        }) && added;
    }

    // Delete 하나를 세는 편집 명령이다.
    bool MakeEditCommands() noexcept {
        const Guid id = editor::GenericDeleteCommand;
        auto list =
            SharedPtr<ui::CommandList>::TryMake(scene.allocator, scene.allocator, set, bindings);
        if (!set.Add(id, Text::FromValue("Delete"), Text::FromValue("Delete"),
                     {.primary = {.key = input::Key::Delete}, .secondary = {}}) ||
            !list ||
            !list.Value()->Map(id, {.execute = Delegate<void()>::CreateLambda(
                                        [this]() noexcept { ++deletes; })})) {
            return false;
        }

        editCommands = Move(list.Value());
        return true;
    }

    StaticMeshViewTool::StartArgs Args() noexcept {
        auto source = UniquePtr<FakeMeshSource>::TryMake(scene.allocator, mesh);
        return {.document = scene.boxDoc,
                .commands = &scene.commands,
                .mesh = scene.box,
                .viewport = &Viewport(),
                .shaper = scene.shaper,
                .source = source ? UniquePtr<editor::MeshDrawSource>(Move(source.Value()))
                                 : UniquePtr<editor::MeshDrawSource>(),
                .preview = &screen->State(),
                .sockets = &SocketEditing(),
                .collision = &collisionEditing,
                .editCommands = editCommands};
    }

    Result<void> Start() noexcept {
        return tool.Start(Args());
    }

    // 소켓 자리(원점 둘레)가 누를 자리(SectionClickAt)에서 멀게 X를 비켜 본다. 고른 소켓의 gizmo가
    // 다음 클릭을 받지 않는다.
    bool LookDown() noexcept {
        editor::EditorViewportCamera camera;
        camera.type = editor::EditorViewportType::Top;
        camera.ortho.location = Vec3d(-200.0, 0.0, 1000.0);
        camera.orthoZoom = editor::EditorViewportOrthoZoomDivisor;
        return Viewport().View().Navigation().SetCamera(camera).IsOk();
    }

    EditorPreviewViewport& Viewport() noexcept {
        return screen->Viewport();
    }

    editor::MeshSocketEditing& SocketEditing() noexcept {
        return screen->window->window->Sockets()->Editing();
    }

    editor::SocketViewState& Sockets() noexcept {
        return SocketEditing().State();
    }

    // 한 프레임을 그린다.
    bool Draw() noexcept {
        out.Clear();
        return tool.DrawElements(render::ViewDesc{}, out).IsOk();
    }

    usize LineCount(RenderDepthGroup group, uint32 color) const noexcept {
        usize count = 0;
        for (const render::RenderSimpleLine& line : out.Lines(group)) {
            count += line.color == color ? 1u : 0u;
        }

        return count;
    }

    usize World() const noexcept {
        return out.Lines(RenderDepthGroup::World).Size();
    }

    usize Foreground() const noexcept {
        return out.Lines(RenderDepthGroup::Foreground).Size();
    }

    // group에서 색이 color인 첫 선의 요소 id다(없으면 0).
    uint32 ElementOf(RenderDepthGroup group, usize line) const noexcept {
        const auto lines = out.Lines(group);
        return line < lines.Size() ? lines[line].hitProxy : 0;
    }

    // 화면 글에 text인 줄이 있는지다.
    bool Shows(StringView text) const noexcept {
        for (const Text& line : tool.Overlay()->Lines()) {
            if (TextIs(line, text)) {
                return true;
            }
        }

        return false;
    }

    static bool TextIs(const Text& text, StringView expected) noexcept {
        const auto shown = ResolveText(text, TextContextSnapshot::Source());
        return shown && shown.Value().value.View() == expected;
    }

    // 누를 자리(SectionClickAt)의 광선이 지나는 점이다. 직교라 X·Y만 뜻이 있다.
    Optional<Vec3d> Spot() noexcept {
        const editor::EditorViewportView& view = Viewport().View();
        const auto projection =
            editor::EditorViewportProjection::Make(view.Navigation().Camera(), view.PixelSize());
        const auto bounds = view.GetGeometry().WindowBounds();
        if (!projection.HasValue() || !bounds) {
            return {};
        }

        const Vec2 at = SectionClickAt - bounds.Value().min;
        return projection.Value().PixelToRay(Vec2d(at.x, at.y)).origin;
    }

    // control·shift를 누른 채 왼쪽 단추로 누른다.
    void Click(bool control = false, bool shift = false) noexcept {
        const input::Key keys[] = {input::Key::LeftControl, input::Key::LeftShift};
        const bool held[] = {control, shift};
        for (usize index = 0; index < 2; ++index) {
            if (held[index]) {
                (void)screen->app.RouteKey(0, input::InputEvent::KeyDown(keys[index]));
            }
        }

        screen->Click();
        for (usize index = 0; index < 2; ++index) {
            if (held[index]) {
                (void)screen->app.RouteKey(0, input::InputEvent::KeyUp(keys[index]));
            }
        }
    }

    // 기다리는 클릭에 답한다: 칸 cell이 element이고 나머지는 비었다.
    bool Answer(uint32 element, usize cell = AnswerCenter) noexcept {
        Array<render::EditorPickRequest> requests(scene.allocator);
        if (!Viewport().CollectEditorPicks(render::ViewDesc{}, requests) || requests.Size() != 1u) {
            return false;
        }

        Viewport().OnSceneViewDrawn();
        render::EditorPickResult result(scene.allocator);
        result.request = requests[0].request;
        result.origin = requests[0].point - IntVec2(AnswerSide / 2, AnswerSide / 2);
        result.size = IntVec2(AnswerSide, AnswerSide);
        for (usize index = 0; index < static_cast<usize>(AnswerSide * AnswerSide); ++index) {
            if (!result.instances.TryPushBack(render::RenderInstanceId{}) ||
                !result.elements.TryPushBack(index == cell ? element : 0)) {
                return false;
            }
        }

        Viewport().OnEditorPickResult(result);
        return true;
    }

    Scene scene;
    PreviewWorlds worlds;
    PreviewConfig settings;
    FakeMesh mesh;
    editor::MeshCollisionEditing collisionEditing;
    // collisionEditing이 고른 것이다.
    editor::CollisionViewState& collision;
    ui::CommandSet set;
    ui::BindingManager bindings;
    SharedPtr<ui::CommandList> editCommands;
    UniquePtr<SectionBench> screen;
    StaticMeshViewTool tool;
    SceneViewElements out;
    uint32 deletes = 0;
    bool ready = false;
};

} // namespace static_mesh_view_test
