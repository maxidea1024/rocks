#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <EditorFramework/Lists/PendingRowRename.h>
#include <UiCore/Element.h>
#include <UiFramework/Application/Platform.h>
#include <UiFramework/Controls/SelectionCause.h>
#include <UiFramework/Lists/TableRowSource.h>

namespace rocks::ui {

class CommandList;
class ListView;
class MenuAnchor;
class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

class MeshSocketEditing;
class SocketListRow;

inline constexpr float SocketListRowHeight = 22.0f;

// Socket Manager 탭의 소켓 목록이다(Docs/Design/MeshEditor 16.5절 2·3·8): 여럿 고르기, 글로
// 거르기, 칸 안 이름 바꾸기, 문맥 메뉴, 키. 항목과 고른 것은 MeshSocketEditing의 상태에서 읽고
// 거기에 쓴다. 행 키는 소켓 번호 + 1이다. 상태가 바뀌면 주인이 Sync를 부른다. 소유 스레드
// 전용이다.
//
// 사용 예:
//   auto list = SharedPtr<SocketList>::TryMake(allocator, allocator, SocketList::Args{...});
//   (void)list.Value()->Initialize();
//   list.Value()->SetFilter("Muzzle");
class SocketList final : public ui::Element, public ui::TableRowSource {
    ROCKS_UI_ELEMENT(SocketList, ui::Element)

public:
    // commands는 Generic 셋의 목록이다(Delete·Duplicate·Rename 등). 비면 키와 문맥 메뉴가 없다.
    struct Args {
        SharedPtr<MeshSocketEditing> editing{};
        SharedPtr<ui::TextShaper> shaper{};
        ui::Platform platform{};
        SharedPtr<ui::CommandList> commands{};
    };

    SocketList(Allocator& allocator, Args&& args) noexcept;
    ~SocketList() noexcept override;

    // 목록과 메뉴를 짓고 지금 소켓을 보인다. 오류: 두 번 AlreadyExists, 재료가 모자람
    // InvalidArgument, 할당의 오류.
    Result<void> Initialize() noexcept;
    // 상태에 맞춘다. 보일 소켓이 바뀌면 고치던 이름을 버리고 행을 다시 만들고, 그대로면 보이는
    // 행의 값만 맞춘다.
    void Sync() noexcept;

    // 이름에 text가 든 소켓만 보인다(대소문자 무시, 비면 모두). 보이지 않게 된 소켓은 고른 것에서
    // 뺀다. 오류: 할당 실패(거르기는 그대로다).
    Result<void> SetFilter(StringView text) noexcept;
    StringView Filter() const noexcept;
    // 고른 소켓 가운데 거르기로 보이지 않는 것이 있는지다. 새로 만든 소켓이 그렇다.
    bool HidesSelection() const noexcept;

    // 소켓 socket의 이름 칸을 연다. 행이 아직 없으면 배치된 뒤 연다.
    void BeginRename(uint32 socket, uint32 user) noexcept;
    // 고칠 수 있고 하나만 골랐는지다.
    bool CanRename() const noexcept;
    // 마지막으로 입력한 사용자다.
    uint32 InputUser() const noexcept;

    MeshSocketEditing& Editing() const noexcept {
        return *args_.editing;
    }

    const SharedPtr<ui::TextShaper>& Shaper() const noexcept {
        return args_.shaper;
    }

    const ui::Platform& PlatformServices() const noexcept {
        return args_.platform;
    }

    // 보이는 소켓의 번호들이다(시험).
    Span<const uint32> Shown() const noexcept {
        return shown_.View();
    }

    ui::ListView* List() const noexcept;
    ui::MenuAnchor* ContextMenu() const noexcept;
    // 배치된 행이다(없으면 null).
    SocketListRow* FindRow(uint32 socket) const noexcept;

    // ---- ui::Element ----

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;
    ui::KeyReply OnKeyEvent(const ui::KeyEvent& key) noexcept override;
    ui::PointerReply OnPointerEvent(const ui::PointerEvent& event) noexcept override;

    // ---- ui::TableRowSource ----

    uint32 RootCount() const noexcept override;
    uint64 RootKey(uint32 index) const noexcept override;
    Optional<uint32> FindRootIndex(uint64 key) const noexcept override;
    Result<SharedPtr<ui::Element>> CreateRow(Allocator& allocator) noexcept override;
    Result<void> BindRow(ui::Element& row, ui::TableItem item) noexcept override;
    void SetRowSelected(ui::Element& row, ui::TableItem item, bool selected) noexcept override;

private:
    Result<void> BuildContextMenu() noexcept;
    Result<SharedPtr<ui::Element>> MakeContextMenu() noexcept;
    bool Matches(uint32 socket) const noexcept;
    Result<void> CollectShown(Array<uint32>& out) const noexcept;
    void SyncSelection() noexcept;
    void HandleSelectionChanged(ui::SelectionCause cause) noexcept;
    // 사용자가 고른 것을 상태에 쓴다. 다른 칸에서 고치던 값이 옛 소켓에 확정되도록 초점부터 옮긴다.
    void SelectByUser(Array<uint32>&& sockets) noexcept;
    void CancelEditing() noexcept;
    bool IsEditingName() const noexcept;

    Allocator& allocator_;
    Args args_;
    SharedPtr<ui::ListView> list_;
    SharedPtr<ui::MenuAnchor> contextMenu_;
    String filter_;
    // 보이는 소켓의 번호들이다(목록 차례).
    Array<uint32> shown_;
    PendingRowRename rename_;
    bool syncing_ = false;
    // 사용자가 고른 것을 상태에 넘기기 전이다. 그 사이의 상태 맞춤은 선택을 건드리지 않는다.
    bool selecting_ = false;
};

} // namespace rocks::editor
