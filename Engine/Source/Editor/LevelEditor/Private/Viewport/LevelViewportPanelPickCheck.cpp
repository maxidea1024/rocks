#include "../LevelEditorLog.h"
#include "../Placement/PlacementMenus.h"
#include "LevelViewportFocus.h"
#include "LevelViewportInteraction.h"
#include "LevelViewportPanel.h"

#include <Core/Diagnostics/Log.h>
#include <EditorBackend/Selection/SelectionSet.h>
#include <EditorBackend/WorldEditing/EditorLevelSession.h>
#include <EditorBackend/WorldEditing/WorldDocument.h>
#include <EditorFramework/Menus/LevelEditorMenuContext.h>
#include <EditorFramework/Shell/PanelSelfCheckContext.h>
#include <EditorViewport/EditorViewportProjection.h>
#include <Platform/Clock.h>
#include <World/Lights/PointLight.generated.h>
#include <World/Primitives/TriggerBox.generated.h>
#include <WorldIntegration/Actors/StaticMeshActor.generated.h>

// 레벨 viewport 클릭·사각형 선택 self-check다(Docs/Design/RocksStrata 42.9절 6): 실제 렌더러에
// 큐브를 놓고 빈 곳 클릭·가운데 클릭·전체 사각형의 결과를 선택과 외곽선 표시로 본다. 트리거
// 상자(선으로만 그리는 편집 요소)도 모서리 선 클릭으로, 그려지는 모양이 없는 Point Light는 아이콘
// 클릭으로 고르는지 본다(45.6절).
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
constexpr double PickCheckLimitSeconds = 120.0;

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
    const WorldDocument* document = session_.Document();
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

    // 넣은 요청의 결과가 모두 적용될 때까지 셸 프레임을 돌린다.
    const auto drawUntilApplied = [this, &context](uint64 target,
                                                   const PickCheckDeadline& deadline) noexcept {
        while (picking_.AppliedResults() < target) {
            if (deadline.Passed() || !context.drawFrames.Execute()) {
                return false;
            }
        }

        return true;
    };
    const auto click = [this, &drawUntilApplied](IntVec2 pixel,
                                                 const PickCheckDeadline& deadline) noexcept {
        const uint64 target = picking_.AppliedResults() + 1;
        EditorViewportClick request;
        request.pointer.pixel = Vec2d(static_cast<double>(pixel.x), static_cast<double>(pixel.y));
        interaction_->OnClick(request);
        return drawUntilApplied(target, deadline);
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

    const PickCheckDeadline deadline;
    expect(click(empty, deadline) && selection.Count() == 0 && outline_.Marked().IsEmpty(),
           "clicking an empty spot clears the selection and its outline");

    // 메시가 아직 올라오지 않았으면 결과가 빈 곳이다 — 그려질 때까지 다시 누른다.
    expect(ClickUntilPicked(context, center, cube), "clicking the cube in the viewport selects it");
    expect(outline_.Marked().Size() == 1, "the selected cube is marked for the outline");
    if (context.capture.IsBound()) {
        expect(context.capture.Execute(PickCheckCaptureFileName),
               "the picked level viewport is captured");
    }

    expect(click(empty, deadline) && selection.Count() == 0,
           "clicking an empty spot clears the picked cube");
    const uint64 target = picking_.AppliedResults() + 1;
    EditorViewportMarquee marquee;
    marquee.end = IntVec2(size.x - 1, size.y - 1);
    interaction_->OnMarquee(marquee);
    expect(drawUntilApplied(target, deadline) && cubeSelected(),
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
    expect(click(empty, deadline) && selection.Count() == 0,
           "clicking an empty spot clears the trigger box selection");
    const IntVec2 wire(static_cast<int32>(edge.Value().x), static_cast<int32>(edge.Value().y));
    expect(click(wire, deadline) && selection.Count() == 1 && selection.Contains(trigger),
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
    expect(click(empty, deadline) && selection.Count() == 0,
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

} // namespace rocks::editor
