#include "../LevelEditorLog.h"
#include "../Placement/PlacementMenus.h"
#include "LevelViewportFocus.h"
#include "LevelViewportInteraction.h"
#include "LevelViewportPanel.h"

#include <AssetDatabase/LogicalPath.h>
#include <Base/Compiler.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <EditorBackend/Selection/SelectionSet.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorBackend/WorldEditing/EditorLevelSession.h>
#include <EditorBackend/WorldEditing/WorldDocument.h>
#include <EditorFramework/DragDrop/AssetDragOperation.h>
#include <EditorFramework/Menus/LevelEditorMenuContext.h>
#include <EditorFramework/Shell/PanelSelfCheckContext.h>
#include <EditorViewport/EditorViewportProjection.h>
#include <Platform/Clock.h>
#include <UiCore/DragEvent.h>
#include <World/Actor.generated.h>
#include <World/Lights/PointLight.generated.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/Primitives/ShapeLineList.h>
#include <World/Primitives/TriggerBox.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>
#include <WorldIntegration/Actors/StaticMeshActor.generated.h>

// 레벨 viewport 클릭·사각형 선택 self-check다(Docs/Design/RocksStrata 42.9절 6): 실제 렌더러에
// 큐브를 놓고 빈 곳 클릭·가운데 클릭·전체 사각형의 결과를 선택과 외곽선 표시로 본다. 트리거
// 상자(선으로만 그리는 편집 요소)도 모서리 선 클릭으로, 그려지는 모양이 없는 Point Light는 아이콘
// 클릭으로 고르는지 본다(45.6절). 큐브 위에 메시와 소리를 끌어 놓으면 그 면에 생기는지도
// 본다(42.10절 8).
namespace rocks::editor {

namespace {

constexpr StringView PickCheckCubePath = "/Engine/BasicShapes/Cube";
constexpr StringView PickCheckCaptureFileName = "LevelViewportPicking.ppm";
constexpr StringView PickCheckTriggerCaptureFileName = "LevelViewportTriggerPicking.ppm";
constexpr StringView PickCheckIconCaptureFileName = "LevelViewportIconPicking.ppm";
// 트리거 상자 반 크기(cm — UE ATriggerBox BoxExtent 40)다. 세로 모서리 가운데를 누른다.
constexpr double PickCheckTriggerHalfExtent = 40.0;
// 빈 곳 클릭 자리다(viewport 크기의 1/8 — 배치 거리의 큐브는 화면 가운데 1/8쯤만 덮는다).
constexpr int32 PickCheckEmptyDivisor = 8;
// 결과·메시 로드를 기다리는 상한이다(판정은 상태로 하고, 이 시간은 끝나지 않을 때의 실패
// 판정만이다).
constexpr double PickCheckLimitSeconds = 300.0;

// 큐브 위에 끌어 놓는 엔진 에셋과 그 캡처다(42.10절 8).
constexpr StringView DropCheckAssetPath = "/Engine/BasicShapes/Sphere";
constexpr StringView DropCheckCaptureFileName = "LevelViewportAssetDrop.ppm";
// 놓기 전, 끌고 있는 동안의 미리보기 캡처다(42.10절 6).
constexpr StringView DropCheckPreviewCaptureFileName = "LevelViewportDropPreview.ppm";
// SoundGraph 편집기의 검사가 self-test 프로젝트에 만든 소리와, 그것을 놓은 화면이다(아이콘과 감쇠
// 선). 이 검사가 먼저 돌았거나 소리 편집기가 없으면 건너뛴다.
constexpr StringView DropCheckSoundPath = "/Game/SelfTest/SC_SelfTestClip";
constexpr StringView DropCheckSoundCaptureFileName = "LevelViewportSoundDrop.ppm";
// 큐브 반 크기(cm)와 깊이로 푼 자리의 허용 오차다.
constexpr double DropCheckCubeHalfExtent = 50.0;
constexpr double DropCheckTolerance = 0.5;

// 검사하는 동안 이동 격자 스냅을 끄고 끝나면 되돌린다(저장하지 않는다). 큐브는 카메라 앞의 격자에
// 맞지 않는 자리에 있어, 격자에 붙은 에셋은 큐브의 면에서 벗어난다.
class DropCheckGridOff final {
public:
    explicit DropCheckGridOff(EditorViewportSnapping& snapping) noexcept
        : snapping_(snapping), wasOn_(snapping.IsOn(EditorViewportSnapKind::Location)) {
        (void)snapping_.Set(EditorViewportSnapKind::Location, false, EditorViewportSnapSave::Keep);
    }

