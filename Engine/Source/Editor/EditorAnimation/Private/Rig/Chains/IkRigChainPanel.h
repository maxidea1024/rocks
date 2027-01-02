#pragma once

#include "IkRigChainFilter.h"
#include "IkRigChainList.h"

#include <Base/Types.h>
#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Localization/Loc.h>
#include <UiCore/Element.h>

namespace rocks::ui {

class ActionButton;
class ComboButton;
class SearchBox;
class StackPanel;

} // namespace rocks::ui

namespace rocks::editor {

class IkRigBoneCombo;

// IK Retargeting 탭의 내용이다(Docs/Design/IkRig 6.10절 — UE SIKRigRetargetChainList): 골반과 루트
// 모션의 본, 사슬을 더하는 단추, 찾기와 거르기, 사슬의 목록. UI 스레드 전용이다.
//
// 사용 예(창):
//   auto panel = SharedPtr<IkRigChainPanel>::TryMake(allocator, allocator);
//   (void)panel.Value()->Initialize({.list = {.state = &state, .edits = &edits, .bones = bones,
//                                             .shaper = shaper, .platform = platform}});
//   panel.Value()->Update();    // 프레임마다, IkRigState::Update 뒤
//   panel.Value()->Release();   // state와 edits를 놓기 전
//
// 수명: 요소는 탭이 더 쥘 수 있다. Release 뒤에는 아무 일도 하지 않는다.
class IkRigChainPanel final : public ui::Element {
    ROCKS_UI_ELEMENT(IkRigChainPanel, ui::Element)

public:
    struct Args {
        IkRigChainList::Args list{};
        // 새 사슬을 묻는 창을 연다. 비어 있으면 Add New Chain이 꺼진다.
        Delegate<void()> onAdd{};
    };

    explicit IkRigChainPanel(Allocator& allocator) noexcept;
    ~IkRigChainPanel() noexcept override;

    // 오류: 두 번 AlreadyExists, 재료가 모자람 InvalidArgument, 할당과 글자의 오류.
    Result<void> Initialize(Args&& args) noexcept;
    void Release() noexcept;
    void Update() noexcept;

    IkRigChainList* List() const noexcept;
    IkRigBoneCombo* PelvisCombo() const noexcept;
    IkRigBoneCombo* RootCombo() const noexcept;
    ui::ActionButton* AddButton() const noexcept;
    ui::SearchBox* Search() const noexcept;
    ui::ComboButton* FilterButton() const noexcept;

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;

private:
    // rig의 본 칸을 바꾸는 IkRigEdits의 함수다.
    using BoneEdit = Result<void> (IkRigEdits::*)(Name) noexcept;

    Result<SharedPtr<IkRigBoneCombo>> MakeBoneCombo(BoneEdit edit) noexcept;
    Result<SharedPtr<ui::StackPanel>> MakeBoneLine() noexcept;
    Result<void> BuildAddButton() noexcept;
    Result<void> BuildSearch() noexcept;
    Result<void> BuildFilterButton() noexcept;
    Result<SharedPtr<ui::StackPanel>> MakeBar() noexcept;
    Result<void> BuildColumn() noexcept;
    Result<SharedPtr<ui::Element>> MakeFilterMenu() noexcept;
    Result<void> ShowBones() noexcept;
    Text BoneProblem(Name bone) const noexcept;
    IkRigState* State() const noexcept;

    Allocator& allocator_;
    Delegate<void()> onAdd_{};
    SharedPtr<IkRigChainList> list_;
    SharedPtr<IkRigBoneCombo> pelvis_;
    SharedPtr<IkRigBoneCombo> root_;
    SharedPtr<ui::ActionButton> add_;
    SharedPtr<ui::SearchBox> search_;
    SharedPtr<ui::ComboButton> filter_;
    SharedPtr<ui::StackPanel> column_;
    // 마지막으로 맞춘 rig의 번호다.
    uint64 seenRig_ = 0;
};

} // namespace rocks::editor
