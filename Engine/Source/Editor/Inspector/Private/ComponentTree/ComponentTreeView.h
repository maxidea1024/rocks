#pragma once

#include "ComponentTreeModel.h"
#include "ComponentTreeRowSource.h"

#include <Core/Containers/HashSet.h>
#include <Core/Containers/Span.h>
#include <Core/Delegate.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <EditorFramework/Style/ClassIconCache.h>
#include <UiCore/Element.h>
#include <UiFramework/Controls/SelectionCause.h>
#include <UiFramework/Controls/TextCommitReason.h>

namespace rocks {

class TypeRegistry;
class World;

} // namespace rocks

namespace rocks::ui {

class CommandList;
class Frame;
class MenuAnchor;
class TextShaper;
class TreeView;
class UiTimer;

} // namespace rocks::ui

namespace rocks::editor {

class ComponentTreeHost;
class ComponentTreeRow;

// Inspector의 컴포넌트 트리다(Docs/Design/RocksStrata 47.4절 — UE SSubobjectInstanceEditor). Actor
// 하나의 트리를 보이고, 사용자가 고른 것을 SetOnPicked로 알린다. 편집기 선택은 바꾸지 않는다(고른
// 것을 어디에 쓸지는 InspectorPanel이 정한다 — 잠긴 탭은 선택을 바꾸지 않는다).
//
// - 처음 보는 항목은 펼친다. 사용자가 접은 항목은 다시 지어도 접힌 채다.
// - Actor 행이 고른 것에 들어 있으면 Actor만 알린다. 모두 푸는 일은 무시하고 앞 고름으로
//   되돌린다(47.1절).
// - host가 있으면 이름 바꾸기(F2·고른 항목 다시 누르기), 지우기, 끌어서 부착, 문맥 메뉴, 두 번 눌러
//   viewport 맞추기를 한다(47.6절). 쓰기는 host의 편집 명령이고, 바뀐 결과는 문서 알림으로 다시
//   짓는 Show가 보인다.
//
// 사용 예(InspectorPanel):
//   (void)tree->Initialize();
//   tree->SetOnPicked(ComponentTreeView::PickedHandler::CreateLambda(
//       [this](Span<const ObjectHandle> picked) noexcept { OnTreePicked(picked); }));
//   (void)tree->Show(world, types, actor);
//   tree->SetPicked(components);
//
// 소유 스레드(편집기 UI 스레드) 전용이다.
class ComponentTreeView final : public ui::Element {
    ROCKS_UI_ELEMENT(ComponentTreeView, ui::Element)

public:
    // 고른 컴포넌트 목록이다(트리 순서). 비면 Actor 행을 골랐다.
    using PickedHandler = Delegate<void(Span<const ObjectHandle>)>;

    ComponentTreeView(Allocator& allocator, SharedPtr<ui::TextShaper> shaper) noexcept;
    ~ComponentTreeView() noexcept override;

    // 트리를 만든다. host는 편집하는 곳이다(null이면 고르기만 한다). 한 번만 부른다(AlreadyExists).
    // 오류: 할당 실패.
    Result<void> Initialize(ComponentTreeHost* host = nullptr) noexcept;

    // actor의 트리를 보인다(같은 Actor면 다시 짓는다 — 고름은 남은 항목만 이어진다). types는 클래스
    // 아이콘을 찾는 등록부다(null이면 기본 아이콘). 오류: 모델 짓기 오류 — 행은 비지만 Actor와
    // 고름은 남아 다시 부르면 이어진다.
    Result<void> Show(World& world, TypeRegistry* types, ObjectHandle actor) noexcept;
    void Clear() noexcept;

    // 고른 컴포넌트를 트리에 보인다(알리지 않는다). 비었거나 트리에 있는 것이 없으면 Actor
    // 행이다.
    void SetPicked(Span<const ObjectHandle> components) noexcept;
    void SetOnPicked(PickedHandler&& handler) noexcept;

    // 보이려는 Actor다(짓지 못해 행이 비었어도 그 Actor다 — Clear 뒤에는 null).
    ObjectHandle Actor() const noexcept {
        return actor_;
    }

    // 고른 컴포넌트다(비면 Actor 행). 다음 Show·SetPicked·사용자 고르기까지 유효하다.
    Span<const ObjectHandle> Picked() const noexcept {
        return picked_.View();
    }

    const ComponentTreeModel& Model() const noexcept {
        return model_;
    }

    const SharedPtr<ui::TextShaper>& Shaper() const noexcept {
        return shaper_;
    }

    ui::TreeView* Tree() const noexcept {
        return tree_.Get();
    }

    ui::VectorImageKey ClassIcon(TypeId type) noexcept;

    // component 행의 이름 편집을 다음 프레임에 연다(더한 뒤·메뉴가 닫혀 초점이 돌아온 뒤 — 행은
    // 배치에서 생긴다). 이름을 바꿀 수 없으면 아무것도 하지 않는다.
    void BeginRename(ObjectHandle component, uint32 user) noexcept;
    // component 행이 보이게 다음 프레임에 스크롤한다(복제한 뒤 — 행은 배치에서 생긴다).
    void RevealComponent(ObjectHandle component) noexcept;
    // 고른 것이 이름을 바꿀 수 있는 컴포넌트 하나인지, 지울 것이 있는지다.
    bool CanRename() const noexcept;
    bool CanDelete() const noexcept;
    void DeletePicked() noexcept;
    // 고른 것을 모두 복제할 수 있는지, 고른 것을 복제한다(ComponentTreeHost::DuplicateComponents).
    bool CanDuplicate() const noexcept;
    void DuplicatePicked() noexcept;

