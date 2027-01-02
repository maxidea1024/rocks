#include "FoliageModeSelfCheck.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../FoliageEditorLog.h"
#include "../Panel/FoliageAssetEntry.h"
#include "../Panel/FoliageEditorPanel.h"
#include "../Panel/FoliagePaletteCommands.h"
#include "../Panel/FoliagePalettePane.h"
#include "../Panel/FoliageTypesArea.h"
#include "FoliageEditorMode.h"

#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <AssetDatabase/LogicalPath.h>
#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Memory/SharedPtr.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorBackend/Transactions/TransactionScope.h>
#include <EditorBackend/WorldEditing/EditorLevelSession.h>
#include <EditorBackend/WorldEditing/WorldDocument.h>
#include <EditorFramework/DragDrop/AssetDragOperation.h>
#include <EditorFramework/Panels/PanelRegistry.h>
#include <EditorFramework/Shell/PanelSelfCheckContext.h>
#include <EditorViewport/EditorViewportProjection.h>
#include <EditorViewport/EditorViewportTestInput.h>
#include <EditorViewport/EditorViewportView.h>
#include <Foliage/Cells/FoliageCellComponent.generated.h>
#include <Foliage/Cells/FoliageCellComponent.h>
#include <Foliage/Display/FoliageWorldSubsystem.h>
#include <Foliage/FoliageAllocator.h>
#include <FoliageTools/Surface/FoliageBaseLookup.h>
#include <Localization/Loc.h>
#include <Object/EditObjects.h>
#include <Object/PropertyPath.h>
#include <Platform/Clock.h>
#include <UiCore/DragEvent.h>
#include <UiCore/Element.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Text/TextLabel.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>
#include <WorldIntegration/Components/InstancedStaticMeshComponent.generated.h>

