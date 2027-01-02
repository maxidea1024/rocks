#pragma once

#include "Preview/IkRigGoalOffset.h"

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Delegate.h>
#include <Core/Math/Transform.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/StringView.h>
#include <Inspector/InspectorLayoutBuilder.h>
#include <SkeletonView/TransformRowNumbers.h>
#include <ToolElements/Inputs/TransformRow.h>
#include <UiFramework/Controls/SpinCommitReason.h>

namespace rocks::ui {

class Button;
class Element;
class Frame;
class SegmentedControl;
class TransformRowValue;

} // namespace rocks::ui

namespace rocks::editor {

class IkRigGoalDrag;
class IkRigMesh;
class IkRigState;

// IK Rig 세부 창에서 본과 목표의 변환 행이다(Docs/Design/IkRig 6.11절 — UE
// FIKRigGenericDetailCustomization): 지금 자세(Current)와 기준 자세(Reference)의 자리, 회전, 배율을
// 보인다. 목표의 지금 자리와 회전만 고칠 수 있다. 목표의 값은 메시 공간이고, 본의 값은 행마다
// 부모에서 본 값과 메시 공간의 값을 고른다. IkRigDetails가 하나를 갖는다. UI 스레드 전용이다.
//
// 사용 예:
//   (void)rows->Start({.state = &state, .drag = &goalDrag});
//   rows->SetReadBone(...);                  // 미리 보기를 지은 뒤
//   (void)rows->AddRows(layout, IkRigTransformRows::Kind::Goals, names);   // 배치할 때마다
//   rows->Update();                          // 프레임마다
//   rows->Release();
class IkRigTransformRows final : public EnableSharedFromThis<IkRigTransformRows> {
public:
    enum class Kind : uint8 {
        Bones,
        Goals
    };

    // 보일 자세다. 묶음의 차례이기도 하다.
    enum class Pose : uint8 {
        Current,
        Reference
    };

    // 행의 칸이 함께 쥔다. 고른 것이 바뀐 뒤에 온 값도 그 칸이 보이던 목표에 쓴다.
    using Names = SharedPtr<const Array<Name>>;
    // 보이는 캐릭터에서 본의 자리(메시 공간)다. 자세가 아직 없거나 그 본이 없으면 빈 값이다.
    using ReadBone = Delegate<Optional<Transform>(Name)>;

    // 포인터는 Release까지 산다.
    struct StartArgs {
        IkRigState* state = nullptr;
        IkRigGoalDrag* drag = nullptr;
    };

    explicit IkRigTransformRows(Allocator& allocator) noexcept;
    ~IkRigTransformRows() noexcept;

    IkRigTransformRows(const IkRigTransformRows&) = delete;
    IkRigTransformRows& operator=(const IkRigTransformRows&) = delete;

    // 오류: 재료가 모자람 InvalidArgument.
    Result<void> Start(const StartArgs& args) noexcept;
    // 부르지 않았거나 read가 빈 값을 주면 본의 지금 자세로 기준 자세를 보인다.
    void SetReadBone(ReadBone&& read) noexcept;
    // 끌던 것을 버린다. 그 뒤 남은 칸은 아무 일도 하지 않는다.
    void Release() noexcept;

    // layout에 Transforms 범주를 더한다. 앞에 만든 칸은 버린 것으로 본다. 오류: names가 없음
    // InvalidArgument, Release 뒤 NotReady, InspectorLayoutBuilder의 오류.
    Result<void> AddRows(InspectorLayoutBuilder& layout, Kind kind, Names names) noexcept;
    // 행이 없는 배치다. 앞에 만든 칸을 버린 것으로 본다.
    void Clear() noexcept;

    // 바뀐 값을 칸에 보인다. 끄는 칸은 건드리지 않는다.
    void Update() noexcept;

    bool IsShown(Pose pose) const noexcept {
        return shownPoses_[static_cast<usize>(pose)];
    }

    bool IsWorld(Pose pose, ui::TransformRow row) const noexcept {
        return isWorld_[static_cast<usize>(pose)][static_cast<usize>(row)];
    }

    // 지금 보이는 칸이다. 아직 만들지 않았으면 null이다.
    SharedPtr<ui::SegmentedControl> PoseChoice() const noexcept;
    SharedPtr<ui::TransformRowValue> ValueBox(Pose pose, ui::TransformRow row) const noexcept;
    SharedPtr<ui::Button> SpaceButton(Pose pose, ui::TransformRow row) const noexcept;

private:
    static constexpr usize PoseCount = 2;

    using ElementResult = Result<SharedPtr<ui::Element>>;

