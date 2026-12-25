#pragma once

#include "../SoundGraphEditing.h"
#include "SoundGraphMembersModel.h"
#include "SoundGraphMembersRowSource.h"

#include <Core/Delegate.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Move.h>
#include <Core/Result.h>
#include <GraphView/GraphViewModelListener.h>
#include <Localization/Text.h>
#include <NodeGraph/GraphCommand.h>
#include <Object/AssetId.h>
#include <SoundGraphTools/SoundGraphMemberEdits.h>
#include <UiCore/DragOverReply.h>
#include <UiCore/Element.h>
#include <UiFramework/Application/Platform.h>
#include <UiFramework/Controls/SelectionCause.h>

namespace rocks {

class EditorPackageSet;

} // namespace rocks

namespace rocks::soundgraph {

class SoundGraphNodeRegistry;

} // namespace rocks::soundgraph

namespace rocks::ui {

class BindingManager;
class CommandList;
class CommandSet;
class MenuAnchor;
class MenuBuilder;
class TextShaper;
class TreeView;
struct DragEvent;

} // namespace rocks::ui

namespace rocks::editor {

class GraphCanvas;
class GraphSessionModel;
class SoundGraphMemberDragOperation;
class SoundGraphMemberRow;
struct GraphDropSpot;

// Members 탭의 재료다. 포인터가 가리키는 것은 Stop까지 산다.
struct SoundGraphMembersArgs {
    EditorPackageSet* packages = nullptr;
    const soundgraph::SoundGraphNodeRegistry* nodes = nullptr;
    SharedPtr<GraphSessionModel> model;
    SharedPtr<GraphCanvas> canvas;
    AssetId asset{};
    // SoundGraphPatch의 문서인지다.
    bool patch = false;
    // 공용 편집 명령 셋(Rename·Delete·Copy …)과 단축키다.
    const ui::CommandSet* generic = nullptr;
    const ui::BindingManager* bindings = nullptr;
    // 이름 칸의 클립보드다.
    ui::Platform platform{};
};

// SoundGraph 편집기의 Members 탭이다(Docs/Design/AudioSystem 3.60a.7절 — UE MetaSound Members 탭).
// 문서의 입력·값 출력·변수를 구역마다 보이고, 만들고 이름을 바꾸고 지우고, 그래프에 끌어 놓게 한다.
// 그래프가 바뀌면 다음 Update에 한 번 다시 채운다. 멤버를 고르면 그래프 선택을 비우고, 그래프에서
// 노드를 고르면 멤버 선택을 푼다.
//
// 사용 예(창):
//   auto members = SharedPtr<SoundGraphMembersView>::TryMake(allocator, allocator, shaper);
//   if (auto started = members.Value()->Start({.model = model, .canvas = canvas, ...}); !started) {
//       return started;
//   }
//   members.Value()->Update();   // 프레임마다
//   members.Value()->Stop();     // 창을 닫을 때(요소는 탭이 더 오래 쥔다)
//
// UI 스레드 전용이다.
class SoundGraphMembersView final : public ui::Element, private GraphViewModelListener {
    ROCKS_UI_ELEMENT(SoundGraphMembersView, ui::Element)

public:
    SoundGraphMembersView(Allocator& allocator, SharedPtr<ui::TextShaper> shaper) noexcept;
    ~SoundGraphMembersView() noexcept override;

    // 목록을 만들고 그래프를 구독한다. 오류: 재료가 모자람
    // InvalidArgument, 두 번 AlreadyExists, 할당 실패.
    Result<void> Start(const SoundGraphMembersArgs& args) noexcept;
    // 구독과 재료를 놓는다. 그 뒤 조작은 아무것도 하지 않는다.
    void Stop() noexcept;

    // 밀린 다시 채우기와 이름 편집 열기를 한다.
    void Update() noexcept;
    bool NeedsUpdate() const noexcept;
    // 그래프 선택이 바뀌었다(캔버스 알림).
    void OnGraphSelectionChanged() noexcept;

    // 편집할 수 있는지다(읽기 전용이 아님).
    bool CanEdit() const noexcept;
    // 화면에 보일 멤버 이름이다. 빈 이름은 "(Unnamed)"다.
    static Text DisplayName(StringView name) noexcept;
    const soundgraph::SoundGraphCatalog& Catalog() const noexcept;

    const SoundGraphMembersModel& Model() const noexcept {
        return model_;
    }

    const SharedPtr<ui::TextShaper>& Shaper() const noexcept {
        return shaper_;
    }

    const ui::Platform& ClipboardPlatform() const noexcept {
        return args_.platform;
    }

    ui::TreeView* Tree() const noexcept {
        return tree_.Get();
    }

    const ui::CommandList* Commands() const noexcept {
        return commands_.Get();
    }

    ui::MenuAnchor* ContextMenu() const noexcept {
        return menu_.Get();
    }

    // 고른 멤버나 그 노드가 바뀌었을 수 있을 때마다 부른다(원인을 가리지 않는다 — 고르기, 풀기,
    // 다시 채우기). 부른 쪽이 앞의 것과 견준다. Stop이 뗀다.
    void SetOnSelectionChanged(Delegate<void()>&& handler) noexcept {
        onSelectionChanged_ = Move(handler);
    }

    // 고른 멤버의 키다(없으면 NoSoundGraphMemberKey).
    uint64 SelectedKey() const noexcept;
    // 멤버를 고른다. 그래프 선택은 비운다.
    void SelectMember(uint64 key) noexcept;
    // 보이는 멤버 줄이다(시험·이름 편집).
    SoundGraphMemberRow* RowFor(uint64 key) const noexcept;
    uint32 CommandUser() const noexcept;

