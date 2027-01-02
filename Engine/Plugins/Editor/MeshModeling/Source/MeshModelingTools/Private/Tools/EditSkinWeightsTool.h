#pragma once

#include "SkinWeightColors.h"
#include "SkinWeightPainter.h"

#include <Core/Containers/Array.h>
#include <Core/Math/Color.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>
#include <Core/Optional.h>
#include <Input/InputTypes.h>
#include <MeshModelingTools/MeshTool.h>
#include <MeshOperations/MeshBrushHit.h>
#include <MeshOperations/MeshBrushSurface.h>

namespace rocks::editor {

// 기본 스킨 가중치를 붓으로 칠하는 도구다(Docs/Design/MeshModeling 6장 — UE
// USkinWeightsPaintTool). 지금 화면에 보이는 자세 위에서 칠한다. 한 획이 되돌리기 하나다. 설정은
// EditSkinWeightsToolSettings다.
class EditSkinWeightsTool final : public MeshTool {
public:
    explicit EditSkinWeightsTool(Allocator& allocator) noexcept;

    // 본이 없으면 NotReady다.
    Result<void> Start(MeshToolContext& context) noexcept override;
    Result<void> Finish(MeshToolEnd end) noexcept override;
    // 가중치가 바뀌었을 때만 참이다.
    bool CanAccept() const noexcept override;
    Result<void> DrawElements(const render::ViewDesc& view,
                              SceneViewElements& out) noexcept override;
    bool NeedsTick() const noexcept override;
    void Tick(double seconds) noexcept override;
    void OnSettingsChanged() noexcept override;
    void OnCurrentBoneChanged() noexcept override;

    bool OnKey(const EditorViewportKey& key) noexcept override;
    bool OnPress(const EditorViewportPointer& pointer) noexcept override;
    void OnDrag(const EditorViewportPointer& pointer) noexcept override;
    void OnRelease(const EditorViewportPointer& pointer) noexcept override;
    void OnPressLost() noexcept override;
    void OnHover(const Optional<EditorViewportPointer>& pointer) noexcept override;
    void OnViewFocusLost() noexcept override;

    // 되돌리기가 vertices의 가중치를 바꾼다(EditSkinWeightsChange).
    void SetWeights(Span<const uint32> vertices, Span<const EditedBoneWeights> weights) noexcept;

private:
    enum class Press : uint8 {
        None,
        // 먹었지만 하는 일이 없다(기록부가 바쁘거나 본이 없다).
        Idle,
        Stroke,
        Adjust
    };
    enum class NoticeKind : uint8 {
        None,
        Start,
        NoBone,
        NotRecorded
    };
    // B 끌기가 고치는 값과 세기 시작한 자리다.
    struct Adjustment {
        bool isRadius = true;
        EditSkinWeightsMode mode = EditSkinWeightsMode::Add;
        Vec2d pressed{};
        Vec2d origin{};
        float start = 0.0f;
        double radiusPerPixel = 0.0;
    };

    EditSkinWeightsToolSettings* Settings() const noexcept;
    // Shift에 맞춰 지금 통하는 방식을 정한다.
    void FollowShift(bool held) noexcept;
    void UpdateNotice() noexcept;
    void ShowNotice(NoticeKind kind) noexcept;

    // 화면에 그린 자리를 붓의 면이 따라잡는다. 아직 그리지 않았으면 거짓이다.
    bool FollowSurface() noexcept;
    Optional<MeshBrushHit> Trace(const EditorViewportPointer& pointer) noexcept;
    void MoveBrush(const EditorViewportPointer& pointer) noexcept;

    Press BeginStroke(const EditorViewportPointer& pointer) noexcept;
    void StampAt(const EditorViewportPointer& pointer) noexcept;
    void FinishStroke() noexcept;
    Result<void> RecordStroke() noexcept;
    void EndPress() noexcept;
    uint32 RemainderBoneOf(uint32 bone) const noexcept;

    Press BeginAdjust(const EditorViewportPointer& pointer) noexcept;
    void Adjust(const EditorViewportPointer& pointer) noexcept;
    void RestartAdjust(bool isRadius, const Vec2d& origin) noexcept;
    void ShowAdjusted() noexcept;

    void EndKeyGesture() noexcept;
    void EditBrush(EditSkinWeightsMode mode, StringView member, float value,
                   StringView title) noexcept;
    void ChangeByKey(const EditorViewportKey& key, bool increases) noexcept;

    void ShowMesh() noexcept;
    void ShowAllColors() noexcept;
    void ShowChanged(Span<const uint32> vertices) noexcept;

    MeshToolContext* context_ = nullptr;
    SkinWeightPainter painter_;
    SkinWeightColors colors_;
    MeshBrushSurface surface_;
    bool hasSurface_ = false;
    uint64 surfaceRevision_ = 0;
    Array<Vec3d> shownPositions_;
    Array<uint32> movedVertices_;

    Press press_ = Press::None;
    bool isShiftHeld_ = false;
    bool isAdjustHeld_ = false;
    Optional<input::Key> gestureKey_{};
    Adjustment adjustment_{};
    // 다음 Tick에 찍을 자리다.
    Optional<EditorViewportPointer> pending_{};
    Optional<Vec3d> lastStamp_{};
    Optional<MeshBrushHit> brush_{};
    NoticeKind notice_ = NoticeKind::None;

    Array<uint32> changed_;
    Array<LinearColor> changedColors_;
};

} // namespace rocks::editor
