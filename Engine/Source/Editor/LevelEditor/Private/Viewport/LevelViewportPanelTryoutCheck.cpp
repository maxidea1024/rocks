#include "../LevelEditorLog.h"
#include "LevelViewportFocus.h"
#include "LevelViewportGizmo.h"
#include "LevelViewportPanel.h"

#include <AssetDatabase/LogicalPath.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/ScopeExit.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorBackend/Documents/EditDocumentGate.h>
#include <EditorBackend/Selection/SelectionSet.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorBackend/WorldEditing/EditorLevelSession.h>
#include <EditorBackend/WorldEditing/WorldDocument.h>
#include <EditorFramework/Shell/PanelSelfCheckContext.h>
#include <EditorViewport/EditorViewportProjection.h>
#include <UiFramework/Application/Application.h>
#include <World/Actor.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>
#include <WorldIntegration/Actors/StaticMeshActor.generated.h>
#include <WorldIntegration/Components/StaticMeshComponent.generated.h>

// 조종을 놓은 레벨 viewport의 self-check다(Docs/Design/RocksStrata 54.5절): 도는 게임이 만든 큐브를
// 창 포인터로 눌러 고르고, 기즈모로 끌고, undo로 되돌린다. 기록은 게임 World의 것이고 편집 레벨은
// 그대로다.
namespace rocks::editor {

namespace {

constexpr StringView TryoutCheckCubePath = "/Engine/BasicShapes/Cube";
constexpr StringView TryoutCheckPickFileName = "TryoutEjectedPicking.ppm";
constexpr StringView TryoutCheckDragFileName = "TryoutEjectedDrag.ppm";
// 이동 Z축 화살표 몸통(gizmo 단위)과 끄는 거리(논리 픽셀)다.
constexpr double TryoutCheckHandleUnits = 79.0;
constexpr float TryoutCheckDragPixels = -60.0f;
// 끈 큐브가 적어도 이만큼(cm) 움직였는지와 되돌린 자리의 허용 오차다.
constexpr double TryoutCheckMoved = 1.0;
constexpr double TryoutCheckTolerance = 0.01;
// 빈 곳은 viewport 크기의 1/8 자리다.
constexpr float TryoutCheckEmptyShare = 0.125f;

// at에 움직일 수 있는 큐브를 둔다. 실패하면 null이다.
ObjectHandle SpawnTryoutCheckCube(Allocator& allocator, World& world, AssetId mesh,
                                  const Vec3d& at) noexcept {
    auto actor = world.SpawnActorDeferred<StaticMeshActor>(
        SpawnParams::At(Transform(Quatd(), at, Vec3d::One())));
    if (!actor) {
        return {};
    }

    const auto root =
        world.With<StaticMeshActor>(actor.Value(), [](StaticMeshActor& value) noexcept {
            return value.StaticMeshComponentHandle();
        });
    const auto prepared = root ? world.With<StaticMeshComponent>(
                                     root.Value(),
                                     [&allocator, mesh](StaticMeshComponent& component) noexcept {
                                         component.SetMobility(ComponentMobility::Movable);
                                         SoftObjectRef<StaticMesh> reference(allocator);
                                         return reference.TryAssign(mesh, "").IsOk() &&
                                                component.SetStaticMesh(reference).IsOk();
                                     })
                               : Result<bool>::Failure(root.Error());
    const bool ready = prepared && prepared.Value();
    if (!world.FinishSpawning(actor.Value()) || !ready) {
        (void)world.DestroyActor(actor.Value());
        return {};
    }

    return actor.Value();
}

} // namespace

bool LevelViewportPanel::CheckTryoutEditing(const PanelSelfCheckContext& context) noexcept {
    bool passed = true;
    const auto expect = [&passed](bool condition, StringView what) noexcept {
        if (!condition) {
            Log::Error(LogLevelEditor, "Shell self-test check failed: {What}", what);
            passed = false;
        }

        return condition;
    };

    World* const world = worldSource_->GetWorld();
    WorldDocument* const document = worldSource_->Document();
    ui::Application* const app = ui::Application::Find(*viewport_);
    const Result<Box2<float>> bounds = viewport_->GetGeometry().WindowBounds();
    const auto path = ParseLogicalPath(allocator_, TryoutCheckCubePath);
    const EditorViewportCamera& camera = viewport_->Navigation().Camera();
    const auto projection = EditorViewportProjection::Make(camera, viewport_->PixelSize());
    if (!expect(world != nullptr && document != nullptr && document->Gate() != nullptr &&
                    app != nullptr && bounds && path && projection.HasValue() &&
                    args_.assets != nullptr && context.drawFrames.IsBound(),
                "the ejected level viewport shows the running game")) {
        return false;
    }

    const auto mesh = args_.assets->Service().Index().FindByPath(path.Value());
    if (!expect(mesh.IsOk(), "the engine cube is indexed")) {
        return false;
    }

    // 게임 World의 Actor는 문 안에서 만들고 지운다(54.2절).
    const auto inGame = [document](const auto& run) noexcept {
        if (!document->Gate()->Enter()) {
            return false;
        }

        run();
        document->Gate()->Leave();
        return true;
    };
    const Vec3d origin = LevelViewportPlacementLocation(camera);
    ObjectHandle cube{};
    if (!expect(inGame([&]() noexcept {
                    cube = SpawnTryoutCheckCube(allocator_, *world, mesh.Value()->id, origin);
                }) &&
                    !cube.IsNull(),
                "the running game spawns a cube")) {
        return false;
    }

    const WorldDocument* const edited = session_.Document();
    const usize editedRecords = edited != nullptr ? edited->History().UndoCount() : 0;
    const Vec2 size = bounds.Value().max - bounds.Value().min;
    const Vec2 center = bounds.Value().min + size * 0.5f;
    Vec2 cursor = center;
    const auto route = [app, &cursor](ui::PointerEventType type) noexcept {
        ui::PointerEvent event{type, cursor};
        event.button = input::MouseButton::Left;
        return app->RoutePointer(event).IsOk();
    };
    const auto click = [&](const Vec2& at) noexcept {
        const uint64 target = picking_.AppliedResults() + 1;
        cursor = at;
        return route(ui::PointerEventType::Move) && route(ui::PointerEventType::Down) &&
               route(ui::PointerEventType::Up) && DrawUntilPickApplied(context, target);
    };

    // 메시가 올라올 때까지 기다린 뒤, 창 포인터로 비우고 다시 고른다.
    const SelectionSet& selection = document->Selection();
    const IntVec2 pixels = viewport_->PixelSize();
    expect(ClickUntilPicked(context, {pixels.x / 2, pixels.y / 2}, cube),
           "a cube of the running game is drawn and can be picked");
    expect(click(bounds.Value().min + size * TryoutCheckEmptyShare) && selection.Count() == 0,
           "clicking an empty spot clears the selection of the running game");
    expect(click(center) && selection.Count() == 1 && selection.Contains(cube),
           "clicking the cube of the running game selects it");
    if (context.capture.IsBound()) {
        expect(context.capture.Execute(TryoutCheckPickFileName),
               "the picked cube of the running game is captured");
    }

    const auto heightOf = [world, cube]() noexcept {
        const auto root =
            world->With<Actor>(cube, [](Actor& actor) noexcept { return actor.RootComponent(); });
        const auto at = world->With<SceneComponent>(
            root ? root.Value() : ObjectHandle(),
            [](SceneComponent& component) noexcept { return component.WorldLocation(); });
        return at ? at.Value().z : 0.0;
    };
    const TransactionHistory& history = document->History();
    const usize records = history.UndoCount();
    const EditorViewportGizmoMode mode = gizmo_->Mode();
    gizmo_->SetMode(EditorViewportGizmoMode::Translate);
    const double dpi = static_cast<double>(viewport_->DpiScale());
    const double unitWorld =
        projection->WorldPerPixel(origin) * EditorViewportGizmoSizeCoefficient * dpi;
    const Optional<Vec2d> handle =
        projection->WorldToPixel(origin + Vec3d::UnitZ() * (TryoutCheckHandleUnits * unitWorld));
    // 창 자리는 물리 픽셀이 아니라 배치 단위다.
    const float scale = size.x / static_cast<float>(pixels.x);
    if (expect(handle.HasValue(), "the gizmo of the running game is in the viewport")) {
        cursor = bounds.Value().min +
                 Vec2(static_cast<float>(handle->x), static_cast<float>(handle->y)) * scale;
        expect(route(ui::PointerEventType::Move) && route(ui::PointerEventType::Down) &&
                   gizmo_->IsDragging(),
               "the gizmo of a game actor is grabbed");
        cursor.y += TryoutCheckDragPixels;
        expect(route(ui::PointerEventType::Move) && context.drawFrames.Execute() &&
                   gizmo_->IsDragging(),
               "the game runs while its actor is dragged");
        if (context.capture.IsBound()) {
            expect(context.capture.Execute(TryoutCheckDragFileName),
                   "the dragged cube of the running game is captured");
        }

        expect(route(ui::PointerEventType::Up) && !gizmo_->IsDragging() &&
                   history.UndoCount() == records + 1 && heightOf() > origin.z + TryoutCheckMoved,
               "dragging the gizmo moves the actor of the running game");
        CommandHeader header;
        header.document = document->Id();
        expect(worldSource_->Commands().Undo(header).IsSuccess() &&
                   math::Abs(heightOf() - origin.z) <= TryoutCheckTolerance,
               "undo moves the actor of the running game back");
    }

    gizmo_->SetMode(mode);
    expect(edited == nullptr || edited->History().UndoCount() == editedRecords,
           "editing the running game leaves the edited level alone");
    expect(inGame([&]() noexcept { (void)world->DestroyActor(cube); }) &&
               context.drawFrames.Execute() && document->Selection().Count() == 0,
           "the destroyed cube leaves the selection of the running game");
    return passed;
}

} // namespace rocks::editor
