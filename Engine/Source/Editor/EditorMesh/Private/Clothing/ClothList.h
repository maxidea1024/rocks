#pragma once

#include "ClothingState.h"

#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Localization/Text.h>
#include <UiCore/Element.h>
#include <UiFramework/Application/Platform.h>
#include <UiFramework/Application/UiTimer.h>
#include <UiFramework/Controls/SelectionCause.h>
#include <UiFramework/Lists/TableRowSource.h>

namespace rocks::ui {

class CommandList;
class HeaderRow;
class ListView;
class MenuAnchor;
class MenuBuilder;
class TextLabel;
class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

class ClothListRow;
class EditorCommands;

// 목록 행 높이다(컴포넌트 트리 행과 같다).
inline constexpr float ClothListRowHeight = 22.0f;

// Clothing 탭의 천 목록과 마스크 목록이 함께 쓰는 목록이다(Docs/Design/MeshEditor 12.5절 2·3):
// 하나만 고르기, 칸 안 이름 바꾸기(F2·다시 누르기·메뉴), 지우기(Delete·메뉴), 문맥 메뉴, 빈 글.
// 행을 모두 보일 만큼 크고 스크롤은 바깥 스크롤 상자가 한다. 항목은 ClothingState에서 읽고 고른
// 것도 거기에 쓴다. 행 키는 번호 + 1이다. 소유 스레드 전용이다.
//
// 파생 클래스(ClothDataList·ClothMaskList)는 항목을 읽고 고치는 함수를 채운다.
class ClothList : public ui::Element, public ui::TableRowSource {
    ROCKS_UI_ELEMENT(ClothList, ui::Element)

public:
    // commands는 목록보다 오래 산다. null이면 F2·Delete 키가 없다(Warning).
    struct Args {
        SharedPtr<ClothingState> state{};
        SharedPtr<ui::TextShaper> shaper{};
        ui::Platform platform{};
        const EditorCommands* commands = nullptr;
    };

    // 행 하나에 보일 값이다. 켜기 칸과 대상 글은 열 머리가 있는 목록만 보인다.
    struct RowContent {
        explicit RowContent(Allocator& allocator) noexcept : name(allocator) {
        }

        String name;
        bool enabled = false;
        bool canEnable = false;
        Text target;
    };

    ClothList(Allocator& allocator, Args&& args) noexcept;
    ~ClothList() noexcept override;

    // 목록·빈 글·메뉴·키를 짓고 지금 항목을 보인다. 오류: 두 번 AlreadyExists, 재료가 모자람
    // InvalidArgument, 할당·셰이핑의 오류.
    Result<void> Initialize() noexcept;
    // 상태에 맞춘다. 항목 수나 주인(마스크 목록의 천 LOD)이 바뀌면 고치던 이름을 버리고 행을 다시
    // 만들고, 그대로면 보이는 행의 값만 맞춘다(고치던 칸은 그대로 둔다).
    void Sync() noexcept;
    // 행 row의 이름 칸을 연다. 행이 아직 없으면 배치된 뒤 연다.
    void BeginRename(uint32 row, uint32 user) noexcept;
    bool CanRename() const noexcept;
    bool CanDelete() const noexcept;
    // 고른 항목을 지운다.
    void DeleteSelected() noexcept;

    ui::ListView* List() const noexcept;
    ui::HeaderRow* Header() const noexcept;
    ui::MenuAnchor* ContextMenu() const noexcept;
    ui::TextLabel* EmptyLabel() const noexcept;
    // 배치된 행이다(없으면 null).
    ClothListRow* FindRow(uint32 row) const noexcept;

    const SharedPtr<ui::TextShaper>& Shaper() const noexcept {
        return args_.shaper;
    }

    const ui::Platform& PlatformServices() const noexcept {
        return args_.platform;
    }

    ClothingState& State() const noexcept {
        return *args_.state;
    }

    // ---- 행이 부르는 것 ----

    // 행 row의 값이다. 오류: 없는 행 InvalidArgument, 이름 풀기·할당의 오류.
    virtual Result<void> Describe(uint32 row, RowContent& out) noexcept = 0;
    // 이름으로 쓸 수 있는지다. 아니면 error에 까닭을 준다.
    virtual bool ValidateName(StringView text, Text& error) const noexcept = 0;
    virtual void Rename(uint32 row, StringView name) noexcept = 0;
    virtual void SetEnabledFlag(uint32 row, bool enabled) noexcept;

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

protected:
    virtual uint32 ItemCount() const noexcept = 0;
    virtual uint32 SelectedItem() const noexcept = 0;
    virtual void SelectItem(uint32 item) noexcept = 0;
    virtual void Delete(uint32 item) noexcept = 0;
    // 항목들의 주인이다. 바뀌면 같은 번호라도 다른 항목이다.
    virtual uint64 Owner() const noexcept;
    virtual TextLiteral EmptyText() const noexcept = 0;
    // 열 머리다. 머리가 없는 목록은 null이다.
    virtual Result<SharedPtr<ui::HeaderRow>> MakeHeader() noexcept;
    virtual void FillMenu(ui::MenuBuilder& menu) noexcept = 0;

    // 메뉴를 연 뒤 천이 바뀌지 않았는지다. 바뀌었으면 메뉴에 보인 번호가 다른 항목일 수 있어
    // Warning을 남긴다. 메뉴 항목은 실행할 때 먼저 부른다.
    bool IsMenuCurrent() const noexcept;
    // text가 빈 이름(None)이 되는 글인지다.
    static bool IsNoneName(StringView text) noexcept;
    // Rename·Delete 항목을 단축키와 함께 넣는다.
    void AddRenameEntry(ui::MenuBuilder& menu) noexcept;
    void AddDeleteEntry(ui::MenuBuilder& menu) noexcept;
    // 마지막으로 입력한 사용자다.
    uint32 InputUser() const noexcept;

    Allocator& allocator_;

private:
    Result<void> BuildEmptyLabel() noexcept;
    Result<void> BuildContextMenu() noexcept;
    Result<void> MapCommands() noexcept;
    Result<SharedPtr<ui::Element>> MakeContextMenu() noexcept;
    void HandleSelectionChanged(ui::SelectionCause cause) noexcept;
    // 사용자가 누른 항목을 고른다. 다른 칸에서 고치던 값이 옛 항목에 확정되도록 초점부터 옮긴다.
    void SelectByUser(uint32 item) noexcept;
    void SyncSelection() noexcept;
    void CancelEditing() noexcept;
    void InvalidateRows() noexcept;
    void RunPendingRename() noexcept;
    void StopPendingRename() noexcept;
    float ListHeight() const noexcept;

    Args args_;
    SharedPtr<ui::HeaderRow> header_;
    SharedPtr<ui::ListView> list_;
    SharedPtr<ui::TextLabel> empty_;
    SharedPtr<ui::MenuAnchor> contextMenu_;
    SharedPtr<ui::CommandList> commands_;
    uint32 shownCount_ = 0;
    uint64 shownOwner_ = 0;
    bool syncing_ = false;
    // 문맥 메뉴를 만들 때의 상태 세대다.
    uint64 menuGeneration_ = 0;
    // 행이 배치되기를 기다리는 이름 바꾸기다.
    Optional<uint32> pendingRename_;
    uint32 pendingUser_ = 0;
    uint32 pendingFrames_ = 0;
    SharedPtr<ui::UiTimer> frameTimer_;
};

} // namespace rocks::editor
