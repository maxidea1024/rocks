#pragma once

#include "SkinWeightColors.h"
#include "SkinWeightPainter.h"
#include "SkinWeightSelector.h"

#include <Core/Containers/Array.h>
#include <Core/Math/Color.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>
#include <Core/Optional.h>
#include <Input/InputTypes.h>
#include <MeshModelingTools/MeshTool.h>
#include <MeshModelingTools/Tools/EditSkinWeightsActions.h>
#include <MeshModelingTools/Tools/EditSkinWeightsEditingMode.h>
#include <MeshOperations/MeshBrushHit.h>
#include <MeshOperations/MeshBrushSurface.h>
#include <MeshOperations/MeshElementSelection.h>

namespace rocks::editor {

// 기본 스킨 가중치를 붓으로 칠하거나 고른 정점에서 고치는 도구다(Docs/Design/MeshModeling 6장, 7장
// — UE USkinWeightsPaintTool). 지금 화면에 보이는 자세 위에서 칠하고 고른다. 한 획, 명령 하나가
// 되돌리기 하나다. 설정은 EditSkinWeightsToolSettings다.
class EditSkinWeightsTool final : public MeshTool, public EditSkinWeightsActions {
public:
    explicit EditSkinWeightsTool(Allocator& allocator) noexcept;
    ~EditSkinWeightsTool() noexcept override;
    EditSkinWeightsTool(const EditSkinWeightsTool&) = delete;
    EditSkinWeightsTool& operator=(const EditSkinWeightsTool&) = delete;

    // 본이 없으면 NotReady다.
    Result<void> Start(MeshToolContext& context) noexcept override;
    Result<void> Finish(MeshToolEnd end) noexcept override;
    // 가중치가 바뀌었을 때만 참이다.
    bool CanAccept() const noexcept override;
    Result<void> DrawElements(const render::ViewDesc& view,
                              SceneViewElements& out) noexcept override;
    // Bones에서는 창이 본을 고르고 돌린다.
    bool BlocksPicking() const noexcept override;
    Optional<Box<double>> FocusBounds() const noexcept override;
    bool NeedsTick() const noexcept override;
    void Tick(double seconds) noexcept override;
    void OnSettingsChanged() noexcept override;
    void OnCurrentBoneChanged() noexcept override;
    void OnGestureLost() noexcept override;

    bool OnKey(const EditorViewportKey& key) noexcept override;
    bool OnPress(const EditorViewportPointer& pointer) noexcept override;
    void OnDrag(const EditorViewportPointer& pointer) noexcept override;
    void OnRelease(const EditorViewportPointer& pointer) noexcept override;
    void OnPressLost() noexcept override;
    void OnHover(const Optional<EditorViewportPointer>& pointer) noexcept override;
    void OnViewFocusLost() noexcept override;

    // 되돌리기가 vertices의 가중치를 바꾼다(EditSkinWeightsChange).
    void SetWeights(Span<const uint32> vertices, Span<const EditedBoneWeights> weights) noexcept;
    // 되돌리기가 고른 것을 바꾼다(SkinWeightSelectionChange). 오류: 할당 실패.
    Result<void> SetSelection(const MeshElementSelection& selection) noexcept;

    const MeshElementSelection& Selection() const noexcept {
        return selector_.Selection();
    }

    // --- 패널(EditSkinWeightsActions)
    uint64 Revision() const noexcept override;
    bool HasSelection() const noexcept override;
    void Run(EditSkinWeightsCommand command) noexcept override;
    void SetElement(EditSkinWeightsElement element, bool converts) noexcept override;
    void SelectAffected(MeshSelectionAction action) noexcept override;
    bool BeginSlide(EditSkinWeightsSlide slide, uint32 bone) noexcept override;
    void Slide(float value) noexcept override;
    void EndSlide() noexcept override;
    Result<void>
    ReadBoneAverages(Array<EditSkinWeightsBoneAverage>& averages) const noexcept override;
    Result<void> ReadBoneName(uint32 bone, String& name) const noexcept override;
    void SetBoneWeight(uint32 bone, float weight) noexcept override;
    void PruneBone(uint32 bone) noexcept override;
    Optional<uint32> CurrentBone() const noexcept override;
    void SelectBone(uint32 bone) noexcept override;

private:
    enum class Press : uint8 {
        None,
        // 먹었지만 하는 일이 없다(기록부가 바쁘거나 본이 없다).
        Idle,
        Stroke,
        // 누르거나 네모를 끌어 고른다.
        Select,
        Adjust
    };
    enum class NoticeKind : uint8 {
        None,
        Start,
        NoBone,
        NoBoneToEdit,
        NotRecorded,
        Mesh,
        Bones,
        // 명령의 결과다. 다음 누름이나 명령이 지운다.
        Result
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
    // 패널의 숫자를 끄는 중이다.
    struct Sliding {
        EditSkinWeightsSlide kind = EditSkinWeightsSlide::Add;
        uint32 bone = 0;
        // Scale이 시작할 때의 평균이다.
        float start = 0.0f;
        // 다음 Tick에 적용할 값이다.
        Optional<float> pending{};
    };

