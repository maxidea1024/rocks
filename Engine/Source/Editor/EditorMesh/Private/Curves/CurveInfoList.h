#pragma once

#include "CurveInfoEdits.h"
#include "CurveInfoState.h"

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Delegate.h>
#include <Core/Math/Vector2.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <EditorFramework/Lists/PendingRowRename.h>
#include <UiCore/Element.h>
#include <UiFramework/Application/Platform.h>
#include <UiFramework/Lists/TableRowSource.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::ui {

class CommandList;
class HeaderRow;
class ListView;
class MenuAnchor;
enum class SelectionCause : uint8;

} // namespace rocks::ui

namespace rocks::editor {

class CurveInfoRow;
class EditorCommands;

inline constexpr float CurveInfoRowHeight = 24.0f;

// 열 머리의 열 차례다.
inline constexpr usize CurveInfoNameColumn = 0;
inline constexpr usize CurveInfoTypeColumn = 1;
inline constexpr usize CurveInfoBonesColumn = 2;
inline constexpr usize CurveInfoMaxLodColumn = 3;

// Anim Curves 탭의 목록이다(Docs/Design/MeshEditor 17.11절 MX9g2 2·3·6): 열 머리, 여럿 고르기,
// 찾는 글과 종류로 거르기, 이름 칸, 문맥 메뉴와 F2·Delete·복사·붙여넣기 키. 커브와 고른 것은
// CurveInfoState의 것이다. 걸러져 보이지 않는 커브는 고른 채로 남지만 명령은 보이는 것만 다룬다.
// 소유 스레드 전용이다.
//
// 사용 예:
//   auto list = SharedPtr<CurveInfoList>::TryMake(allocator, allocator, CurveInfoList::Args{...});
//   ROCKS_RETURN_IF_ERROR(list.Value()->Initialize());
//   list.Value()->SetFlagFilter(CurveInfoFlag::MorphTarget, true);
class CurveInfoList final : public ui::Element, public ui::TableRowSource {
    ROCKS_UI_ELEMENT(CurveInfoList, ui::Element)

public:
    // commands는 목록보다 오래 산다. null이면 키가 없다(Warning).
    struct Args {
        SharedPtr<CurveInfoState> state{};
        SharedPtr<CurveInfoEdits> edits{};
        const EditorCommands* commands = nullptr;
        SharedPtr<ui::TextShaper> shaper{};
        ui::Platform platform{};
        // 편집한 커브가 걸러져 보이지 않는다. 찾는 글과 종류 거르기를 모두 푼다. 묶지 않으면 목록이
        // 스스로 푼다.
        Delegate<void()> clearFilters{};
        // 커브를 쓰는 곳을 찾는 화면을 연다. 빈 이름이면 찾는 글을 바꾸지 않는다. 비면 그 단추와
        // 메뉴가 없다.
        Delegate<void(Name)> findUses{};
    };

    CurveInfoList(Allocator& allocator, Args&& args) noexcept;
    ~CurveInfoList() noexcept override;

    // 머리와 목록을 짓고 지금 커브를 보인다. 오류: 두 번 AlreadyExists, 재료가 모자람
    // InvalidArgument, 할당·셰이핑·구독의 오류.
    Result<void> Initialize() noexcept;
    // 상태를 그만 듣는다. 요소가 더 살아 있어도 된다.
    void Disconnect() noexcept;

    // ---- 거르기 ----

    // 이름에 text가 든 커브만 보인다(대소문자 무시, 비면 모두). 오류: 할당 실패(그대로다).
    Result<void> SetSearchText(StringView text) noexcept;
    StringView SearchText() const noexcept {
        return searchText_.View();
    }

    // 켠 종류가 있으면 그 가운데 하나라도 있는 커브만 보인다. 찾는 글과 함께 건다.
    void SetFlagFilter(CurveInfoFlag flag, bool on) noexcept;
    bool IsFlagFiltered(CurveInfoFlag flag) const noexcept;
    void ClearFlagFilters() noexcept;

    CurveInfoState& State() const noexcept {
        return *args_.state;
    }

    CurveInfoEdits& Edits() const noexcept {
        return *args_.edits;
    }

    const SharedPtr<ui::TextShaper>& Shaper() const noexcept {
        return args_.shaper;
    }

    const ui::Platform& PlatformServices() const noexcept {
        return args_.platform;
    }

    // 행 키의 커브다(목록에 없으면 null). 목록이 바뀔 때까지 산다.
    const CurveInfoItem* ItemOf(uint64 key) const noexcept;
    // 고른 커브 가운데 보이는 것이 curve 하나뿐인지다.
    bool IsOnlySelected(Name curve) const noexcept;
    bool IsRefreshPending() const noexcept;

    // ---- 명령 ----

