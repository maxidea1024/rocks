#pragma once

#include "CurveInfoEdits.h"
#include "CurveInfoState.h"

#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <UiCore/Element.h>
#include <UiFramework/Application/Platform.h>

namespace rocks::ui {

class ActionButton;
class Frame;
class MenuAnchor;
class SearchBox;
class StackPanel;
class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

class CurveInfoList;
class EditorCommands;

// Anim Curves 탭의 내용이다(Docs/Design/MeshEditor 17.11절 MX9g2 1·3): 위에서부터 "Add Curve"
// 단추, 거르기 단추와 찾기 칸, 목록이다. 소유 스레드 전용이다.
//
// 사용 예:
//   auto panel = SharedPtr<CurveInfoPanel>::TryMake(allocator, allocator);
//   auto ready = panel.Value()->Initialize({.state = state, .edits = edits, .shaper = shaper,
//                                           .platform = platform});
class CurveInfoPanel final : public ui::Element {
    ROCKS_UI_ELEMENT(CurveInfoPanel, ui::Element)

public:
    struct Args {
        SharedPtr<CurveInfoState> state{};
        SharedPtr<CurveInfoEdits> edits{};
        // 목록의 키 명령이다. 요소보다 오래 산다. null이면 키가 없다(Warning).
        const EditorCommands* commands = nullptr;
        SharedPtr<ui::TextShaper> shaper{};
        ui::Platform platform{};
        // 커브를 쓰는 곳을 찾는 화면을 연다. 빈 이름이면 찾는 글을 바꾸지 않는다. 비면 그 단추와
        // 메뉴가 없다.
        Delegate<void(Name)> findUses{};
    };

    explicit CurveInfoPanel(Allocator& allocator) noexcept;
    ~CurveInfoPanel() noexcept override;

    // 오류: 두 번 AlreadyExists, 재료가 모자람 InvalidArgument, 할당·셰이핑·구독의 오류.
    Result<void> Initialize(Args&& args) noexcept;
    // 상태를 그만 듣는다. 요소가 더 살아 있어도 된다.
    void Disconnect() noexcept;

    CurveInfoList* List() const noexcept;
    ui::ActionButton* AddButton() const noexcept;
    // "Find/Replace Curves..."다. 찾는 화면이 없으면 null이다.
    ui::ActionButton* FindButton() const noexcept;
    ui::MenuAnchor* FilterButton() const noexcept;
    ui::SearchBox* Search() const noexcept;

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;

private:
    Result<void> BuildList(Args&& args) noexcept;
    Result<void> BuildAddButton() noexcept;
    Result<void> BuildFindButton() noexcept;
    void FindUses(Name curve) noexcept;
    // 고른 커브의 첫째를 쓰는 곳을 찾는다. 고른 것이 없으면 찾는 화면만 연다.
    void FindSelectedUses() noexcept;
    Result<void> BuildFilterButton() noexcept;
    Result<void> BuildSearch(const ui::Platform& platform) noexcept;
    Result<void> BuildColumn() noexcept;
    Result<SharedPtr<ui::Element>> MakeFilterMenu() noexcept;
    void ToggleFilter(CurveInfoFlag flag) noexcept;
    // 켠 거르기가 있으면 단추의 아이콘을 강조한다.
    Result<void> SyncFilterButton() noexcept;
    void ClearFilters() noexcept;

    Allocator& allocator_;
    SharedPtr<ui::TextShaper> shaper_;
    SharedPtr<ui::StackPanel> column_;
    SharedPtr<ui::ActionButton> add_;
    SharedPtr<ui::ActionButton> find_;
    Delegate<void(Name)> findUses_;
    SharedPtr<CurveInfoState> state_;
    SharedPtr<ui::MenuAnchor> filter_;
    SharedPtr<ui::Frame> filterIcon_;
    SharedPtr<ui::SearchBox> search_;
    SharedPtr<CurveInfoList> list_;
};

} // namespace rocks::editor
