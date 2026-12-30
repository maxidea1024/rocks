#pragma once

#include "BonePoseSolver.h"
#include "SkeletonBoneRow.h"

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <SkeletonView/SkeletonItemRef.h>
#include <SkeletonView/SkeletonPose.h>
#include <SkeletonView/SkeletonPoseSource.h>
#include <ToolElements/Inputs/TransformRow.h>
#include <ToolElements/PropertyGrid/PropertyGridSource.h>
#include <UiFramework/Application/Platform.h>
#include <UiFramework/Controls/SpinCommitReason.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::ui {

class Button;
class EditableTextBox;
class Frame;
class SegmentedControl;
class TransformRowValue;

} // namespace rocks::ui

namespace rocks::editor {

class SkeletonBonePose;
class SkeletonState;

// 고른 본의 Details 행이다(Docs/Design/MeshEditor 17.13절 3·4 — UE FBoneProxyDetailsCustomization).
// 값은 미리보기의 자세에서 읽고, 고친 것은 창의 자세(SkeletonBonePose)에 쓴다. 여럿이면 같은 값은
// 그 값, 다른 값은 빈 칸이다. 칸의 콜백은 이 객체를 약하게 잡는다. SkeletonBoneDetailsPanel이
// 격자보다 오래 갖는다. 소유 스레드 전용이다.
//
// 사용 예:
//   auto rows = SharedPtr<SkeletonBoneRows>::TryMake(allocator, allocator, Args{...});
//   if (rows.Value()->SyncBones()) { (void)grid->Refresh(); } else { rows.Value()->ShowValues(); }
class SkeletonBoneRows final : public ui::PropertyGridSource,
                               public EnableSharedFromThis<SkeletonBoneRows> {
public:
    struct Args {
        SharedPtr<SkeletonState> state{};
        SharedPtr<SkeletonBonePose> pose{};
        SharedPtr<SkeletonPoseSource> source{};
        SharedPtr<ui::TextShaper> shaper{};
        ui::Platform platform{};
        // 칸의 값이나 행의 상태가 바뀌었다. 격자의 행 상태를 맞추는 데 쓴다.
        Delegate<void()> onValuesShown{};
        // 보일 묶음이 바뀌었다. 격자를 다시 짓는 데 쓴다.
        Delegate<void()> onStructureChanged{};
    };

    SkeletonBoneRows(Allocator& allocator, Args&& args) noexcept;
    ~SkeletonBoneRows() noexcept override;

    SkeletonBoneRows(const SkeletonBoneRows&) = delete;
    SkeletonBoneRows& operator=(const SkeletonBoneRows&) = delete;

    // 상태와 자세를 놓는다. 끄는 중이면 미리 보기를 버린다. 그 뒤 칸의 입력은 아무 일도 하지
    // 않는다.
    void Release() noexcept;

    // 고른 본이 보이던 것과 다르면 새로 담고 참이다. 그때는 격자를 다시 지어야 한다. 소켓이 함께
    // 골라졌으면 비운다. 담지 못하면 Warning을 남기고 비운다.
    bool SyncBones() noexcept;
    // 칸과 행 상태에 지금 값을 보인다. 끄는 칸은 건드리지 않는다.
    void ShowValues() noexcept;

    // 에셋을 다시 읽었다. 끄던 값을 버린다.
    void OnAssetsRead() noexcept;

    // 보이는 본과 가상 본이다(고른 차례).
    Span<const SkeletonItemRef> Bones() const noexcept;
    bool IsDragging() const noexcept {
        return drag_ == Drag::Active;
    }
    bool IsWorld(ui::TransformRow row) const noexcept {
        return world_[static_cast<usize>(row)];
    }
    bool IsShown(SkeletonBoneTransform transform) const noexcept {
        return shown_[static_cast<usize>(transform)];
    }

    static uint64 KeyOf(SkeletonBoneRow row) noexcept;

    // 지금 만든 칸이다(없으면 빈 값 — 시험).
    SharedPtr<ui::EditableTextBox> NameBox() const noexcept;
    SharedPtr<ui::SegmentedControl> ShownBox() const noexcept;
    SharedPtr<ui::TransformRowValue> ValueBox(SkeletonBoneTransform transform,
                                              ui::TransformRow row) const noexcept;
    SharedPtr<ui::Button> SpaceButton(ui::TransformRow row) const noexcept;

    // --- PropertyGridSource ---
    uint32 RootCount() const noexcept override;
    uint64 RootKey(uint32 index) const noexcept override;
    uint32 ChildCount(uint64 parent) const noexcept override;
    uint64 ChildKey(uint64 parent, uint32 index) const noexcept override;
    bool Describe(uint64 key, ui::PropertyGridItem& out) const noexcept override;
    Result<SharedPtr<ui::Element>> MakeValueElement(const ui::PropertyGridItem& item,
                                                    Allocator& allocator) noexcept override;
    Result<SharedPtr<ui::Element>> MakeNameExtension(const ui::PropertyGridItem& item,
                                                     Allocator& allocator) noexcept override;
    void OnResetToDefault(uint64 key) noexcept override;
    void OnCopy(uint64 key) noexcept override;
    void OnPaste(uint64 key) noexcept override;
    bool CanCopy(uint64 key) const noexcept override;
    bool CanPaste(uint64 key) const noexcept override;
    // 묶음은 처음부터 펼쳐 있다.
    bool InitialExpansion(const ui::PropertyGridItem& item, bool advanced,
                          bool defaultExpanded) const noexcept override;

private:
    using ElementResult = Result<SharedPtr<ui::Element>>;
    // 고른 것이 바뀔 때마다 새로 만든다. 칸은 자기가 보이던 본을 쥔다: 값을 치다가 다른 본을 누르면
    // 고른 것이 먼저 바뀌고 확정이 뒤에 온다.
    using BoneList = SharedPtr<Array<SkeletonItemRef>>;

    // 칸 끌기의 상태다. Done은 끝난 값을 이미 썼거나 버렸고 단추를 놓기를 기다리는 때다.
    enum class Drag : uint8 {
        None,
        Active,
        Done,
    };

    // 변환 하나의 행마다 보일 값이다.
    struct Values {
        // 고른 본이 모두 값을 갖는다.
        bool known = false;
        SharedRowNumbers rows[ui::TransformRowCount];
        // 첫 본의 값이다(복사하는 것).
        TransformRowNumbers first[ui::TransformRowCount];
    };

    bool IsSingle() const noexcept {
        return Bones().Size() == 1;
    }

    // --- 값 ---
    // 미리보기의 자세를 다시 읽는다. 읽지 못하면 비우고 Warning을 한 번 남긴다.
    void ReadPose() noexcept;
    Result<void> ReadValues() noexcept;
    bool CanEdit() const noexcept {
        return args_.pose && hasRealBone_ && ValuesOf(SkeletonBoneTransform::Bone).known;
    }
    const Values& ValuesOf(SkeletonBoneTransform transform) const noexcept {
        return values_[static_cast<usize>(transform)];
    }

    // --- 고치기 ---
    // bones에 edits를 적용한 자세를 out에 담는다. 기준은 실행 취소에 남은 자세다.
    Result<void> Solve(const BoneList& bones, Span<const BonePoseEdit> edits,
                       Array<PreviewBoneOffset>& out) noexcept;
    void Edit(const BoneList& bones, StringView title, Span<const BonePoseEdit> edits) noexcept;
    BonePoseEdit MakeEdit(ui::TransformRow row, uint32 component, double value) const noexcept;
    void ResetRows(Span<const ui::TransformRow> rows) noexcept;

    void BeginDrag(const BoneList& bones, ui::TransformRow row, uint32 component) noexcept;
    void DragComponent(const BoneList& bones, uint32 component, double value) noexcept;
    void CommitComponent(const BoneList& bones, ui::TransformRow row, uint32 component,
                         double value, ui::SpinCommitReason reason) noexcept;
    void EndDrag(const BoneList& bones) noexcept;
    // 끄던 값을 버린다.
    void DropDrag(Drag next) noexcept;
    // 끄는 중에 자세가 다른 쪽(실행 취소, Reset)에서 바뀌었으면 끌기를 끝낸다. 단추를 놓을 때까지
    // 남은 움직임은 버린다.
    void StopInterruptedDrag() noexcept;

    // --- 칸 --- (SkeletonBoneRowCells.cpp)
    ElementResult MakeName(Allocator& allocator) noexcept;
    ElementResult MakeShown(Allocator& allocator) noexcept;
    ElementResult MakeTransform(Allocator& allocator, SkeletonBoneTransform transform,
                                ui::TransformRow row) noexcept;
    ElementResult MakeSpaceButton(Allocator& allocator, ui::TransformRow row) noexcept;
    void HandleShown(Span<const uint64> values) noexcept;
    void HandleSpace(ui::TransformRow row) noexcept;
    Result<void> ShowSpaceIcon(ui::TransformRow row) noexcept;
    Result<void> ShowName() noexcept;
    Result<void> ShowCells() noexcept;
    // 끄는 동안 그 칸을 건드리지 않는지다.
    bool IsHeld(ui::TransformRow row, uint32 component) const noexcept;

    Allocator& allocator_;
    Args args_;
    BoneList bones_;
    SkeletonPose pose_;
    BonePoseSolver solver_;
    bool readFailed_ = false;
    Values values_[SkeletonBoneTransformCount];
    // 행마다 더한 자세가 있는지다.
    bool changed_[ui::TransformRowCount] = {};
    // 고른 것에 가상 본이 아닌 것이 있다.
    bool hasRealBone_ = false;

    // 창이 열려 있는 동안 남는 보기 값이다.
    bool shown_[SkeletonBoneTransformCount] = {true, true};
    bool world_[ui::TransformRowCount] = {};
    bool keepRatio_ = false;

    Drag drag_ = Drag::None;
    ui::TransformRow dragRow_ = ui::TransformRow::Location;
    uint32 dragComponent_ = 0;
    // 끌기를 시작할 때 자세의 Revision이다.
    uint64 dragRevision_ = 0;
    bool previewed_ = false;

    WeakPtr<ui::EditableTextBox> name_;
    WeakPtr<ui::SegmentedControl> shownBox_;
    WeakPtr<ui::TransformRowValue> cells_[SkeletonBoneTransformCount][ui::TransformRowCount];
    WeakPtr<ui::Button> spaceButtons_[ui::TransformRowCount];
    WeakPtr<ui::Frame> spaceIcons_[ui::TransformRowCount];
};

} // namespace rocks::editor
