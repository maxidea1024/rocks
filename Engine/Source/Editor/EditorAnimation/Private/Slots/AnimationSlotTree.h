#pragma once

#include "AnimationSlotTreeItem.h"

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Delegate.h>
#include <Core/Math/Vector2.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Localization/Text.h>
#include <UiCore/DragOverReply.h>
#include <UiCore/Element.h>
#include <UiFramework/Lists/TableRowSource.h>
#include <UiFramework/Popups/MenuAnchor.h>

namespace rocks {

class EditorPackageSet;

} // namespace rocks

namespace rocks::ui {

class ListView;
class TextShaper;
struct DragEvent;

} // namespace rocks::ui

namespace rocks::editor {

class AnimationSlotEdits;

// Slot Manager의 그룹과 슬롯을 보이는 나무다(Docs/Design/AnimationComposition 13.17.6절 — UE
// SSkeletonSlotNames의 나무). 그룹은 늘 펼쳐 있어 줄을 들여 쓴 목록으로 보인다. 하나만 고를 수
// 있다. 슬롯을 다른 그룹이나 그 그룹의 슬롯에 끌어 놓으면 옮기라고 알린다. 고치는 것과 묻는 것은
// 쓰는 쪽의 일이다. UI 스레드 전용이다.
//
// 사용 예:
//   auto tree = SharedPtr<AnimationSlotTree>::TryMake(allocator, allocator, shaper);
//   (void)tree.Value()->Initialize({.edits = &edits, .packages = &packages, ...});
//   tree.Value()->Refresh();             // 초안이 바뀔 때마다
//   tree.Value()->SelectName(name, false);   // 새로 만든 슬롯을 고른다
class AnimationSlotTree final : public ui::Element, public ui::TableRowSource {
    ROCKS_UI_ELEMENT(AnimationSlotTree, ui::Element)

public:
    struct Args {
        // Release까지 산다.
        AnimationSlotEdits* edits = nullptr;
        // 이름의 글을 읽는다.
        EditorPackageSet* packages = nullptr;
        // 메뉴나 이름 칸의 내용이다. OpenPopup이 부른다.
        ui::MenuAnchor::MenuFactory makeMenu{};
        // 오른쪽 단추를 놓았다. 그 줄은 이미 골랐고, 빈 곳이면 고른 것이 없다. 자리는 이 요소의
        // 좌표다.
        Delegate<void(Vec2, uint32)> onContextMenu{};
        // 슬롯을 그룹에 놓았다. 둘 다 지금 초안에 있는 것이다.
        Delegate<void(const AnimationSlotTreeItem&, const AnimationSlotTreeItem&)> onMoved{};
    };

    AnimationSlotTree(Allocator& allocator, SharedPtr<ui::TextShaper> shaper) noexcept;
    ~AnimationSlotTree() noexcept override;

    // 오류: 두 번 AlreadyExists, 재료가 모자람 InvalidArgument, 부품과 할당의 오류.
    Result<void> Initialize(Args&& args) noexcept;
    // 메뉴를 닫고 줄과 함수를 놓는다. 요소는 탭이 더 쥘 수 있다.
    void Release() noexcept;

    // edits의 초안을 다시 보인다. 고른 것은 이름으로 되살린다. 실패하면 앞의 줄을 둔다.
    Result<void> Refresh() noexcept;
    // 이름에 text가 든 줄만 보인다. 그룹의 이름이 맞으면 그 슬롯을 모두 보이고, 슬롯이 맞으면 그
    // 그룹도 보인다. 고른 것이 가려지면 고른 것이 없다.
    Result<void> SetFilter(StringView text) noexcept;

    bool IsFiltered() const noexcept {
        return !filter_.IsEmpty();
    }

    // 고른 줄이다. 없으면 null이다. 다음 Refresh나 SetFilter까지 쓴다.
    const AnimationSlotTreeItem* Selected() const noexcept;
    // 그 이름의 첫 줄을 고르고 보이게 한다. 보이지 않는 이름이면 거짓이고 고른 것은 그대로다.
    bool SelectName(Name name, bool isGroup) noexcept;

    // 메뉴를 local 자리에 연다. makeMenu가 내용을 준다.
    Result<void> OpenPopup(Vec2 local, uint32 user) noexcept;
    // 고른 줄의 아래다. 고른 것이 없거나 화면 밖이면 왼쪽 위다. 명령이 여는 이름 칸의 자리다.
    Vec2 SelectedPlace() const noexcept;

    ui::MenuAnchor* Menu() const noexcept {
        return menu_.Get();
    }

    ui::ListView* List() const noexcept {
        return list_.Get();
    }

    Span<const AnimationSlotTreeItem> Rows() const noexcept {
        return rows_.View();
    }

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;
    ui::PointerReply OnPointerEvent(const ui::PointerEvent& event) noexcept override;
    Result<void> OnPaintOverlay(ui::PaintList& list, int32 layer) const noexcept override;
    ui::DragOverReply OnDragOver(const ui::DragEvent& event) noexcept override;
    void OnDragLeave(const ui::DragEvent& event) noexcept override;
    bool OnDrop(const ui::DragEvent& event) noexcept override;

    // ---- ui::TableRowSource ----

    uint32 RootCount() const noexcept override;
    uint64 RootKey(uint32 index) const noexcept override;
    Result<SharedPtr<ui::Element>> CreateRow(Allocator& allocator) noexcept override;
    Result<void> BindRow(ui::Element& row, ui::TableItem item) noexcept override;

private:
    // 초안과 text에서 보일 줄을 out에 만든다.
    Result<void> MakeRows(StringView text, Array<AnimationSlotTreeItem>& out) const noexcept;
    // 줄을 바꾸고 고른 것을 되살린다.
    void ShowRows(Array<AnimationSlotTreeItem>&& rows) noexcept;
    const AnimationSlotTreeItem* FindRow(uint64 key) const noexcept;
    // window 아래의 줄이다. 빈 곳이면 null이다.
    const AnimationSlotTreeItem* RowAt(Vec2 window) const noexcept;
    void Select(const AnimationSlotTreeItem* row) noexcept;
    Text NameText(Name name) const noexcept;

    ui::PointerReply BeginDrag(uint64 key) noexcept;
    // 끌어 온 슬롯이 갈 그룹의 줄이다. 받을 수 없으면 null이고 reason에 까닭을 쓴다. 까닭이 없으면
    // 이 나무의 끌기가 아니거나 빈 곳이다.
    const AnimationSlotTreeItem* DropGroup(const ui::DragEvent& event, Text& reason) const noexcept;
    void SetDropGroup(const AnimationSlotTreeItem* group) noexcept;

    Allocator& allocator_;
    SharedPtr<ui::TextShaper> shaper_;
    Args args_{};
    Array<AnimationSlotTreeItem> rows_;
    String filter_;
    SharedPtr<ui::ListView> list_;
    SharedPtr<ui::MenuAnchor> menu_;
    // 끌어 온 슬롯이 갈 그룹의 자리다. 그 그룹의 줄들을 둘러 보인다.
    Optional<uint32> dropGroup_;
};

} // namespace rocks::editor
