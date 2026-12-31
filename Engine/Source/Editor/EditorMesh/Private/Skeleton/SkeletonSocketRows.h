#pragma once

#include "../Sockets/SocketFields.h"
#include "SkeletonSocketValues.h"

#include <Animation/Skeleton.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/StringView.h>
#include <SkeletonView/SkeletonItemRef.h>
#include <ToolElements/PropertyGrid/PropertyGridSource.h>
#include <UiFramework/Application/Platform.h>
#include <UiFramework/Controls/SpinCommitReason.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::ui {

class CheckBox;
class EditableTextBox;
class RotatorInputBox;
class SearchableComboBox;
class VectorInputBox;

} // namespace rocks::ui

namespace rocks::editor {

class SkeletonEditing;
class SkeletonState;

// 소켓 Details의 행이다.
enum class SkeletonSocketRow : uint8 {
    Name,
    Bone,
    Location,
    Rotation,
    Scale,
    AlwaysAnimated,
};

inline constexpr uint32 SkeletonSocketRowCount = 6;

// 고른 소켓의 Details 행이다(Docs/Design/MeshEditor 17.8절 2 — UE FSkeletalMeshSocketDetails). 두
// 에셋의 소켓을 함께 고를 수 있어 Inspector 대신 직접 만든다. 여럿이면 같은 값은 그 값, 다른 값은
// 빈 칸이다. 칸을 끄는 동안에는 SkeletonState의 미리 보기만 바꾸고 놓을 때 한 번 쓴다. 칸의 콜백은
// 이 객체를 약하게 잡는다. SkeletonDetailsPanel이 격자보다 오래 갖는다. 소유 스레드 전용이다.
//
// 사용 예:
//   auto rows = SharedPtr<SkeletonSocketRows>::TryMake(allocator, allocator, Args{...});
//   if (rows.Value()->SyncSockets()) { (void)grid->Refresh(); } else { rows.Value()->ShowValues();
//   }
class SkeletonSocketRows final : public ui::PropertyGridSource,
                                 public EnableSharedFromThis<SkeletonSocketRows> {
public:
    struct Args {
        SharedPtr<SkeletonState> state{};
        SharedPtr<SkeletonEditing> editing{};
        SharedPtr<ui::TextShaper> shaper{};
        ui::Platform platform{};
        // 칸의 값이나 기본값과 다른지가 바뀌었다. 격자의 행 상태를 맞추는 데 쓴다.
        Delegate<void()> onValuesShown{};
    };

    SkeletonSocketRows(Allocator& allocator, Args&& args) noexcept;
    ~SkeletonSocketRows() noexcept override;

    SkeletonSocketRows(const SkeletonSocketRows&) = delete;
    SkeletonSocketRows& operator=(const SkeletonSocketRows&) = delete;

    // 상태와 편집을 놓는다. 끄는 중이면 미리 보기를 버린다. 그 뒤 칸의 입력은 아무 일도 하지
    // 않는다.
    void Release() noexcept;

    // 고른 소켓이 보이던 것과 다르면 새로 담고 참이다. 그때는 격자를 다시 지어야 한다. 담지 못하면
    // Warning을 남기고 비운다.
    bool SyncSockets() noexcept;
    // 칸과 행 상태에 지금 값을 보인다. 끄는 동안에는 그 필드의 칸을 건드리지 않는다.
    void ShowValues() noexcept;

    // 에셋을 다시 읽었다. 끄던 값을 새 값에 덮어쓰지 않게 버린다.
    void OnAssetsRead() noexcept;

    // 보이는 소켓들이다(고른 차례).
    Span<const SkeletonItemRef> Sockets() const noexcept;
    bool IsDragging() const noexcept {
        return drag_ == Drag::Active;
    }

    static uint64 KeyOf(SkeletonSocketRow row) noexcept;

    // 지금 만든 칸이다(없으면 빈 값 — 시험).
    SharedPtr<ui::EditableTextBox> TextBox(SkeletonSocketRow row) const noexcept;
    SharedPtr<ui::SearchableComboBox> BoneBox() const noexcept;
    SharedPtr<ui::VectorInputBox> VectorBox(SocketField field) const noexcept;
    SharedPtr<ui::RotatorInputBox> RotationBox() const noexcept;
    SharedPtr<ui::CheckBox> AnimatedBox() const noexcept;

    // --- PropertyGridSource ---
    uint32 RootCount() const noexcept override;
    uint64 RootKey(uint32 index) const noexcept override;
    uint32 ChildCount(uint64 parent) const noexcept override;
    uint64 ChildKey(uint64 parent, uint32 index) const noexcept override;
    bool Describe(uint64 key, ui::PropertyGridItem& out) const noexcept override;
    Result<SharedPtr<ui::Element>> MakeValueElement(const ui::PropertyGridItem& item,
                                                    Allocator& allocator) noexcept override;
    void OnResetToDefault(uint64 key) noexcept override;

private:
    using ElementResult = Result<SharedPtr<ui::Element>>;
    // 격자를 다시 지을 때마다 새로 만든다. 칸은 자기가 보이던 소켓을 쥔다: 이름을 치다가 다른
    // 소켓을 누르면 고른 것이 먼저 바뀌고 확정이 뒤에 온다.
    using SocketList = SharedPtr<Array<SkeletonItemRef>>;

    // 칸 끌기의 상태다. Done은 끝난 값을 이미 썼거나 버렸고 단추를 놓기를 기다리는 때다.
    enum class Drag : uint8 {
        None,
        Active,
        Done,
    };

    bool IsSingle() const noexcept {
        return Sockets().Size() == 1;
    }

    Result<void> ReadValues() noexcept;
    ElementResult MakeText(Allocator& allocator, SkeletonSocketRow row) noexcept;
    ElementResult MakeName(Allocator& allocator) noexcept;
    ElementResult MakeBone(Allocator& allocator) noexcept;
    ElementResult MakeVector(Allocator& allocator, SocketField field) noexcept;
    ElementResult MakeRotation(Allocator& allocator) noexcept;
    ElementResult MakeAnimated(Allocator& allocator) noexcept;

    Result<void> ShowCells() noexcept;
    // 여럿을 골랐을 때의 읽기 전용 글과 하나일 때의 이름이다.
    Result<void> ShowText(SkeletonSocketRow row) noexcept;
    Result<void> ShowBone() noexcept;
    // 부모가 될 수 있는 본의 이름을 콤보에 넣는다.
    Result<void> FillBones(ui::SearchableComboBox& box) noexcept;
    void HandleBoneOpening() noexcept;
    void HandleBonePicked(const SocketList& sockets, int32 index) noexcept;

    void CheckName(const SocketList& sockets, StringView text) noexcept;
    void CommitName(const SocketList& sockets, StringView text) noexcept;

    void BeginDrag(const SocketList& sockets, SocketField field) noexcept;
    void DragComponent(const SocketList& sockets, uint32 component, double value) noexcept;
    void CommitComponent(const SocketList& sockets, SocketField field, uint32 component,
                         double value, ui::SpinCommitReason reason) noexcept;
    void EndDrag(const SocketList& sockets) noexcept;
    // 끄던 값을 버린다.
    void DropDrag(Drag next) noexcept;

    Allocator& allocator_;
    Args args_;
    SocketList sockets_;
    SharedBoneSocketValues values_{};

    Drag drag_ = Drag::None;
    SocketField dragField_ = SocketField::Location;
    // 끌기를 시작할 때의 값이다.
    BoneSocket dragStart_{};
    bool previewed_ = false;

    WeakPtr<ui::EditableTextBox> texts_[2];
    WeakPtr<ui::SearchableComboBox> bone_;
    WeakPtr<ui::VectorInputBox> vectors_[SocketFieldCount];
    WeakPtr<ui::RotatorInputBox> rotation_;
    WeakPtr<ui::CheckBox> animated_;
    // 콤보 항목의 본이다. 지금 부모가 에셋에 없으면 첫 항목이 그 이름이다.
    Array<SkeletonItemRef> bones_;
    bool hasMissingBone_ = false;
};

} // namespace rocks::editor
