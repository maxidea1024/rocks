#include "ClothMotionSelfCheck.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../EditorMeshLog.h"
#include "../MeshDetailsLayout.h"
#include "../MeshEditorWindow.h"
#include "../Preview/MeshPreview.h"
#include "ClothEditing.h"
#include "ClothingState.h"
#include "ClothingTab.h"
#include "Paint/ClothPaintMesh.h"

#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorFramework/Shell/PanelSelfCheckContext.h>
#include <EditorMesh/MeshEditorIds.h>
#include <EditorViewport/EditorPreviewScene.h>
#include <EditorViewport/EditorPreviewViewport.h>
#include <EditorViewport/EditorViewportView.h>

#include <Base/NumericLimits.h>
#include <Cloth/ClothSimResult.h>
#include <Core/Containers/Array.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Optional.h>
#include <Mesh/SkeletalMesh/Clothing/ClothWeightTarget.h>
#include <Object/ObjectRegistry.h>
#include <Platform/Clock.h>
#include <ToolElements/Docking/DockManager.h>
#include <World/World.h>
#include <WorldIntegration/Components/ClothSimulationUpdate.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.generated.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.h>

namespace rocks::editor {

namespace cloth_motion_self_check_file {

namespace {

constexpr StringView ClothMovesCaptureName = "SkeletalMeshClothMoves.ppm";
constexpr StringView MotionClothName = "SelfCheckMotion";
constexpr StringView MotionMaskTitle = "Paint Max Distance";
// 모든 정점이 움직일 수 있는 거리와, 움직인 것으로 보는 거리다(cm). 묶인 정점이 없으므로 천 전체가
// 중력으로 내려온다.
constexpr float MotionMaxDistance = 30.0f;
constexpr float MotionFallen = 10.0f;
// 쿠킹이 끝나지 않는 고장을 끝내는 상한이다.
constexpr double MotionWaitSeconds = 300.0;

bool Expect(bool condition, StringView what, bool& passed) noexcept {
    if (!condition) {
        Log::Error(LogEditorMesh, "Cloth motion self check failed: {Check}", what);
        passed = false;
    }

    return condition;
}

float HighestOf(Span<const Vec3> positions) noexcept {
    float highest = -NumericLimits<float>::Max();
    for (const Vec3& position : positions) {
        highest = position.z > highest ? position.z : highest;
    }

    return highest;
}

// 미리보기 메시의 천이 그리는 가장 높은 정점의 높이다(cm). 천이 없거나 아직 진행하지 않았으면 빈
// 값이다.
Optional<float> DrawnClothTop(const MeshPreview& preview, Allocator& allocator) noexcept {
    ClothSimulationUpdate update(allocator);
    const Result<void> read = preview.Scene()->GetWorld().With<SkeletalMeshComponent>(
        preview.Component(), [&update](SkeletalMeshComponent& value) noexcept {
            return value.GetUpdateClothSimulationData(update);
        });
    if (!read || update.results.IsEmpty() || update.results[0].positions.IsEmpty()) {
        return Optional<float>();
    }

    return Optional<float>(HighestOf(update.results[0].positions.View()));
}

// isReached가 참일 때까지 셸 프레임을 돌린다.
bool DrawUntil(const PanelSelfCheckContext& context, const auto& isReached) noexcept {
    const uint64 start = platform::MonotonicTicks();
    const double frequency = static_cast<double>(platform::MonotonicTickFrequency());
    while (!isReached()) {
        const double elapsed = static_cast<double>(platform::MonotonicTicks() - start) / frequency;
        if (elapsed > MotionWaitSeconds || !context.drawFrames.Execute()) {
            return false;
        }
    }

    return true;
}

// 섹션으로 천을 만들어 묶고 모든 정점의 Max Distance를 칠한다. 기준 자세의 가장 높은 정점을 준다.
Optional<float> MakeMovingCloth(MeshEditorWindow& window, Allocator& allocator,
                                uint32 section) noexcept {
    ClothEditing& editing = window.Clothing()->State()->Editing();
    const Optional<uint32> cloth =
        editing.CreateCloth({.lod = 0, .section = section, .name = MotionClothName});
    if (!cloth) {
        return Optional<float>();
    }

    window.DetailsLayout()->SetSectionCloth(0, section, *cloth, 0);
    const Optional<uint32> mask = editing.AddMask(*cloth, 0);
    ClothPaintMesh paint(allocator);
    if (!mask || !editing.SetMaskTarget(*cloth, 0, *mask, ClothWeightTarget::MaxDistance) ||
        !editing.SetMaskEnabled(*cloth, 0, *mask, true) ||
        !editing.ReadPaintMesh(*cloth, 0, *mask, paint)) {
        return Optional<float>();
    }

    Array<float> values(allocator);
    for (uint32 vertex = 0; vertex < paint.VertexCount(); ++vertex) {
        if (!values.TryPushBack(MotionMaxDistance)) {
            return Optional<float>();
        }
    }

    return editing.SetMaskValues(*cloth, 0, *mask, MotionMaskTitle, values.View())
               ? Optional<float>(HighestOf(paint.Surface().positions))
               : Optional<float>();
}

} // namespace

} // namespace cloth_motion_self_check_file

using namespace cloth_motion_self_check_file;

bool CheckClothMotion(MeshEditorWindow& window, TransactionHistory& history,
                      const PanelSelfCheckContext& context) noexcept {
    if (!context.drawFrames.IsBound() || !context.capture.IsBound()) {
        return true;
    }

    bool passed = true;
    const MeshPreview* const preview = window.Preview();
    const SharedPtr<ui::DockManager> docks = window.Docks();
    MeshDetailsLayout* const layout = window.DetailsLayout();
    if (!Expect(preview != nullptr && preview->Scene() != nullptr && docks && layout != nullptr &&
                    window.Clothing() != nullptr && layout->SectionCount(0) > 0 &&
                    docks->InvokeTab(SkeletalMeshEditorClothingTab).IsOk() &&
                    context.drawFrames.Execute() && window.Clothing()->State() != nullptr,
                "the window has a preview and its clothing tab", passed)) {
        return false;
    }

    Allocator& allocator = history.Registry().ObjectAllocator();
    EditorViewportView& view = preview->Viewport()->View();
    const bool realtime = view.IsRealtime();
    view.SetRealtime(true);
    const usize records = history.UndoCount();
    const Optional<float> rest = MakeMovingCloth(window, allocator, layout->SectionCount(0) - 1);
    if (Expect(rest.HasValue(), "a section becomes a cloth that can move", passed)) {
        const float fallen = rest.Value() - MotionFallen;
        Expect(DrawUntil(context,
                         [&]() noexcept {
                             const Optional<float> top = DrawnClothTop(*preview, allocator);
                             return top.HasValue() && top.Value() < fallen;
                         }),
               "the unsaved cloth falls in the preview", passed);
        Expect(context.capture.Execute(ClothMovesCaptureName),
               "the capture of the moving cloth is written", passed);
    }

    bool undone = true;
    while (undone && history.UndoCount() > records) {
        undone = history.Undo().IsOk();
    }

    Expect(undone &&
               DrawUntil(context,
                         [&]() noexcept { return !DrawnClothTop(*preview, allocator).HasValue(); }),
           "the mesh without the cloth is shown again", passed);
    view.SetRealtime(realtime);
    Expect(docks->CloseInGroup(SkeletalMeshEditorClothingTab).IsOk() &&
               context.drawFrames.Execute(),
           "the clothing tab closes", passed);
    return passed;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