    ~DropCheckGridOff() noexcept {
        (void)snapping_.Set(EditorViewportSnapKind::Location, wasOn_, EditorViewportSnapSave::Keep);
    }

    DropCheckGridOff(const DropCheckGridOff&) = delete;
    DropCheckGridOff& operator=(const DropCheckGridOff&) = delete;

private:
    EditorViewportSnapping& snapping_;
    bool wasOn_ = false;
};

// 상한 시계다.
class PickCheckDeadline {
public:
    bool Passed() const noexcept {
        const double elapsed = static_cast<double>(platform::MonotonicTicks() - start_) /
                               static_cast<double>(platform::MonotonicTickFrequency());
        return elapsed > PickCheckLimitSeconds;
    }

private:
    uint64 start_ = platform::MonotonicTicks();
};

} // namespace

bool LevelViewportPanel::ClickUntilPicked(const PanelSelfCheckContext& context, IntVec2 pixel,
                                          ObjectHandle wanted) noexcept {
    // 조종을 놓은 동안에는 게임 World의 선택이다.
    const WorldDocument* document = worldSource_->Document();
    if (document == nullptr) {
        return false;
    }

    const PickCheckDeadline deadline;
    const SelectionSet& selection = document->Selection();
    EditorViewportClick request;
    request.pointer.pixel = Vec2d(static_cast<double>(pixel.x), static_cast<double>(pixel.y));
    bool picked = false;
    while (!picked) {
        const uint64 target = picking_.AppliedResults() + 1;
        interaction_->OnClick(request);
        while (picking_.AppliedResults() < target) {
            if (deadline.Passed() || !context.drawFrames.Execute()) {
                return false;
            }
        }

        picked = selection.Count() == 1 && selection.Contains(wanted);
        if (!picked && deadline.Passed()) {
            return false;
        }
    }

    return true;
}

bool LevelViewportPanel::DrawUntilPickApplied(const PanelSelfCheckContext& context,
                                              uint64 target) noexcept {
    const PickCheckDeadline deadline;
    while (picking_.AppliedResults() < target) {
        if (deadline.Passed() || !context.drawFrames.Execute()) {
            return false;
        }
    }

    return true;
}

bool LevelViewportPanel::CheckPicking(const PanelSelfCheckContext& context) noexcept {
    bool passed = true;
    const auto expect = [&passed](bool condition, StringView what) noexcept {
        if (!condition) {
            Log::Error(LogLevelEditor, "Shell self-test check failed: {What}", what);
            passed = false;
        }

        return condition;
    };

    WorldDocument* document = session_.Document();
    const IntVec2 size = viewport_->PixelSize();
    if (!expect(document != nullptr && size.x > 0 && size.y > 0,
                "the level viewport has a level document and a size for picking")) {
        return false;
    }

    // 넣은 요청의 결과가 모두 적용될 때까지 셸 프레임을 돌린다. 상한은 기다림마다 새로 잰다(앞
    // 단계가 느려도 뒤 단계의 시간이 줄지 않게).
    const auto drawUntilApplied = [this, &context](uint64 target) noexcept {
        return DrawUntilPickApplied(context, target);
    };
    const auto click = [this, &drawUntilApplied](IntVec2 pixel) noexcept {
        const uint64 target = picking_.AppliedResults() + 1;
        EditorViewportClick request;
        request.pointer.pixel = Vec2d(static_cast<double>(pixel.x), static_cast<double>(pixel.y));
        interaction_->OnClick(request);
        return drawUntilApplied(target);
    };

    const usize undoBefore = document->History().UndoCount();
    const LevelEditorMenuContext menuContext{
        .levels = &session_, .types = session_.Types(), .assets = args_.assets};
    const bool placed =
        PlacementMenus::PlaceAsset(allocator_, menuContext, GeneratedType<StaticMeshActor>::Id(),
                                   PickCheckCubePath,
                                   LevelViewportPlacementLocation(viewport_->Navigation().Camera()))
            .IsSuccess();
    const SelectionSet& selection = document->Selection();
    if (!expect(placed && selection.Count() == 1, "a cube is placed in front of the viewport")) {
        return false;
    }

    const ObjectHandle cube = selection.Elements()[0];
    const auto cubeSelected = [&selection, cube]() noexcept {
        return selection.Count() == 1 && selection.Contains(cube);
    };
    const IntVec2 empty(size.x / PickCheckEmptyDivisor, size.y / PickCheckEmptyDivisor);
    const IntVec2 center(size.x / 2, size.y / 2);

    expect(click(empty) && selection.Count() == 0 && outline_.Marked().IsEmpty(),
           "clicking an empty spot clears the selection and its outline");

    // 메시가 아직 올라오지 않았으면 결과가 빈 곳이다 — 그려질 때까지 다시 누른다.
    expect(ClickUntilPicked(context, center, cube), "clicking the cube in the viewport selects it");
    expect(outline_.Marked().Size() == 1, "the selected cube is marked for the outline");
    if (context.capture.IsBound()) {
        expect(context.capture.Execute(PickCheckCaptureFileName),
               "the picked level viewport is captured");
    }

    expect(click(empty) && selection.Count() == 0, "clicking an empty spot clears the picked cube");
    const uint64 target = picking_.AppliedResults() + 1;
    EditorViewportMarquee marquee;
    marquee.end = IntVec2(size.x - 1, size.y - 1);
    interaction_->OnMarquee(marquee);
    expect(drawUntilApplied(target) && cubeSelected(),
           "a marquee over the viewport selects the cube");

    // 놓기와 선택 기록을 모두 되돌린다.
    CommandHeader header;
    header.document = document->Id();
    const auto undoAll = [this, document, &header, undoBefore]() noexcept {
        while (document->History().UndoCount() > undoBefore) {
            if (!session_.Commands().Undo(header).IsSuccess()) {
                return false;
            }
        }

        return document->Selection().Count() == 0;
    };
    expect(undoAll(), "undo removes the picked cube and its selection");

    // 트리거 상자는 메시가 없다 — 선의 편집 요소 id로 고른다(Renderer 49.8절).
    const Vec3d triggerAt = LevelViewportPlacementLocation(viewport_->Navigation().Camera());
    const bool triggerPlaced =
        PlacementMenus::PlaceActor(allocator_, menuContext, GeneratedType<TriggerBox>::Id(),
                                   triggerAt)
            .IsSuccess();
    const auto projection = EditorViewportProjection::Make(viewport_->Navigation().Camera(), size);
    const Optional<Vec2d> edge =
        projection.HasValue()
            ? projection.Value().WorldToPixel(
                  triggerAt + Vec3d(PickCheckTriggerHalfExtent, PickCheckTriggerHalfExtent, 0.0))
            : Optional<Vec2d>();
    if (!expect(triggerPlaced && selection.Count() == 1 && edge.HasValue(),
                "a trigger box is placed in front of the viewport")) {
        (void)undoAll();
        return false;
    }

    const ObjectHandle trigger = selection.Elements()[0];
    expect(click(empty) && selection.Count() == 0,
           "clicking an empty spot clears the trigger box selection");
    const IntVec2 wire(static_cast<int32>(edge.Value().x), static_cast<int32>(edge.Value().y));
    expect(click(wire) && selection.Count() == 1 && selection.Contains(trigger),
           "clicking a trigger box wire selects the trigger box");
    if (context.capture.IsBound()) {
        expect(context.capture.Execute(PickCheckTriggerCaptureFileName),
               "the picked trigger box is captured");
    }

    expect(undoAll(), "undo removes the trigger box and its selection");

    // Point Light는 화면 가운데의 아이콘으로 고른다. 그림이 아직 올라오지 않았으면 결과가 빈
    // 곳이다 — 그려질 때까지 다시 누른다.
    const bool lightPlaced =
        PlacementMenus::PlaceActor(allocator_, menuContext, GeneratedType<PointLight>::Id(),
                                   LevelViewportPlacementLocation(viewport_->Navigation().Camera()))
            .IsSuccess();
    if (!expect(lightPlaced && selection.Count() == 1,
                "a point light is placed in front of the viewport")) {
        (void)undoAll();
        return false;
    }

    const ObjectHandle light = selection.Elements()[0];
    expect(click(empty) && selection.Count() == 0,
           "clicking an empty spot clears the point light selection");
    expect(ClickUntilPicked(context, center, light),
           "clicking the point light icon selects the light");
    if (context.capture.IsBound()) {
        expect(context.capture.Execute(PickCheckIconCaptureFileName),
               "the picked point light icon is captured");
    }

    // 뒤 장면 검사는 빈 레벨을 본다.
    expect(undoAll(), "undo removes the point light and its selection");
    return passed;
}

bool LevelViewportPanel::CheckAssetDrop(const PanelSelfCheckContext& context) noexcept {
    bool passed = true;
    const auto expect = [&passed](bool condition, StringView what) noexcept {
        if (!condition) {
            Log::Error(LogLevelEditor, "Shell self-test check failed: {What}", what);
            passed = false;
        }

        return condition;
    };

    WorldDocument* document = session_.Document();
    World* world = session_.GetWorld();
    const IntVec2 size = viewport_->PixelSize();
    const Result<Box2<float>> bounds = viewport_->GetGeometry().WindowBounds();
    const auto path = ParseLogicalPath(allocator_, DropCheckAssetPath);
    if (!expect(document != nullptr && world != nullptr && size.x > 0 && size.y > 0 && bounds &&
                    path,
                "the level viewport can take a dropped asset")) {
        return false;
    }

    const auto entry = args_.assets->Service().Index().FindByPath(path.Value());
    if (!expect(entry.IsOk(), "the dropped engine asset is indexed")) {
        return false;
    }

    const usize undoBefore = document->History().UndoCount();
    CommandHeader header;
    header.document = document->Id();
    const auto undoAll = [this, document, &header, undoBefore]() noexcept {
        while (document->History().UndoCount() > undoBefore) {
            if (!session_.Commands().Undo(header).IsSuccess()) {
                return false;
            }
        }

        return document->Selection().Count() == 0;
    };

    const DropCheckGridOff gridOff(snapping_);
    // 커서 아래에 놓일 큐브다. 그려져 골라질 때까지 기다려야 놓기가 닿는다.
    const LevelEditorMenuContext menuContext{
        .levels = &session_, .types = session_.Types(), .assets = args_.assets};
    const Vec3d cubeAt = LevelViewportPlacementLocation(viewport_->Navigation().Camera());
    const SelectionSet& selection = document->Selection();
    const bool placed =
        PlacementMenus::PlaceAsset(allocator_, menuContext, GeneratedType<StaticMeshActor>::Id(),
                                   PickCheckCubePath, cubeAt)
            .IsSuccess();
    const IntVec2 center(size.x / 2, size.y / 2);
    if (!expect(placed && selection.Count() == 1 &&
                    ClickUntilPicked(context, center, selection.Elements()[0]),
                "the cube under the dropped asset is drawn")) {
        (void)undoAll();
        return false;
    }

    const ObjectHandle cube = selection.Elements()[0];
    const auto rootOf = [&](ObjectHandle actor) noexcept {
        const auto root =
            world->With<Actor>(actor, [](Actor& value) noexcept { return value.RootComponent(); });
        return root ? root.Value() : ObjectHandle();
    };
    // actor가 커서 아래 큐브 앞면에 있는지다(미리보기와 놓은 것이 같다).
    const auto checkPlace = [&](ObjectHandle actor) noexcept {
        const auto at = world->With<SceneComponent>(
            rootOf(actor), [](SceneComponent& value) noexcept { return value.WorldLocation(); });
        const Vec3d offset = at ? at.Value() - cubeAt : Vec3d::Zero();
        const double reach =
            math::Max(math::Abs(offset.x), math::Max(math::Abs(offset.y), math::Abs(offset.z)));
        expect(math::Abs(reach - DropCheckCubeHalfExtent) <= DropCheckTolerance,
               "the dropped asset sits on the face of the cube under the cursor");
        const auto projection =
            EditorViewportProjection::Make(viewport_->Navigation().Camera(), size);
        const Optional<Vec2d> pixel = projection.HasValue() && at
                                          ? projection.Value().WorldToPixel(at.Value())
                                          : Optional<Vec2d>();
        expect(pixel.HasValue() &&
                   math::Abs(pixel.Value().x - static_cast<double>(center.x) - 0.5) <= 1.0 &&
                   math::Abs(pixel.Value().y - static_cast<double>(center.y) - 0.5) <= 1.0,
               "the dropped asset sits under the cursor");
    };

    const auto drop = [&](StringView assetPath, const AssetIndexEntry& asset,
                          StringView previewCapture = {}) noexcept {
        auto drag = SharedPtr<AssetDragOperation>::TryMake(allocator_, allocator_, shaper_);
        const AssetDragItem items[] = {{.path = assetPath, .asset = asset.id, .type = asset.type}};
        if (!expect(drag && drag.Value()->Initialize(items, Text::FromValue(assetPath)),
                    "a drag of the asset is made")) {
            return false;
        }

        ui::DragEvent event;
        event.pointer.type = ui::PointerEventType::Move;
        event.pointer.position = bounds.Value().min + Vec2(static_cast<float>(center.x) + 0.5f,
                                                           static_cast<float>(center.y) + 0.5f);
        event.operation = drag.Value();
        const uint64 finished = assetDrop_.FinishedDrops() + 1;
        expect(OnDragOver(event) == ui::DragOverReply::Accept,
               "the level viewport accepts the asset from the asset browser");
        // 메시의 로드가 끝나 경계가 생길 때까지 미리보기를 기다린다(소리는 메시가 없어 만들어지기만
        // 하면 된다).
        const PickCheckDeadline previewDeadline;
        const auto previewShown = [&]() noexcept {
            const Span<const Guid> shown = dropPreview_.Entities();
            if (shown.IsEmpty()) {
                return false;
            }

            const auto root =
                world->With<Actor>(world->FindActorByEntityId(shown[0]),
                                   [](Actor& value) noexcept { return value.RootComponent(); });
            const auto extent = world->With<PrimitiveComponent>(
                root ? root.Value() : ObjectHandle(),
                [](PrimitiveComponent& value) noexcept { return value.Bounds().boxExtent.x; });
            return !extent || extent.Value() > 0.0;
        };
        bool drawing = true;
        while (drawing && !previewShown()) {
            drawing = !previewDeadline.Passed() && context.drawFrames.Execute();
        }

        // 보이는 미리보기 위를 다시 묻는다. 자기에게 걸리면 앞으로 튀어나온다.
        const Vec2 pointer = event.pointer.position;
        const Vec2 offsets[] = {Vec2(1.0f, 0.0f), Vec2(0.0f, 0.0f)};
        for (const Vec2 offset : offsets) {
            event.pointer.position = pointer + offset;
            drawing = drawing && OnDragOver(event) == ui::DragOverReply::Accept;
            while (drawing && dropPreview_.HasPending()) {
                drawing = !previewDeadline.Passed() && context.drawFrames.Execute();
            }
        }

        const Span<const Guid> shown = dropPreview_.Entities();
        checkPlace(shown.IsEmpty() ? ObjectHandle() : world->FindActorByEntityId(shown[0]));
        expect(drawing && context.drawFrames.Execute() && selection.Contains(cube),
               "the dragged asset is previewed without changing the selection");
        if (!previewCapture.IsEmpty() && context.capture.IsBound()) {
            expect(context.capture.Execute(previewCapture), "the preview is captured");
        }

        bool dropped = OnDrop(event);
        OnDragLeave(event);
        const PickCheckDeadline deadline;
        while (dropped && assetDrop_.FinishedDrops() < finished) {
            dropped = !deadline.Passed() && context.drawFrames.Execute();
        }

        if (!dropped) {
            // 뒤 검사에 놓기가 끼어들지 않게 한다.
            assetDrop_.Clear();
            EndDropPreview();
        }

        expect(dropPreview_.Entities().IsEmpty(), "the preview is removed after the drop");
        if (dropped && args_.placement != nullptr) {
            // 기본 도형은 메뉴와 같은 경로 항목, 그 밖의 에셋은 id 항목이다.
            Array<PlacementItem> recent(allocator_);
            expect(args_.placement->RecentItems(PlacementContext(), recent) && !recent.IsEmpty() &&
                       (recent[0].assetId == asset.id || recent[0].asset == assetPath),
                   "the dropped asset is the first recently placed item");
        }

        return expect(dropped && selection.Count() == 1 && !selection.Contains(cube),
                      "the dropped asset makes a selected actor");
    };

    if (drop(DropCheckAssetPath, *entry.Value(), DropCheckPreviewCaptureFileName)) {
        checkPlace(selection.Elements()[0]);
        if (context.capture.IsBound()) {
            expect(context.capture.Execute(DropCheckCaptureFileName),
                   "the dropped asset is captured");
        }

        expect(session_.Commands().Undo(header).IsSuccess(), "undo removes the dropped asset");
    }

#if ROCKS_WITH_EDITOR_DATA
    const auto soundPath = ParseLogicalPath(allocator_, DropCheckSoundPath);
    const auto sound = soundPath ? args_.assets->Service().Index().FindByPath(soundPath.Value())
                                 : Result<const AssetIndexEntry*>::Failure(soundPath.Error());
    // 이 검사는 self-test 프로젝트에서만 돌고, 소리는 NewAsset.SoundGraph 검사가 앞서 만든다.
    if (expect(static_cast<bool>(sound), "the self-test sound to drop exists") &&
        drop(DropCheckSoundPath, *sound.Value())) {
        checkPlace(selection.Elements()[0]);
        // 감쇠 선은 소리의 로드가 끝나야 생긴다.
        ShapeLineList lines(allocator_);
        const PickCheckDeadline deadline;
        bool drawing = true;
        while (drawing && lines.Lines().IsEmpty()) {
            (void)world->With<SceneComponent>(rootOf(selection.Elements()[0]),
                                              [&lines](SceneComponent& value) noexcept {
                                                  value.AppendEditorSelectionLines(lines);
                                                  return true;
                                              });
            drawing = !deadline.Passed() && context.drawFrames.Execute();
        }

        expect(!lines.Lines().IsEmpty(), "the dropped sound shows the range of its attenuation");
        expect(!outline_.Marked().IsEmpty(), "the dropped sound is marked as selected");
        // 선이 생긴 뒤에 그린 장면이 있어야 캡처에 선이 있다. 프레임은 채운 자리에서 바로 세므로
        // 지금부터 센 프레임 하나면 된다. Realtime이 꺼져 있으면 늦게 온 선은 스스로 다시 그리기를
        // 부르지 않으므로 요청한다(Docs/Design/AudioSystem 3.63.13절).
        const uint64 drawnBefore = viewport_->DrawnSceneFrames();
        while (drawing && viewport_->DrawnSceneFrames() == drawnBefore) {
            viewport_->RequestRedraw();
            drawing = !deadline.Passed() && context.drawFrames.Execute();
        }

        expect(drawing, "the range of the dropped sound is drawn");
        if (context.capture.IsBound()) {
            expect(context.capture.Execute(DropCheckSoundCaptureFileName),
                   "the dropped sound is captured");
        }
    }
#endif

    expect(undoAll(), "undo removes the dropped assets and the cube");
    return passed;
}

} // namespace rocks::editor