    EditSkinWeightsToolSettings* Settings() const noexcept;
    // Shift에 맞춰 지금 통하는 방식을 정한다.
    void FollowShift(bool held) noexcept;
    void UpdateNotice() noexcept;
    void ShowNotice(NoticeKind kind) noexcept;
    void ShowResult(const Text& text) noexcept;
    EditSkinWeightsEditingMode EditingMode() const noexcept;
    // 방식이 바뀌었으면 앞 방식에서 누르고 있던 것을 놓는다.
    void FollowEditingMode() noexcept;

    // 화면에 그린 자리를 붓의 면이 따라잡는다. 아직 그리지 않았으면 거짓이다.
    bool FollowSurface() noexcept;
    Optional<MeshBrushHit> Trace(const EditorViewportPointer& pointer) noexcept;
    void MoveBrush(const EditorViewportPointer& pointer) noexcept;

    Press BeginStroke(const EditorViewportPointer& pointer) noexcept;
    void StampAt(const EditorViewportPointer& pointer) noexcept;
    void FinishStroke(StringView title) noexcept;
    Result<void> RecordStroke(StringView title) noexcept;
    void EndPress(bool isLost) noexcept;
    uint32 RemainderBoneOf(uint32 bone) const noexcept;

    Press BeginAdjust(const EditorViewportPointer& pointer) noexcept;
    void Adjust(const EditorViewportPointer& pointer) noexcept;
    void RestartAdjust(bool isRadius, const Vec2d& origin) noexcept;
    void ShowAdjusted() noexcept;

    void EndKeyGesture() noexcept;
    void EditBrush(EditSkinWeightsMode mode, StringView member, float value,
                   StringView title) noexcept;
    void ChangeByKey(const EditorViewportKey& key, bool increases) noexcept;

    // 화면에 그린 자리와 카메라로 use(const SkinWeightView&)를 부른다. 아직 그리지 않았으면
    // 거짓이다.
    template <class Use>
    bool UseView(Use&& use) noexcept;
    Press BeginSelect(const EditorViewportPointer& pointer) noexcept;
    void DragSelect(const EditorViewportPointer& pointer) noexcept;
    void EndSelect(bool isLost) noexcept;
    void HoverElement(const EditorViewportPointer& pointer) noexcept;
    Result<void> DrawBrush(SceneViewElements& out) noexcept;

    // 명령 하나의 제스처를 연다. 누름이나 다른 제스처가 열려 있으면 거짓이다.
    bool BeginCommand(StringView title) noexcept;
    // 지금 고른 것을 beforeSelection_에 둔다.
    bool KeepSelection() noexcept;
    // beforeSelection_에서 바뀐 것을 기록한다.
    void RecordSelection(StringView title) noexcept;
    // change(MeshElementSelection&)가 고친 것을 되돌리기 하나로 남긴다.
    template <class Change>
    void ChangeSelection(StringView title, Change&& change) noexcept;
    void RunSelection(EditSkinWeightsCommand command) noexcept;
    void SelectByInfluenceCount() noexcept;
    Result<void> CollectAffected(Array<uint32>& vertices) noexcept;

    // 고른 정점마다 make(vertex, before)의 값으로 바꾸고 되돌리기 하나로 남긴다.
    template <class Make>
    void ChangeWeights(StringView title, Make&& make) noexcept;
    // 제스처 안에서 vertices를 made_의 값으로 바꾼다.
    Result<void> ApplyMade(Span<const uint32> vertices) noexcept;
    void RunWeights(EditSkinWeightsCommand command) noexcept;
    void EditCurrentBone(bool adds) noexcept;
    void RelaxSelected() noexcept;
    void HammerSelected() noexcept;
    void MirrorSelected() noexcept;
    void CopyAverage() noexcept;
    void Paste() noexcept;
    void ApplySlide(float value) noexcept;

    void ShowMesh() noexcept;
    void ShowAllColors() noexcept;
    void ShowChanged(Span<const uint32> vertices) noexcept;

    MeshToolContext* context_ = nullptr;
    SkinWeightPainter painter_;
    SkinWeightColors colors_;
    SkinWeightSelector selector_;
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

    // 입력이 지금 따르는 방식이다.
    EditSkinWeightsEditingMode editingMode_ = EditSkinWeightsEditingMode::Brush;
    uint64 revision_ = 1;
    EditorViewportPointer pressed_{};
    // 다음 Tick에 올린 요소를 찾을 자리다.
    Optional<EditorViewportPointer> pendingHover_{};
    MeshElementSelection beforeSelection_;
    Optional<Sliding> sliding_{};

    Array<uint32> changed_;
    Array<LinearColor> changedColors_;
    Array<EditedBoneWeights> made_;
};

} // namespace rocks::editor
