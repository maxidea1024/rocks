#include "../LevelEditorLog.h"
#include "../Placement/PlacementMenus.h"
#include "LevelViewportFocus.h"
#include "LevelViewportGizmo.h"
#include "LevelViewportPanel.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <EditorBackend/Selection/SelectionSet.h>
#include <EditorBackend/WorldEditing/EditorLevelSession.h>
#include <EditorBackend/WorldEditing/WorldDocument.h>
#include <EditorFramework/Menus/LevelEditorMenuContext.h>
#include <EditorFramework/Shell/PanelSelfCheckContext.h>
#include <EditorViewport/EditorViewportGizmoGuideView.h>
#include <EditorViewport/EditorViewportProjection.h>
#include <WorldIntegration/Actors/StaticMeshActor.generated.h>

// gizmo 끌기 가이드 self-check다(Docs/Design/RocksStrata 42.8절 8): 큐브를 놓고 이동 축·회전
// 고리·크기 축·arcball을 끄는 도중의 가이드와 값 글을 보고 화면을 캡처한다.
namespace rocks::editor {

namespace {

constexpr StringView GizmoCheckCubePath = "/Engine/BasicShapes/Cube";
// 잡을 자리(gizmo 단위)다: 이동 축 화살표 몸통, 고리 반지름, 크기 머리 가운데.
constexpr double GizmoCheckTranslateUnits = 79.0;
constexpr double GizmoCheckRingUnits = 70.0;
constexpr double GizmoCheckScaleUnits = 86.0;
// 고리는 카메라 쪽에서 이만큼 돌린 자리를 잡는다(다른 고리와 만나는 축 위 점을 피한다).
constexpr double GizmoCheckRingTurnDegrees = 30.0;

// 손잡이를 찾는 동심원이다(논리 픽셀 간격과 수, 원마다 자리 수) — 카메라에 따라 옆으로 선 고리가
// 원점을 지나 arcball 가운데를 가릴 수 있다.
constexpr double GizmoCheckSearchStep = 12.0;
constexpr uint32 GizmoCheckSearchRings = 6;
constexpr uint32 GizmoCheckSearchSides = 16;

// 끌기 하나다.
struct GizmoCheckDrag {
    EditorViewportGizmoMode mode = EditorViewportGizmoMode::Translate;
    EditorViewportGizmoPart part = EditorViewportGizmoPart::None;
    // 원점에서 잡을 방향과 거리(gizmo 단위)다.
    Vec3d direction{};
    double units = 0.0;
    // 끄는 거리(논리 픽셀)다.
    Vec2d moved{};
    bool hasText = true;
    // Alt를 누르고 끄는지다(61장 — 복제 끌기).
    bool duplicates = false;
    StringView capture{};
};

} // namespace

bool LevelViewportPanel::CheckGizmoGuides(const PanelSelfCheckContext& context) noexcept {
    bool passed = true;
    const auto expect = [&passed](bool condition, StringView what) noexcept {
        if (!condition) {
            Log::Error(LogLevelEditor, "Shell self-test check failed: {What}", what);
            passed = false;
        }

        return condition;
    };

    WorldDocument* document = session_.Document();
    const EditorViewportCamera& camera = viewport_->Navigation().Camera();
    const auto projection = EditorViewportProjection::Make(camera, viewport_->PixelSize());
    if (!expect(document != nullptr && projection.HasValue(),
                "the level viewport has a level document and a size for the gizmo")) {
        return false;
    }

    const usize undoBefore = document->History().UndoCount();
    const EditorViewportGizmoMode modeBefore = gizmo_->Mode();
    const LevelEditorMenuContext menuContext{
        .levels = &session_, .types = session_.Types(), .assets = args_.assets};
    const Vec3d origin = LevelViewportPlacementLocation(camera);
    const bool placed =
        PlacementMenus::PlaceAsset(allocator_, menuContext, GeneratedType<StaticMeshActor>::Id(),
                                   GizmoCheckCubePath, origin)
            .IsSuccess();
    if (!expect(placed, "a cube is placed for the gizmo")) {
        return false;
    }

    // 캡처에 큐브와 외곽선이 함께 나오도록 메시가 그려진 뒤에 시작한다(큐브는 화면 가운데다).
    const SelectionSet& selection = document->Selection();
    const IntVec2 size = viewport_->PixelSize();
    if (!expect(selection.Count() == 1 &&
                    ClickUntilPicked(context, {size.x / 2, size.y / 2}, selection.Elements()[0]),
                "the gizmo cube is drawn")) {
        return false;
    }

    const ObjectHandle cube = selection.Elements()[0];
    const double dpi = static_cast<double>(viewport_->DpiScale());
    const double unitWorld =
        projection->WorldPerPixel(origin) * EditorViewportGizmoSizeCoefficient * dpi;
    const Vec3d toEye = projection->ViewLocation() - origin;
    const Vec3d front = Vec3d(toEye.x, toEye.y, 0.0).NormalizedOr(Vec3d::UnitX());
    const Vec3d ring =
        Quatd::FromUnitAxisAngle(Vec3d::UnitZ(), math::DegreesToRadians(GizmoCheckRingTurnDegrees))
            .RotateVector(front);
    const GizmoCheckDrag drags[] = {
        {.mode = EditorViewportGizmoMode::Translate,
         .part = EditorViewportGizmoPart::TranslateZ,
         .direction = Vec3d::UnitZ(),
         .units = GizmoCheckTranslateUnits,
         .moved = Vec2d(0.0, -60.0),
         .capture = "LevelViewportGuideMove.ppm"},
        {.mode = EditorViewportGizmoMode::Translate,
         .part = EditorViewportGizmoPart::TranslateZ,
         .direction = Vec3d::UnitZ(),
         .units = GizmoCheckTranslateUnits,
         .moved = Vec2d(0.0, -90.0),
         .duplicates = true,
         .capture = "LevelViewportAltDrag.ppm"},
        {.mode = EditorViewportGizmoMode::Rotate,
         .part = EditorViewportGizmoPart::RotateZ,
         .direction = ring,
         .units = GizmoCheckRingUnits,
         .moved = Vec2d(70.0, -10.0),
         .capture = "LevelViewportGuideRotate.ppm"},
        {.mode = EditorViewportGizmoMode::Rotate,
         .part = EditorViewportGizmoPart::RotateArcball,
         .direction = Vec3d(),
         .units = 0.0,
         .moved = Vec2d(20.0, 10.0),
         .hasText = false,
         .capture = "LevelViewportGuideArcball.ppm"},
        {.mode = EditorViewportGizmoMode::Scale,
         .part = EditorViewportGizmoPart::ScaleZ,
         .direction = Vec3d::UnitZ(),
         .units = GizmoCheckScaleUnits,
         .moved = Vec2d(0.0, -50.0),
         .capture = "LevelViewportGuideScale.ppm"},
        {.mode = EditorViewportGizmoMode::Scale,
         .part = EditorViewportGizmoPart::ScaleUniform,
         .direction = Vec3d(),
         .units = 0.0,
         .moved = Vec2d(40.0, -40.0),
         .hasText = false,
         .capture = "LevelViewportGuideUniform.ppm"},
    };
    for (const GizmoCheckDrag& drag : drags) {
        gizmo_->SetMode(drag.mode);
        const Optional<Vec2d> grabbed =
            projection->WorldToPixel(origin + drag.direction * (drag.units * unitWorld));
        if (!expect(grabbed.HasValue(), "the gizmo handle is in the viewport")) {
            continue;
        }

        EditorViewportPointer pointer;
        pointer.dpiScale = viewport_->DpiScale();
        for (uint32 index = 0; index <= GizmoCheckSearchRings * GizmoCheckSearchSides; ++index) {
            const uint32 circle = (index + GizmoCheckSearchSides - 1) / GizmoCheckSearchSides;
            const double turned = math::TwoPi<double> * index / GizmoCheckSearchSides;
            pointer.pixel = *grabbed + Vec2d(math::Cos(turned), math::Sin(turned)) *
                                           (circle * GizmoCheckSearchStep * dpi);
            gizmo_->OnHover(Optional<EditorViewportPointer>(pointer));
            if (gizmo_->Hovered() == drag.part) {
                break;
            }
        }

        pointer.modifiers.alt = drag.duplicates;

        if (!expect(gizmo_->Hovered() == drag.part && gizmo_->OnPress(pointer),
                    "the gizmo handle is grabbed")) {
            continue;
        }

        const usize undoStart = document->History().UndoCount();
        pointer.pixel += drag.moved * dpi;
        gizmo_->OnDrag(pointer);
        expect(context.drawFrames.Execute(), "the shell draws while the gizmo is dragged");
        // 복제 끌기는 원래 큐브를 두고 고른 사본을 끈다.
        if (drag.duplicates) {
            expect(selection.Count() == 1 && selection.Elements()[0] != cube,
                   "an Alt drag moves a selected copy");
        }

        expect(guide_->Guide().HasValue(), "a gizmo drag shows its guide");
        expect(guide_->LabelText().IsEmpty() != drag.hasText,
               "a single axis or ring drag shows its value");
        if (context.capture.IsBound()) {
            expect(context.capture.Execute(drag.capture), "the gizmo guide is captured");
        }

        gizmo_->OnRelease(pointer);
        gizmo_->OnHover(Optional<EditorViewportPointer>());
        expect(!guide_->Guide().HasValue(), "releasing the gizmo hides its guide");
        if (!expect(document->History().UndoCount() == undoStart + 1,
                    "a gizmo drag records one transaction")) {
            continue;
        }

        // 다음 끌기는 큐브의 처음 자리·회전에서 시작한다.
        CommandHeader header;
        header.document = document->Id();
        expect(session_.Commands().Undo(header).IsSuccess(), "undo reverts the gizmo drag");
    }

    // 뒤 장면 검사는 빈 레벨을 본다.
    gizmo_->SetMode(modeBefore);
    CommandHeader header;
    header.document = document->Id();
    while (document->History().UndoCount() > undoBefore) {
        if (!session_.Commands().Undo(header).IsSuccess()) {
            break;
        }
    }

    expect(document->History().UndoCount() == undoBefore, "undo removes the gizmo cube");
    return passed;
}

} // namespace rocks::editor
