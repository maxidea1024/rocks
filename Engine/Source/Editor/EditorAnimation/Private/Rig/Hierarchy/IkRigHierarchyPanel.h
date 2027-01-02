#pragma once

#include "IkRigTree.h"

#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <UiCore/Element.h>

namespace rocks::ui {

class ActionButton;
class ComboButton;
class SearchBox;
class StackPanel;

} // namespace rocks::ui

namespace rocks::editor {

class IkRigMeshButton;
class ShellAssetBrowsing;

// Hierarchy 탭의 내용이다(Docs/Design/IkRig 6.10절 — UE SIKRigHierarchy): 더하기 단추, 찾기,
// 거르기와 본의 트리. rig에 메시가 없으면 대신 메시를 고르는 단추를 보인다. UI 스레드 전용이다.
//
// 사용 예(창):
//   auto panel = SharedPtr<IkRigHierarchyPanel>::TryMake(allocator, allocator);
//   (void)panel.Value()->Initialize({.tree = {.state = &state, .edits = &edits,
//                                             .source = source, .commands = commands,
//                                             .shaper = shaper, .platform = platform},
//                                    .browsing = browsing});
//   panel.Value()->Update();    // 프레임마다, IkRigState::Update 뒤
//   panel.Value()->Release();   // state와 edits를 놓기 전
//
// 수명: 요소는 탭이 더 쥘 수 있다. Release 뒤에는 아무 일도 하지 않는다.
class IkRigHierarchyPanel final : public ui::Element {
    ROCKS_UI_ELEMENT(IkRigHierarchyPanel, ui::Element)

public:
    struct Args {
        // clearSearch는 이 패널이 채운다.
        IkRigTree::StartArgs tree{};
        // 비어 있으면 메시를 고르는 단추가 꺼진다.
        ShellAssetBrowsing* browsing = nullptr;
    };

    explicit IkRigHierarchyPanel(Allocator& allocator) noexcept;
    ~IkRigHierarchyPanel() noexcept override;

    // 오류: 두 번 AlreadyExists, 재료가 모자람 InvalidArgument, 할당과 글자의 오류.
    Result<void> Initialize(Args&& args) noexcept;
    void Release() noexcept;
    void Update() noexcept;

    IkRigTree* Tree() const noexcept;
    ui::ActionButton* AddButton() const noexcept;
    ui::SearchBox* Search() const noexcept;
    ui::ComboButton* FilterButton() const noexcept;
    IkRigMeshButton* MeshButton() const noexcept;
    // 트리와 그 위의 줄을 보인다. 메시가 없으면 거짓이다.
    bool IsTreeShown() const noexcept;

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;

private:
    Result<void> BuildAddButton() noexcept;
    Result<void> BuildSearch() noexcept;
    Result<void> BuildFilterButton() noexcept;
    Result<void> BuildBar() noexcept;
    Result<void> BuildMeshLine() noexcept;
    Result<void> BuildColumn() noexcept;
    Result<SharedPtr<ui::Element>> MakeAddMenu() noexcept;
    Result<SharedPtr<ui::Element>> MakeFilterMenu() noexcept;
    void ShowParts() noexcept;

    Allocator& allocator_;
    SharedPtr<IkRigHierarchyCommands> commands_;
    SharedPtr<ui::TextShaper> shaper_;
    ui::Platform platform_{};
    SharedPtr<IkRigTree> tree_;
    SharedPtr<ui::ActionButton> add_;
    SharedPtr<ui::SearchBox> search_;
    SharedPtr<ui::ComboButton> filter_;
    SharedPtr<IkRigMeshButton> mesh_;
    SharedPtr<ui::StackPanel> bar_;
    SharedPtr<ui::StackPanel> meshLine_;
    SharedPtr<ui::StackPanel> column_;
};

} // namespace rocks::editor