    void ToggleSection(uint64 key) noexcept;
    // kind의 새 Float 멤버를 보기 가운데에 만들고 이름 편집을 연다.
    void AddMember(soundgraph::SoundGraphMemberKind kind, uint32 user) noexcept;
    bool VerifyName(uint64 key, StringView text, Text& error) noexcept;
    void CommitName(uint64 key, StringView text) noexcept;
    // node의 멤버를 보이고 이름 편집을 연다(핀 올리기 뒤). 고른 것은 바꾸지 않는다.
    void RenameMemberOf(Guid node, uint32 user) noexcept;
    // 멤버의 노드를 모두 고르고 보인다.
    void ShowMember(uint64 key) noexcept;
    // 구역에서 간선이 하나도 없는 멤버를 지운다.
    void RemoveUnused(soundgraph::SoundGraphMemberKind kind) noexcept;
    bool HasUnused(soundgraph::SoundGraphMemberKind kind) const noexcept;

    // 캔버스에 끌어 놓은 멤버를 받는다(창의 GraphDropHandler가 부른다). 멤버 끌기가 아니면
    // Unhandled와 거짓이다.
    ui::DragOverReply JudgeDrop(const GraphDropSpot& spot, const ui::DragEvent& event) noexcept;
    void LeaveDrop(const ui::DragEvent& event) noexcept;
    bool DropMember(const GraphDropSpot& spot, const ui::DragEvent& event) noexcept;

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;
    ui::KeyReply OnKeyEvent(const ui::KeyEvent& key) noexcept override;
    ui::PointerReply OnPointerEvent(const ui::PointerEvent& event) noexcept override;

private:
    void OnModelChanged(const nodegraph::GraphChangeBatch& batch, bool own) noexcept override;
    void OnModelClosed() noexcept override;

    Result<void> BuildTree() noexcept;
    Result<void> BuildCommands() noexcept;
    void Rebuild() noexcept;
    // 편집하기 전에 밀린 변경을 목록에 반영한다.
    void RebuildIfPending() noexcept;
    // 이름 편집이 열린 줄이 있는지다.
    bool IsRenaming() const noexcept;
    void OnTreeSelectionChanged(ui::SelectionCause cause) noexcept;
    void SelectSilently(uint64 key) noexcept;
    void NotifySelection() const noexcept;
    void BeginRename(uint64 key, uint32 user) noexcept;
    void RenameSelected() noexcept;
    void DuplicateSelected() noexcept;
    bool CopySelected() noexcept;
    // 고른 멤버를 지우고 이웃 멤버를 고른다.
    bool RemoveSelected(StringView action, const Text& title) noexcept;
    void DeleteSelected() noexcept;
    void CutSelected() noexcept;
    void PasteMembers() noexcept;
    Result<SharedPtr<ui::Element>> MakeMenu() noexcept;
    // 창 좌표 아래의 줄 키다(빈 곳이면 NoSoundGraphMemberKey).
    uint64 RowKeyAt(Vec2 window) const noexcept;
    ui::PointerReply BeginMemberDrag(uint64 key) noexcept;

    SoundGraphEditTarget EditTarget() const noexcept;
    // build의 편집 하나를 실행하고 목록을 다시 채운다(EditSoundGraph). 읽기 전용이면 거짓이다.
    bool Edit(StringView action, const Text& title, SoundGraphEditBuilder&& build) noexcept;
    // 새 노드를 둘 자리다. 보기 가운데부터 다른 노드와 겹치지 않는 자리를 찾는다. 보이는 자리가 꽉
    // 찼으면 가운데에서 조금씩 비킨다.
    soundgraph::SoundGraphMemberSpot
    CenterSpot(const nodegraph::GraphDocumentLayout& layout) const noexcept;
    Vec2 ViewCenter() const noexcept;
    // nodes를 고르고 보인다. 보고 있는 그래프의 노드가 있으면 그 그래프에 머문다.
    void ShowNodes(Span<const soundgraph::SoundGraphMemberNode> nodes) noexcept;
    void RevealMember(uint64 key) noexcept;

    // member의 role 노드를 spot에 놓고 고른다.
    bool PlaceMember(const soundgraph::SoundGraphMemberNode& member,
                     soundgraph::SoundDocumentRole role, const GraphDropSpot& spot) noexcept;

    Allocator& allocator_;
    SharedPtr<ui::TextShaper> shaper_;
    SoundGraphMembersArgs args_{};
    SoundGraphMembersModel model_;
    SoundGraphMembersRowSource source_;
    SharedPtr<ui::TreeView> tree_;
    SharedPtr<ui::MenuAnchor> menu_;
    SharedPtr<ui::CommandList> commands_;
    Delegate<void()> onSelectionChanged_{};
    // 문맥 메뉴를 연 줄이다.
    uint64 menuKey_ = NoSoundGraphMemberKey;
    // 줄이 생기면 이름 편집을 열 멤버다.
    uint64 renameKey_ = NoSoundGraphMemberKey;
    uint32 renameUser_ = 0;
    uint32 renameFrames_ = 0;
    bool started_ = false;
    bool rebuildPending_ = false;
    bool shownEditable_ = false;
    // 이 보기가 고르거나 그래프로 옮기는 중이다(서로의 선택을 풀지 않는다).
    bool syncing_ = false;
};

} // namespace rocks::editor
