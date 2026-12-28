#pragma once

#include <Base/Types.h>
#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <UiCore/Element.h>
#include <UiFramework/Application/Platform.h>

namespace rocks::ui {

class ActionButton;
class CommandList;
class SearchBox;
class Splitter;
class StackPanel;
class Switcher;
class TextLabel;
class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

class MeshSocketEditing;
class SocketList;

// Socket Manager 탭의 내용이다(Docs/Design/MeshEditor 16.5절 2 — UE SSocketManager): 위에 검색 칸,
// 머리 줄과 Create Socket 단추, 소켓 목록, 소켓 수가 있고 아래에 고른 소켓의 Details가 있다. 상태가
// 바뀌면 함께 맞춘다. 소유 스레드 전용이다.
class SocketManagerPanel final : public ui::Element {
    ROCKS_UI_ELEMENT(SocketManagerPanel, ui::Element)

public:
    struct Args {
        SharedPtr<MeshSocketEditing> editing{};
        SharedPtr<ui::TextShaper> shaper{};
        ui::Platform platform{};
        // Generic 셋의 목록이다. 비면 목록의 키와 문맥 메뉴가 없다.
        SharedPtr<ui::CommandList> commands{};
        SharedPtr<ui::Element> details{};
        // 상태에 맞춘 뒤 부른다(Details 배치).
        Delegate<void()> onSynced{};
    };

    explicit SocketManagerPanel(Allocator& allocator) noexcept;
    ~SocketManagerPanel() noexcept override;

    // 오류: 두 번 AlreadyExists, 재료가 모자람 InvalidArgument, 할당·셰이핑의 오류.
    Result<void> Initialize(Args&& args) noexcept;
    // 상태를 더 듣지 않는다(문서를 놓기 전).
    void Disconnect() noexcept;

    // 소켓을 만들고 이름 바꾸기로 들어간다.
    void CreateSocket() noexcept;

    SocketList* List() const noexcept;
    ui::SearchBox* Search() const noexcept;
    ui::ActionButton* CreateButton() const noexcept;
    ui::TextLabel* CountLabel() const noexcept;
    ui::Switcher* DetailsSwitcher() const noexcept;

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;

private:
    Result<SharedPtr<ui::StackPanel>> BuildListPart() noexcept;
    Result<SharedPtr<ui::Element>> BuildHeader() noexcept;
    Result<void> BuildSearch() noexcept;
    Result<void> BuildDetails(const SharedPtr<ui::Element>& details) noexcept;
    void Sync() noexcept;
    void ApplyFilter(StringView text) noexcept;

    Allocator& allocator_;
    SharedPtr<MeshSocketEditing> editing_;
    SharedPtr<ui::TextShaper> shaper_;
    ui::Platform platform_;
    Delegate<void()> onSynced_;
    SharedPtr<SocketList> list_;
    SharedPtr<ui::SearchBox> search_;
    SharedPtr<ui::ActionButton> create_;
    SharedPtr<ui::TextLabel> count_;
    SharedPtr<ui::Switcher> switcher_;
    SharedPtr<ui::Splitter> splitter_;
};

} // namespace rocks::editor