    // 행이 부른다(ComponentTreeRow): 고른 항목이 key 하나이고 바꿀 수 있는지, 이름 검사와 확정,
    // 끌기 판정과 놓기.
    bool IsOnlyPicked(uint64 key) const noexcept;
    bool ValidateName(uint64 key, StringView text, Text& error) noexcept;
    void CommitName(uint64 key, StringView shown, StringView text,
                    ui::TextCommitReason reason) noexcept;
    ui::DragOverReply DragOverRow(uint64 key, const ui::DragEvent& event) noexcept;
    bool DropOnRow(uint64 key, const ui::DragEvent& event) noexcept;
    void LeaveRow(const ui::DragEvent& event) noexcept;

    // key의 행이다(보이지 않으면 null — 시험).
    ComponentTreeRow* RowFor(uint64 key) const noexcept;
    // 문맥 메뉴다(host가 없으면 null — 시험).
    ui::MenuAnchor* ContextMenu() const noexcept;

    ui::KeyReply OnKeyEvent(const ui::KeyEvent& key) noexcept override;
    ui::PointerReply OnPointerEvent(const ui::PointerEvent& event) noexcept override;

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;

private:
    void OnTreeSelectionChanged(ui::SelectionCause cause) noexcept;
    // 행만 비운다(Actor와 고름은 남는다).
    void ClearRows() noexcept;
    // 처음 보는 항목을 펼치고 기억을 지금 항목으로 바꾼다.
    void ExpandNewItems() noexcept;
    // 고른 컴포넌트의 접힌 조상을 펼친다(밖에서 온 선택이 숨어 있지 않게).
    void RevealPicked() noexcept;
    // 트리 선택이 이미 picked_ 가운데 보이는 행 그대로인지다.
    bool TreeShowsPicked() const noexcept;
    // picked_를 트리 선택으로 보인다. 접힌 부모 아래의 것은 펼칠 때 다시 보인다.
    void ShowPicked() noexcept;
    // key만 고른다(사용자가 고른 것과 같다 — 오른쪽 누름·고르지 않은 행 끌기).
    void PickOnly(uint64 key) noexcept;

    // 편집 부분이다(ComponentTreeViewEdit.cpp·ComponentTreeViewDrag.cpp).
    Result<void> BuildEditing() noexcept;
    Result<void> MapCommands() noexcept;
    Result<SharedPtr<ui::Element>> MakeContextMenu() noexcept;
    bool CanStep(bool undo) const noexcept;
    void Step(bool undo) noexcept;
    uint32 CommandUser() const noexcept;
    // 고른 컴포넌트가 있을 때 chord가 트리의 복제·삭제·이름 바꾸기 키인지다. 지금 꺼져 있어도 레벨
    // viewport로 넘기지 않는다(잠긴 탭에서는 편집기 선택이 다른 것이다).
    bool KeepsKey(const ui::KeyChord& chord) const noexcept;
    // 행을 찾는다(없으면 0).
    uint64 RowKeyAt(Vec2 window) const noexcept;
    // component 행이 생기기를 기다리기 시작한다. rename이면 이름 편집을 연다.
    void StartPendingRow(ObjectHandle component, bool rename, uint32 user) noexcept;
    void RunPendingRename() noexcept;
    void StopPendingRename() noexcept;
    ui::PointerReply BeginDrag(uint64 key) noexcept;

    Allocator& allocator_;
    SharedPtr<ui::TextShaper> shaper_;
    ComponentTreeModel model_;
    ComponentTreeRowSource source_;
    ClassIconCache icons_;
    TypeRegistry* types_ = nullptr;
    ObjectHandle actor_{};
    SharedPtr<ui::TreeView> tree_;
    SharedPtr<ui::Frame> back_;
    PickedHandler pickedHandler_;
    ComponentTreeHost* host_ = nullptr;
    // Generic 명령 목록이다(Duplicate·Delete·Rename — 셸 명령이 없으면 비었다).
    SharedPtr<ui::CommandList> commands_;
    SharedPtr<ui::MenuAnchor> contextMenu_;
    // 이름 편집을 열 컴포넌트와 기다린 프레임 수다.
    Optional<ObjectHandle> pendingRename_;
    // 참이면 이름 편집을 열고, 거짓이면 스크롤만 한다.
    bool pendingRenameOpens_ = false;
    uint32 pendingRenameUser_ = 0;
    uint32 pendingRenameFrames_ = 0;
    SharedPtr<ui::UiTimer> frameTimer_;
    // 지금 고른 컴포넌트다(비면 Actor 행).
    Array<ObjectHandle> picked_;
    // 펼침을 이미 정한 항목 키다.
    HashSet<uint64> known_;
    // 코드가 트리 선택을 바꾸는 중이다(알리지 않는다).
    bool syncing_ = false;
};

} // namespace rocks::editor