namespace rocks {

namespace {

constexpr StringView SelfCheckMeshPath = "/Engine/BasicShapes/Cone";
// 끝나지 않는 고장을 끝내는 상한이다. 판정은 상태로 한다.
constexpr double SelfCheckLimitSeconds = 300.0;
// 누른 결과(화면에서 집기)를 기다리는 프레임이다. 넘으면 다시 누른다.
constexpr int32 SelfCheckPickFrames = 60;
// 대화상자에 답한 결과를 기다리는 프레임이다.
constexpr int32 SelfCheckAnswerFrames = 30;
constexpr float SelfCheckBrushSize = 300.0f;
// 식생의 원점은 바닥에 있고 원뿔의 절반이 그 위로 나온다. 누를 자리다.
constexpr double SelfCheckPlantHeight = 20.0;
constexpr double SelfCheckDragPixels = 60.0;
// 기본 밀도(10 m × 10 m에 100개)에서 붓 하나가 500개와 만 개를 놓는 반지름이다.
constexpr float SelfCheckLargeBrushSize = 1262.0f;
constexpr float SelfCheckHugeBrushSize = 6000.0f;
constexpr int32 SelfCheckDragSteps = 10;
// 바닥을 들어 올리는 높이(cm)다.
constexpr double SelfCheckGroundStep = 30.0;

struct SelfCheckScreen {
    FoliageToolKind tool = FoliageToolKind::Select;
    StringView fileName;
};

constexpr SelfCheckScreen SelfCheckScreens[] = {
    {FoliageToolKind::Select, "FoliageToolSelect.ppm"},
    {FoliageToolKind::Lasso, "FoliageToolLasso.ppm"},
    {FoliageToolKind::Paint, "FoliageToolPaint.ppm"},
    {FoliageToolKind::Reapply, "FoliageToolReapply.ppm"},
    {FoliageToolKind::Single, "FoliageToolSingle.ppm"},
    {FoliageToolKind::Fill, "FoliageToolFill.ppm"},
    {FoliageToolKind::Erase, "FoliageToolErase.ppm"}};

EditWrite RaiseSelfCheckGround(void* world, ObjectHandle ground, uint32) noexcept {
    const auto raised = static_cast<World*>(world)->With<SceneComponent>(
        ground, [](SceneComponent& component) noexcept {
            Transform place = component.RelativeTransform();
            place.translation.z += SelfCheckGroundStep;
            return component.SetRelativeTransform(place);
        });
    return raised ? EditWrite{EditWriteState::Written, true, ErrorCode::None}
                  : EditWrite{EditWriteState::NotWritten, false, raised.Error()};
}

double SelfCheckSecondsSince(uint64 start) noexcept {
    return static_cast<double>(platform::MonotonicTicks() - start) /
           static_cast<double>(platform::MonotonicTickFrequency());
}

} // namespace

FoliageModeSelfCheck::FoliageModeSelfCheck(FoliageEditorMode& mode,
                                           editor::EditorViewportView& view,
                                           const editor::PanelSelfCheckContext& context,
                                           const editor::PanelServices& services, World& world,
                                           editor::WorldDocument& document,
                                           FoliageEditorPanel& panel,
                                           FoliageVolumeSession* volumes) noexcept
    : mode_(mode), view_(view), context_(context), services_(services), world_(world),
      document_(document), panel_(panel), volumes_(volumes) {
}

bool FoliageModeSelfCheck::Run() noexcept {
    const FoliageToolKind tool = mode_.Session().Tool();
    const FoliageToolValues values = mode_.Session().Values();
    const FoliagePaletteLook look = mode_.PaletteLook();
    const bool isDone = CheckEmptyPalette() && CheckNewType() && CheckPaint() && CheckSelect() &&
                        CheckMove() && CheckGroundMove() && CheckDelete() && CheckLassoAndErase() &&
                        CheckScreens() && CheckReadOnlyLevel() && CheckVolume() &&
                        MeasureLargeAmounts();
    mode_.SetTool(tool);
    mode_.SetValues(values);
    mode_.SetPaletteLook(look);
    return isDone && isPassed_;
}

// --- 단계

bool FoliageModeSelfCheck::CheckEmptyPalette() noexcept {
    mode_.SetTool(FoliageToolKind::Paint);
    const FoliagePalettePane* const palette = Palette();
    return Expect(palette != nullptr && Draw() && mode_.Session().Types().Count() == 0 &&
                      palette->EmptyHint()->GetVisibility() != ui::Visibility::Collapsed,
                  "the palette of a new level is empty and says how to add foliage") &&
           Capture("FoliageEmptyPalette.ppm");
}

bool FoliageModeSelfCheck::CheckNewType() noexcept {
    const auto path = ParseLogicalPath(FoliageAllocator(), SelfCheckMeshPath);
    const auto mesh = path && services_.assets != nullptr
                          ? services_.assets->Service().Index().FindByPath(path.Value())
                          : Result<const AssetIndexEntry*>::Failure(ErrorCode::NotFound);
    auto drag = SharedPtr<editor::AssetDragOperation>::TryMake(
        FoliageAllocator(), FoliageAllocator(), services_.shaper);
    if (!Expect(mesh && drag && context_.sendModalKey.IsBound(),
                "the engine cone can be dragged to the palette")) {
        return false;
    }

    const editor::AssetDragItem item{
        .path = SelfCheckMeshPath, .asset = mesh.Value()->id, .type = mesh.Value()->type};
    FoliagePalettePane& palette = *Palette();
    ui::DragEvent event;
    event.operation = drag.Value();
    const usize undos = UndoCount();
    if (!Expect(drag.Value()->Initialize(Span<const editor::AssetDragItem>(&item, 1),
                                         Text(Invariant("Cone"))) &&
                    palette.OnDragOver(event) == ui::DragOverReply::Accept && palette.OnDrop(event),
                "the palette takes a static mesh")) {
        return false;
    }

    if (context_.captureModal.IsBound()) {
        (void)Expect(context_.captureModal.Execute("FoliageNewTypeDialog.ppm"),
                     "the question about the new foliage type is captured");
    }

    const auto hasType = [this]() noexcept { return mode_.Session().Types().Count() == 1; };
    bool isDrawn = context_.sendModalKey.Execute(input::InputEvent::KeyDown(input::Key::Enter));
    // 창이 이름을 받으면 그 자리에서 만든다. 목록에 보이기까지 몇 프레임이다.
    for (int32 frame = 0; frame < SelfCheckAnswerFrames && isDrawn && !hasType(); ++frame) {
        isDrawn = context_.drawFrames.Execute();
    }

    const bool isMade = isDrawn && hasType();
    if (!isMade) {
        // 이름을 받지 않은 창이 남으면 뒤의 검사가 모두 막힌다.
        (void)context_.sendModalKey.Execute(input::InputEvent::KeyDown(input::Key::Escape));
    }

    const Span<const AssetId> chosen = palette.Commands().Chosen();
    if (!Expect(isMade && chosen.Size() == 1 && UndoCount() == undos + 1,
                "Enter makes a foliage type of the mesh and the palette chooses it")) {
        return false;
    }

    type_ = chosen[0];
    const auto isReady = [this]() noexcept {
        const FoliageToolType* const type = Type();
        return type != nullptr && !type->isStale && type->problem == ErrorCode::None;
    };
    return Expect(DrawUntil(Delegate<bool()>::CreateLambda(isReady)),
                  "the new foliage type can be painted") &&
           Capture("FoliagePalette.ppm");
}

bool FoliageModeSelfCheck::CheckPaint() noexcept {
    FoliageToolValues values = mode_.Session().Values();
    values.brushSize = SelfCheckBrushSize;
    values.paintDensity = 1.0f;
    mode_.SetValues(values);
    const usize undos = UndoCount();
    const Vec2d center = Center();
    const bool isPainted =
        Send(ui::PointerEventType::Move, center) && Send(ui::PointerEventType::Down, center) &&
        DrawUntil(Delegate<bool()>::CreateLambda([this]() noexcept { return PlantCount() > 1; }));
    if (!Expect(isPainted, "holding the button over the ground paints foliage")) {
        (void)Send(ui::PointerEventType::Up, center);
        return false;
    }

    (void)Expect(NearestPlant().HasValue() || DrawUntil(Delegate<bool()>::CreateLambda(
                                                  [this]() { return NearestPlant().HasValue(); })),
                 "the painted foliage is shown while the button is held");
    (void)Capture("FoliagePaint.ppm");
    if (!Expect(Send(ui::PointerEventType::Up, center) && Draw() && UndoCount() == undos + 1,
                "one press of the brush is one undo step")) {
        return false;
    }

    const usize count = PlantCount();
    return Expect(Undo() && PlantCount() == 0, "undo removes the painted foliage") &&
           Expect(Redo() && PlantCount() == count, "redo brings the painted foliage back");
}

bool FoliageModeSelfCheck::CheckSelect() noexcept {
    mode_.SetTool(FoliageToolKind::Select);
    const auto isOne = [this]() noexcept { return mode_.Session().Selection().Count() == 1; };
    const uint64 start = platform::MonotonicTicks();
    // 메시가 아직 그려지지 않았으면 바닥이 집힌다. 그려질 때까지 다시 누른다.
    while (!isOne() && SelfCheckSecondsSince(start) < SelfCheckLimitSeconds) {
        const Optional<Vec2d> plant = NearestPlant();
        if (!Draw() || (plant && (!Send(ui::PointerEventType::Move, *plant) ||
                                  !Send(ui::PointerEventType::Down, *plant) ||
                                  !Send(ui::PointerEventType::Up, *plant)))) {
            break;
        }

        for (int32 frame = 0; frame < SelfCheckPickFrames && !isOne() && Draw(); ++frame) {
        }
    }

    return Expect(isOne(), "clicking a plant selects only that plant") &&
           Capture("FoliageSelect.ppm");
}

bool FoliageModeSelfCheck::CheckMove() noexcept {
    const auto frame = mode_.Session().Gizmo().Frame(editor::EditorViewportGizmoSpace::World);
    const auto grab = frame ? editor::FindGizmoMoveGrab(view_, *frame, SelfCheckDragPixels)
                            : Optional<editor::EditorViewportGizmoGrab>();
    const Optional<Vec3d> before = PlaceOf(mode_.Session().Selection().Keys()[0]);
    if (!Expect(grab && before, "the selected plant has a gizmo")) {
        return false;
    }

    const usize undos = UndoCount();
    const usize count = PlantCount();
    const bool isDragged = Send(ui::PointerEventType::Move, grab->from) &&
                           Send(ui::PointerEventType::Down, grab->from) &&
                           mode_.Session().Gizmo().IsDragging() &&
                           Send(ui::PointerEventType::Move, grab->to) && Draw();
    if (!Expect(Send(ui::PointerEventType::Up, grab->to) && isDragged && Draw(),
                "the gizmo of the plant takes a drag")) {
        return false;
    }

    const FoliageSelection& selection = mode_.Session().Selection();
    const Optional<Vec3d> after =
        selection.Count() == 1 ? PlaceOf(selection.Keys()[0]) : Optional<Vec3d>();
    return Expect(after && (*after - *before).Length() > 1.0 && PlantCount() == count &&
                      UndoCount() == undos + 1,
                  "the drag moves the plant in one undo step");
}

bool FoliageModeSelfCheck::CheckGroundMove() noexcept {
    const FoliageInstanceKey plant = mode_.Session().Selection().Keys()[0];
    FoliageBaseLookup bases(world_);
    const auto ground = bases.Find(plant);
    const Optional<Vec3d> before = PlaceOf(plant);
    PropertyPathBuffer path;
    auto lease = world_.Objects().Types().Acquire(ObjectTypeIdOf<SceneComponent>());
    if (!Expect(ground && !ground.Value().IsNull() && before && lease &&
                    ParsePropertyPath(lease.Value(), StringView("relativeTransform"), path).IsOk(),
                "the painted foliage knows its ground")) {
        return false;
    }

    const usize undos = UndoCount();
    const EditItem items[] = {{path.View(), EditChangeKind::Committed}};
    bool isMoved = false;
    {
        editor::TransactionScope scope(document_.History(), "Move Ground");
        const auto edited = EditObjects(world_.Objects(), world_.Access(),
                                        {Span<const ObjectHandle>(&ground.Value(), 1),
                                         Span<const EditItem>(items), EditOrigin::User},
                                        &RaiseSelfCheckGround, &world_);
        isMoved = edited && edited.Value().written == 1;
    }

    // 바닥은 칸을 넘지 않게 위로만 옮겼으므로 식생의 번호가 그대로다.
    const auto isRaised = [this, &plant, &before](double height) noexcept {
        const Optional<Vec3d> place = PlaceOf(plant);
        return place && (*place - *before - Vec3d(0.0, 0.0, height)).Length() < 0.1;
    };
    if (!Expect(isMoved && Draw() && isRaised(SelfCheckGroundStep) && UndoCount() == undos + 1,
                "foliage follows its ground in one undo step")) {
        return false;
    }

    (void)Capture("FoliageGroundMove.ppm");
    return Expect(Undo() && isRaised(0.0) && UndoCount() == undos,
                  "undo moves the ground and the foliage back");
}

bool FoliageModeSelfCheck::CheckDelete() noexcept {
    const FoliageInstanceKey plant = mode_.Session().Selection().Keys()[0];
    const usize count = PlantCount();
    ui::Application* const app = ui::Application::Find(view_);
    const auto pressed = app != nullptr
                             ? app->RouteKey(0, input::InputEvent::KeyDown(input::Key::Delete))
                             : Result<bool>::Failure(ErrorCode::NotFound);
    (void)(app != nullptr && app->RouteKey(0, input::InputEvent::KeyUp(input::Key::Delete)));
    return Expect(pressed && pressed.Value() && Draw() && PlantCount() + 1 == count,
                  "Delete removes the selected plant") &&
           Expect(Undo() && PlantCount() == count && mode_.Session().Selection().Contains(plant),
                  "undo brings the plant back selected");
}

bool FoliageModeSelfCheck::CheckLassoAndErase() noexcept {
    const Vec2d center = Center();
    const Vec2d aside = center + Vec2d(SelfCheckDragPixels, 0.0);
    mode_.SetTool(FoliageToolKind::Lasso);
    // 고른 식생의 gizmo가 누를 자리에 있으면 그것이 먼저 잡힌다.
    mode_.Run(FoliageToolCommand::Deselect);
    const bool isLassoed = Send(ui::PointerEventType::Move, center) &&
                           Send(ui::PointerEventType::Down, center) && Draw() &&
                           Send(ui::PointerEventType::Move, aside) &&
                           DrawUntil(Delegate<bool()>::CreateLambda([this]() noexcept {
                               return mode_.Session().Selection().Count() > 1;
                           }));
    if (!Expect(Send(ui::PointerEventType::Up, aside) && isLassoed && Draw(),
                "dragging the lasso selects the plants under it")) {
        return false;
    }

    (void)Capture("FoliageLasso.ppm");
    mode_.SetTool(FoliageToolKind::Erase);
    const usize count = PlantCount();
    const bool isErased = Send(ui::PointerEventType::Down, center) &&
                          DrawUntil(Delegate<bool()>::CreateLambda(
                              [this, count]() noexcept { return PlantCount() < count; }));
    return Expect(Send(ui::PointerEventType::Up, center) && isErased && Draw(),
                  "holding the button with the eraser removes foliage");
}

bool FoliageModeSelfCheck::CheckScreens() noexcept {
    bool isCaptured = true;
    for (const SelfCheckScreen& screen : SelfCheckScreens) {
        mode_.SetTool(screen.tool);
        isCaptured = Draw() && Capture(screen.fileName) && isCaptured;
    }

    FoliagePaletteLook look = mode_.PaletteLook();
    look.showsList = true;
    mode_.SetPaletteLook(look);
    return Draw() && Capture("FoliagePaletteList.ppm") && isCaptured;
}

bool FoliageModeSelfCheck::CheckReadOnlyLevel() noexcept {
    // 파일과 다르게 열린 레벨(모르는 타입을 건너뛴 레벨)과 같은 상태로 둔다.
    EditorPackageSet& packages = services_.assets->Packages();
    const AssetId level = services_.levels->LevelId();
    if (!Expect(packages.MarkReadOnly(level).IsOk() && services_.levels->IsReadOnly(),
                "the level becomes read-only")) {
        return false;
    }

    mode_.SetTool(FoliageToolKind::Paint);
    const usize count = PlantCount();
    const usize undos = UndoCount();
    const Vec2d center = Center();
    const bool isSent = Draw() && Send(ui::PointerEventType::Move, center) &&
                        Send(ui::PointerEventType::Down, center) && Draw() &&
                        Send(ui::PointerEventType::Up, center) && Draw();
    bool isBlocked = Expect(isSent && PlantCount() == count && UndoCount() == undos,
                            "the brush does not change a read-only level");
    isBlocked =
        Expect(!mode_.BlockText().IsEmpty(), "the panel says that the level is read-only") &&
        isBlocked;
    isBlocked = Capture("FoliageReadOnlyLevel.ppm") && isBlocked;
    return Expect(packages.ClearReadOnly(level).IsOk() && Draw() && mode_.BlockText().IsEmpty(),
                  "the level can be edited again") &&
           isBlocked;
}

bool FoliageModeSelfCheck::MeasureLargeAmounts() noexcept {
    mode_.SetTool(FoliageToolKind::Paint);
    const Vec2d center = Center();
    for (const float size : {SelfCheckLargeBrushSize, SelfCheckHugeBrushSize}) {
        FoliageToolValues values = mode_.Session().Values();
        values.brushSize = size;
        values.paintDensity = 1.0f;
        mode_.SetValues(values);
        const usize before = PlantCount();
        const bool isMoved = Send(ui::PointerEventType::Move, center);
        // 누르는 순간에 한 번 찍는다.
        const uint64 start = platform::MonotonicTicks();
        const bool isPressed = Send(ui::PointerEventType::Down, center);
        const double seconds = SelfCheckSecondsSince(start);
        const usize added = PlantCount() - before;
        if (!Expect(Send(ui::PointerEventType::Up, center) && isMoved && isPressed && Draw() &&
                        added > 0,
                    "the large brush paints foliage")) {
            return false;
        }

        Log::Info(LogFoliageEditor, "Foliage self-check: one brush stamp placed {Count} in {Ms} ms",
                  added, seconds * 1000.0);
    }

    mode_.SetTool(FoliageToolKind::Select);
    uint64 start = platform::MonotonicTicks();
    mode_.Run(FoliageToolCommand::SelectAll);
    const double selected = SelfCheckSecondsSince(start);
    const usize count = mode_.Session().Selection().Count();
    if (!Expect(Draw() && count == PlantCount(), "every plant is selected")) {
        return false;
    }

    const auto frame = mode_.Session().Gizmo().Frame(editor::EditorViewportGizmoSpace::World);
    const auto grab = frame ? editor::FindGizmoMoveGrab(view_, *frame, SelfCheckDragPixels)
                            : Optional<editor::EditorViewportGizmoGrab>();
    if (!Expect(grab.HasValue(), "the selected plants have a gizmo")) {
        return false;
    }

    bool isMoving = Send(ui::PointerEventType::Move, grab->from) &&
                    Send(ui::PointerEventType::Down, grab->from) &&
                    mode_.Session().Gizmo().IsDragging();
    double moved = 0.0;
    double drawn = 0.0;
    for (int32 step = 1; step <= SelfCheckDragSteps && isMoving; ++step) {
        const double part = static_cast<double>(step) / SelfCheckDragSteps;
        start = platform::MonotonicTicks();
        isMoving = Send(ui::PointerEventType::Move, grab->from + (grab->to - grab->from) * part);
        moved += SelfCheckSecondsSince(start);
        start = platform::MonotonicTicks();
        isMoving = isMoving && context_.drawFrames.Execute();
        drawn += SelfCheckSecondsSince(start);
    }

    Log::Info(LogFoliageEditor,
              "Foliage self-check: selecting {Count} plants took {SelectMs} ms; one drag of them "
              "took {MoveMs} ms and drawing it took {DrawMs} ms (a few frames)",
              count, selected * 1000.0, moved * 1000.0 / SelfCheckDragSteps,
              drawn * 1000.0 / SelfCheckDragSteps);
    return Expect(Send(ui::PointerEventType::Up, grab->to) && isMoving && Draw(),
                  "every plant is dragged");
}

// --- 도움 함수

bool FoliageModeSelfCheck::Expect(bool condition, StringView what) noexcept {
    if (!condition) {
        Log::Error(LogFoliageEditor, "Foliage mode self-check failed: {What}", what);
        isPassed_ = false;
    }

    return condition;
}

bool FoliageModeSelfCheck::Capture(StringView fileName) noexcept {
    return !context_.capture.IsBound() ||
           Expect(context_.capture.Execute(fileName), "the foliage mode is captured");
}

bool FoliageModeSelfCheck::Draw() noexcept {
    // 앞의 것이 바꾼 식생은 다음 World Tick에 보이고, 화면은 그다음에 맞는다.
    return context_.drawFrames.Execute() && context_.drawFrames.Execute();
}

bool FoliageModeSelfCheck::DrawUntil(const Delegate<bool()>& isDone) noexcept {
    const uint64 start = platform::MonotonicTicks();
    while (!isDone.Execute()) {
        if (SelfCheckSecondsSince(start) > SelfCheckLimitSeconds ||
            !context_.drawFrames.Execute()) {
            return false;
        }
    }

    return true;
}

bool FoliageModeSelfCheck::Send(ui::PointerEventType type, const Vec2d& pixel) noexcept {
    return editor::SendEditorViewportPointer(view_, type, pixel);
}

bool FoliageModeSelfCheck::Undo() noexcept {
    editor::CommandHeader header;
    header.document = document_.Id();
    return services_.levels->Commands().Undo(header).IsSuccess() && Draw();
}

bool FoliageModeSelfCheck::Redo() noexcept {
    editor::CommandHeader header;
    header.document = document_.Id();
    return services_.levels->Commands().Redo(header).IsSuccess() && Draw();
}

usize FoliageModeSelfCheck::UndoCount() const noexcept {
    return document_.History().UndoCount();
}

FoliagePalettePane* FoliageModeSelfCheck::Palette() const noexcept {
    return panel_.Types() != nullptr ? panel_.Types()->Palette() : nullptr;
}

const FoliageToolType* FoliageModeSelfCheck::Type() const noexcept {
    return mode_.Session().Types().Find(type_);
}

usize FoliageModeSelfCheck::PlantCount() const noexcept {
    const auto* const foliage = world_.GetSubsystem<FoliageWorldSubsystem>();
    Array<ObjectHandle> cells(FoliageAllocator());
    if (foliage == nullptr || !foliage->AppendCells(cells)) {
        return 0;
    }

    usize count = 0;
    for (const ObjectHandle& each : cells) {
        (void)world_.With<FoliageCellComponent>(
            each, [&count](const FoliageCellComponent& cell) noexcept {
                for (const FoliageEditBlock& block : cell.Blocks()) {
                    count += block.instances.Size();
                }
            });
    }

    return count;
}

Optional<Vec3d> FoliageModeSelfCheck::PlaceOf(const FoliageInstanceKey& plant) const noexcept {
    const auto* const foliage = world_.GetSubsystem<FoliageWorldSubsystem>();
    const auto shown = foliage != nullptr
                           ? foliage->FindDisplayed(plant.cell, plant.block, plant.id)
                           : Optional<FoliageDisplayedInstance>();
    if (!shown) {
        return {};
    }

    const auto place = world_.With<InstancedStaticMeshComponent>(
        shown->component, [&shown](const InstancedStaticMeshComponent& component) noexcept {
            return component.GetInstanceTransform(shown->index, true);
        });
    return place ? Optional<Vec3d>(place.Value().translation) : Optional<Vec3d>();
}

Optional<Vec2d> FoliageModeSelfCheck::NearestPlant() const noexcept {
    const auto projection =
        editor::EditorViewportProjection::Make(view_.Navigation().Camera(), view_.PixelSize());
    const auto* const foliage = world_.GetSubsystem<FoliageWorldSubsystem>();
    Array<ObjectHandle> cells(FoliageAllocator());
    Array<FoliageInstanceKey> plants(FoliageAllocator());
    if (!projection || foliage == nullptr || !foliage->AppendCells(cells)) {
        return {};
    }

    for (const ObjectHandle& each : cells) {
        (void)world_.With<FoliageCellComponent>(
            each, [&plants, &each](const FoliageCellComponent& cell) noexcept {
                for (uint32 block = 0; block < cell.Blocks().Size(); ++block) {
                    for (const FoliageInstance& instance : cell.Blocks()[block].instances) {
                        (void)plants.TryPushBack({each, block, instance.id});
                    }
                }
            });
    }

    const Vec2d center = Center();
    Optional<Vec2d> nearest;
    for (const FoliageInstanceKey& plant : plants) {
        const Optional<Vec3d> place = PlaceOf(plant);
        const Optional<Vec2d> pixel =
            place ? projection->WorldToPixel(*place + Vec3d(0.0, 0.0, SelfCheckPlantHeight))
                  : Optional<Vec2d>();
        if (pixel && (!nearest || (*pixel - center).Length() < (*nearest - center).Length())) {
            nearest = pixel;
        }
    }

    return nearest;
}

Vec2d FoliageModeSelfCheck::Center() const noexcept {
    const IntVec2 size = view_.PixelSize();
    return Vec2d(size.x * 0.5, size.y * 0.5);
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