    bool CanRenameSelected() const noexcept;
    // 고른 커브 가운데 보이는 것이 하나면 그 이름 칸을 연다.
    void RenameSelected() noexcept;
    bool CanDeleteSelected() const noexcept;
    void DeleteSelected() noexcept;
    bool CanCopySelected() const noexcept;
    void CopySelected() noexcept;
    bool CanPaste() const noexcept;
    void Paste() noexcept;
    bool CanFindUses() const noexcept;
    // 고른 커브 가운데 보이는 것이 하나면 그 커브를 쓰는 곳을 찾는다.
    void FindUses() noexcept;
    // 이름을 바꾸고, 걸러져 보이지 않게 되면 거르기를 푼다. 실패는 편집이 알린다.
    void Rename(Name curve, StringView typed) noexcept;
    // 새 커브의 이름을 받는 메뉴다. 이름을 받으면 anchor를 닫고 더한다.
    Result<SharedPtr<ui::Element>> MakeAddMenu(const SharedPtr<ui::MenuAnchor>& anchor) noexcept;

    ui::HeaderRow* Header() const noexcept;
    ui::ListView* List() const noexcept;
    ui::MenuAnchor* ContextMenu() const noexcept;
    // 메뉴의 Add Curve가 이름을 묻는 자리다.
    ui::MenuAnchor* AddMenu() const noexcept;
    // 배치된 행이다(없으면 null).
    CurveInfoRow* FindRow(Name curve) const noexcept;

    // ---- ui::Element ----

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;
    ui::PointerReply OnPointerEvent(const ui::PointerEvent& event) noexcept override;
    ui::KeyReply OnKeyEvent(const ui::KeyEvent& key) noexcept override;

    // ---- ui::TableRowSource ----

    uint32 RootCount() const noexcept override;
    uint64 RootKey(uint32 index) const noexcept override;
    Optional<uint32> FindRootIndex(uint64 key) const noexcept override;
    Result<SharedPtr<ui::Element>> CreateRow(Allocator& allocator) noexcept override;
    Result<void> BindRow(ui::Element& row, ui::TableItem item) noexcept override;

private:
    // 보이는 커브 하나다. 키는 이름마다 바뀌지 않는다.
    struct Shown {
        uint64 key = 0;
        Name curve{};
    };

    Result<void> BuildHeader() noexcept;
    Result<void> BuildMenus() noexcept;
    Result<void> MapCommands() noexcept;
    Result<void> MapFindUses() noexcept;
    Result<SharedPtr<ui::Element>> MakeContextMenu() noexcept;
    void OpenAddMenu() noexcept;
    void AddCurve(StringView typed) noexcept;

    bool Passes(const CurveInfoItem& curve) const noexcept;
    Result<void> CollectShown(Array<Shown>& out) noexcept;
    // 상태와 거르기에 맞춘다. 보일 커브가 그대로면 보이는 행의 값만 맞춘다.
    void Sync() noexcept;
    // 상태의 고른 것을 목록에 보인다.
    void ShowPicked() noexcept;
    void HandlePicked() noexcept;
    void HandleListSelection(ui::SelectionCause cause) noexcept;
    // 목록에서 고른 것을 상태에 넣는다.
    void PickShown() noexcept;
    bool IsShown(Name curve) const noexcept;
    // 고른 커브 가운데 걸러져 숨은 것들을 out에 더한다. 오류: 할당 실패.
    Result<void> CollectHidden(Array<Name>& out) const noexcept;
    bool IsControlHeld() const noexcept;
    // 고른 커브 가운데 보이는 것이 하나면 그것이고, 아니면 빈 이름이다.
    Name OnlySelected() const noexcept;
    // curves가 걸러져 있으면 거르기를 풀고, 마지막 것의 행으로 스크롤한다.
    void Reveal(Span<const Name> curves) noexcept;
    // 고른 커브 가운데 보이는 것들이다(목록 차례). 오류: 할당 실패.
    Result<void> CollectSelected(Array<Name>& out) const noexcept;
    void HandleColumnsChanged() noexcept;
    bool IsEditingName() const noexcept;
    template <class Fn>
    void ForEachRow(Fn&& fn) const noexcept;

    Allocator& allocator_;
    Args args_;
    SharedPtr<ui::HeaderRow> header_;
    SharedPtr<ui::ListView> list_;
    SharedPtr<ui::MenuAnchor> contextMenu_;
    SharedPtr<ui::MenuAnchor> addMenu_;
    SharedPtr<ui::CommandList> commands_;
    // 스킨 메시 편집기의 명령이다.
    SharedPtr<ui::CommandList> meshCommands_;
    PendingRowRename rename_;
    String searchText_;
    // 켠 종류의 비트다.
    uint8 flagFilters_ = 0;
    // 이름마다의 번호다. 창이 사는 동안 늘기만 한다.
    HashMap<Name, uint32> serials_;
    // 보이는 커브들이다(목록 차례).
    Array<Shown> shown_;
    // 문맥 메뉴를 연 자리다(이 요소의 좌표).
    Vec2 menuPoint_{};
    uint32 menuUser_ = 0;
    // 상태에 넣는 중이거나 상태를 따라가는 중이다.
    bool syncing_ = false;
};

} // namespace rocks::editor