    // 보이는 대상 하나다. bone이 −1이면 지금 메시에 없다.
    struct Target {
        Name name{};
        int32 bone = -1;
        IkRigGoalOffset offset{};
    };

    // 칸 하나와 마지막으로 보인 값이다.
    struct Cell {
        WeakPtr<ui::TransformRowValue> box;
        WeakPtr<ui::Button> space;
        WeakPtr<ui::Frame> spaceIcon;
        Optional<double> shown[ui::TransformComponentCount]{};
        bool isShown[ui::TransformComponentCount] = {};
    };

    // ---- 값 ----

    Result<void> ReadTargets(const Array<Name>& names, Array<Target>& out) const noexcept;
    // 메시 공간의 값이나 부모에서 본 값이다. 알 수 없으면 비어 있다.
    Optional<Transform> ReadPlace(const Target& target, Pose pose, bool isWorld) const noexcept;
    Optional<Transform> ReadBonePlace(uint32 bone, Pose pose) const noexcept;
    // 첫 대상의 세 행이다(복사하는 것).
    bool ReadFirst(Pose pose, TransformRowNumbers (&rows)[ui::TransformRowCount]) const noexcept;
    void ShowRow(Pose pose, ui::TransformRow row) noexcept;
    void Warn(const Result<void>& done, StringView action) const noexcept;

    // ---- 고치기 ----

    bool CanEdit() const noexcept;
    bool IsEdited(ui::TransformRow row) const noexcept;
    // target의 자리에서 row의 component가 value가 되는 값이다. 이미 그 값이면 그대로다.
    IkRigGoalOffset WithComponent(const Target& target, ui::TransformRow row, uint32 component,
                                  double value) const noexcept;
    void WriteComponent(const Names& names, ui::TransformRow row, uint32 component,
                        double value) noexcept;
    void BeginDrag(const Names& names, ui::TransformRow row, uint32 component) noexcept;
    void DragComponent(const Names& names, double value) noexcept;
    void CommitComponent(const Names& names, ui::TransformRow row, uint32 component, double value,
                         ui::SpinCommitReason reason) noexcept;
    void EndDrag(const Names& names) noexcept;
    void DropDrag() noexcept;
    void Reset(ui::TransformRow row) noexcept;
    void Copy(Pose pose, Optional<ui::TransformRow> row) noexcept;
    void Paste(Optional<ui::TransformRow> row) noexcept;

    // ---- 배치와 칸 ----(IkRigTransformRowCells.cpp)

    Result<void> AddPose(InspectorLayoutBuilder& layout, Pose pose) noexcept;
    InspectorCustomRow MakeRow(Pose pose, ui::TransformRow row) noexcept;
    ElementResult MakePoseChoice(Allocator& allocator) noexcept;
    ElementResult MakeValue(Allocator& allocator, Pose pose, ui::TransformRow row) noexcept;
    ElementResult MakeSpace(Allocator& allocator, Pose pose, ui::TransformRow row) noexcept;
    void HandlePoses(Span<const uint64> values) noexcept;
    void HandleSpace(Pose pose, ui::TransformRow row) noexcept;

    Cell& CellOf(Pose pose, ui::TransformRow row) noexcept {
        return cells_[static_cast<usize>(pose)][static_cast<usize>(row)];
    }

    const Cell& CellOf(Pose pose, ui::TransformRow row) const noexcept {
        return cells_[static_cast<usize>(pose)][static_cast<usize>(row)];
    }

    Allocator& allocator_;
    StartArgs args_{};
    ReadBone readBone_{};
    Kind kind_ = Kind::Bones;
    Names names_;
    Array<Target> targets_;
    // targets_를 읽은 rig와 메시다.
    uint64 readRig_ = 0;
    SharedPtr<const IkRigMesh> readMesh_;
    bool isRead_ = false;
    mutable bool hasWarned_ = false;

    // 창이 열려 있는 동안 남는 보기 값이다. 처음은 UE와 같다.
    bool shownPoses_[PoseCount] = {true, false};
    bool isWorld_[PoseCount][ui::TransformRowCount] = {};

    // 숫자 칸을 끄는 중이다.
    bool isDragging_ = false;
    ui::TransformRow dragRow_ = ui::TransformRow::Location;
    uint32 dragComponent_ = 0;

    // 마지막으로 지을 때의 것이다.
    InspectorRowUi rowUi_{};
    InspectorRefreshRequest refresh_{};
    WeakPtr<ui::SegmentedControl> choice_;
    Cell cells_[PoseCount][ui::TransformRowCount];
};

} // namespace rocks::editor
