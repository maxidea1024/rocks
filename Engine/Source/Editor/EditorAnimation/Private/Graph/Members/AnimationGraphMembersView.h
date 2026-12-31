#pragma once

#include "../AnimationGraphQuestion.h"
#include "AnimationGraphMemberChange.h"
#include "AnimationGraphMembersModel.h"
#include "AnimationGraphMembersRowSource.h"

#include <Base/Guid.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashSet.h>
#include <Core/Containers/Span.h>
#include <Core/Delegate.h>
#include <Core/Math/Vector2.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <GraphView/GraphSessionModel.h>
#include <GraphView/GraphViewModelListener.h>
#include <Localization/Loc.h>
#include <Localization/Text.h>
#include <NodeGraph/NodeNameCheck.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>
#include <UiCore/DragOverReply.h>
#include <UiCore/Element.h>
#include <UiFramework/Application/Platform.h>
#include <UiFramework/Controls/SelectionCause.h>

namespace rocks {

class AnimationDocumentNodeRegistry;
class AnimationGraphCatalog;
class EditorPackageSet;

} // namespace rocks

namespace rocks::ui {

class ActionButton;
class BindingManager;
class CommandList;
class CommandSet;
class MenuAnchor;
class MenuBuilder;
class SearchBox;
class StackPanel;
class TextShaper;
class TreeView;
struct DragEvent;

} // namespace rocks::ui

namespace rocks::editor {

class AnimationGraphLive;
class AnimationGraphMemberDragOperation;
class AnimationGraphMemberRow;
class AnimationGraphSignatures;
class EditCommands;
class GraphCanvas;
class GraphCommands;
struct GraphActiveCanvas;
struct GraphDropSpot;

// Members 탭의 재료다. 포인터가 가리키는 것은 Stop까지 산다.
struct AnimationGraphMembersArgs {
    EditorPackageSet* packages = nullptr;
    const AnimationDocumentNodeRegistry* nodes = nullptr;
    EditCommands* edits = nullptr;
    GraphCommands* graphs = nullptr;
    // 열린 창들의 적용한 서명이다. 적용한 때를 안다.
    const AnimationGraphSignatures* signatures = nullptr;
    SharedPtr<GraphSessionModel> model;
    // 활성 캔버스와 그 이동이다. 선택과 붙여넣기는 이 캔버스에 한다.
    SharedPtr<GraphActiveCanvas> active;
    // 도는 그래프의 줄을 강조한다. 없으면 강조하지 않는다.
    const AnimationGraphLive* live = nullptr;
    AssetId asset{};
    ObjectHandle object{};
    // 공용 편집 명령 셋(Rename, Delete, Copy 등)과 단축키다.
    const ui::CommandSet* generic = nullptr;
    const ui::BindingManager* bindings = nullptr;
    // 창 알림을 띄운다. 글과 보조 글(없으면 빈 Text)이다.
    Delegate<void(Text&&, Text&&)> notify{};
    // 노드들을 Find Results 탭에 보인다.
    Delegate<void(Span<const Guid>)> showReferences{};
    // 그래프를 보일 캔버스를 고른다(GraphTabs::Reveal). 꼭 있어야 한다.
    Delegate<SharedPtr<GraphCanvas>(Guid)> reveal{};
    // 두 번 누른 그래프를 연다. Shift를 누르고 있었으면 inNewTab이 참이다(GraphTabs::Open). 꼭
    // 있어야 한다.
    Delegate<bool(Guid graph, bool inNewTab)> openGraph{};
};

// 애니메이션 그래프 편집기의 Members 탭이다(Docs/Design/AnimationGraph 24.7절). 그래프의 나무,
// 파라미터, 입력 pose, 레이어를 묶음 넷으로 보이고, 만들고 이름과 순서를 바꾸고 지우고, 파라미터를
// 그래프에 끌어 놓게 한다. 문서가 바뀌면 다음 Update에 한 번 다시 채운다. 다른 그래프가 이 그래프를
// 부르면 이름을 바꾸거나 지우기 전에 묻는다.
//
// 사용 예(창):
//   auto members = SharedPtr<AnimationGraphMembersView>::TryMake(allocator, allocator, shaper);
//   if (auto started = members.Value()->Start({.model = model, .active = tabs.Active(), ...});
//   !started) {
//       return started;
//   }
//   members.Value()->Update();   // 프레임마다
//   members.Value()->Stop();     // 창을 닫을 때. 요소는 탭이 더 오래 쥔다
//
// UI 스레드 전용이다.
class AnimationGraphMembersView final : public ui::Element, private GraphViewModelListener {
    ROCKS_UI_ELEMENT(AnimationGraphMembersView, ui::Element)

public:
    // 시험이 대화상자 대신 물음을 받는다.
    using QuestionHook =
        Delegate<void(AnimationGraphQuestionKind, const Text&, AnimationGraphQuestion::Answer&&)>;

    AnimationGraphMembersView(Allocator& allocator, SharedPtr<ui::TextShaper> shaper) noexcept;
    ~AnimationGraphMembersView() noexcept override;

    // 목록을 만들고 그래프를 구독한다. 오류: 재료가 모자람 InvalidArgument, 두 번 AlreadyExists,
    // 할당 실패.
    Result<void> Start(AnimationGraphMembersArgs&& args) noexcept;
    // 구독과 재료를 놓고 떠 있는 물음을 닫는다. 그 뒤 조작은 아무것도 하지 않는다.
    void Stop() noexcept;

    // 밀린 다시 채우기, 이름 칸 열기, 묻기를 한다.
    void Update() noexcept;
    bool NeedsUpdate() const noexcept;
    // 그래프 선택이 바뀌었다(캔버스 알림).
    void OnGraphSelectionChanged() noexcept;
    // 주 그래프의 줄에 보일 이름이다.
    void SetAssetName(StringView name) noexcept;
    void SetQuestionHook(QuestionHook&& hook) noexcept;

    bool CanEdit() const noexcept;
    // 화면에 보일 이름이다. 빈 이름은 "(Unnamed)"다.
    static Text DisplayName(StringView name) noexcept;
    const AnimationGraphCatalog& Catalog() const noexcept;
    // 캔버스의 클립보드다. 정하지 않은 함수는 OS의 것이다.
    ui::Platform ClipboardPlatform() const noexcept;

    const AnimationGraphMembersModel& Model() const noexcept {
        return model_;
    }

    const SharedPtr<ui::TextShaper>& Shaper() const noexcept {
        return shaper_;
    }

    ui::TreeView* Tree() const noexcept {
        return tree_.Get();
    }

    ui::SearchBox* Search() const noexcept {
        return search_.Get();
    }

    ui::ActionButton* AddButton() const noexcept {
        return add_.Get();
    }

    const ui::CommandList* Commands() const noexcept {
        return commands_.Get();
    }

    ui::MenuAnchor* ContextMenu() const noexcept {
        return menu_.Get();
    }

    // 고른 멤버의 키다. 없거나 검색에 가려졌으면 NoAnimationGraphMemberKey다.
    uint64 SelectedKey() const noexcept;
    // 멤버를 고르고 보인다. 그래프 선택은 비운다. 보이지 않는 멤버면 아무 일도 하지 않는다.
    void SelectMember(uint64 key) noexcept;
    // key가 지금 도는 그래프인지다: 그 그래프를 가진 노드가 돈다. 주 그래프면 도는 상태를 보이고
    // 있는 동안이다.
    bool IsRunning(uint64 key) const noexcept;
    // 화면에 있는 줄이다. 없으면 null이다.
    AnimationGraphMemberRow* RowFor(uint64 key) const noexcept;
    uint32 CommandUser() const noexcept;
    void ToggleSection(uint64 key) noexcept;
    // 이름에 text가 든 멤버만 보인다. 비면 앞의 펼침으로 돌아간다.
    void ApplyFilter(StringView text) noexcept;

    // 새 Float 파라미터를 고른 파라미터의 뒤(없으면 끝)에 넣고 이름 칸을 연다.
    void AddParameter(uint32 user) noexcept;
    // 주 그래프에 입력 pose를 만들고 이름 칸을 연다. 다른 그래프를 보고 있으면 주 그래프로 간다.
    void AddInputPose(uint32 user) noexcept;
    bool VerifyName(uint64 key, StringView text, Text& error) noexcept;
    // 이름을 바꾼다. 부르는 그래프가 있으면 다음 Update가 먼저 묻는다.
    void CommitName(uint64 key, StringView text) noexcept;
    // 파라미터의 타입을 바꾼다. 읽는 노드도 새 타입의 노드가 된다. 끊기는 선이나 부르는 그래프가
    // 있으면 다음 Update가 먼저 묻는다.
    void CommitType(uint64 key, AnimationValueType type) noexcept;
    // 그래프면 그 그래프로, 입력 pose와 레이어면 그 노드로 간다. 파라미터면 이름 칸을 연다.
    void Activate(uint64 key, uint32 user) noexcept;
    // 파라미터를 읽는 노드를 Find Results에 보인다. 없으면 알린다.
    void FindReferences(uint64 key) noexcept;

    // 끌어 온 파라미터를 target 줄의 위나 아래로 옮길 수 있는지다. 줄이 부른다.
    ui::DragOverReply JudgeMove(const ui::DragEvent& event, uint64 target, bool below) noexcept;
    bool DropMove(const ui::DragEvent& event, uint64 target, bool below) noexcept;
    // 캔버스에 끌어 놓은 파라미터를 받는다(창의 GraphDropHandler). 이 탭의 끌기가 아니면
    // Unhandled와 거짓이다.
    ui::DragOverReply JudgeDrop(const GraphDropSpot& spot, const ui::DragEvent& event) noexcept;
    // canvas는 놓은 캔버스다. 놓은 노드를 거기서 고른다.
    bool DropMember(GraphCanvas& canvas, const GraphDropSpot& spot,
                    const ui::DragEvent& event) noexcept;
    void LeaveDrop(const ui::DragEvent& event) noexcept;

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;
    ui::KeyReply OnKeyEvent(const ui::KeyEvent& key) noexcept override;
    ui::PointerReply OnPointerEvent(const ui::PointerEvent& event) noexcept override;

private:
    // 문서와 파라미터를 읽어 편집 하나를 만든다.
    using EditBuilder =
        Delegate<Result<void>(const AnimationGraphMembersRead&, AnimationGraphMemberChange&)>;
    // 넣을 파라미터를 만든다.
    using ParameterMaker =
        Delegate<Result<AnimationGraphParameter>(const AnimationGraphMembersRead&)>;

    // 물어야 할 수 있는 편집이다.
    enum class RequestKind : uint8 {
        None,
        Rename,
        Delete,
        Cut,
        Retype
    };

    struct Request {
        explicit Request(Allocator& allocator) noexcept : name(allocator) {
        }

        RequestKind kind = RequestKind::None;
        uint64 key = NoAnimationGraphMemberKey;
        // Rename의 새 이름이다.
        String name;
        // Retype의 새 타입이다.
        AnimationValueType type = AnimationValueType::Float;
        Text question;
        // 물음이 아직 뜨지 않았다.
        bool waits = false;
    };

    void OnModelChanged(const nodegraph::GraphChangeBatch& batch, bool own) noexcept override;
    void OnModelClosed() noexcept override;

    // 활성 캔버스다. 시작한 뒤에는 늘 있다.
    SharedPtr<GraphCanvas> Canvas() const noexcept;

    // ---- 목록(AnimationGraphMembersView.cpp) ----
    Result<void> BuildLayout() noexcept;
    Result<void> BuildTree() noexcept;
    Result<void> BuildSearch() noexcept;
    void Rebuild() noexcept;
    // 문서가 목록보다 새것이면 지금 다시 채운다. 편집과 놓기는 먼저 부른다.
    void SyncRows() noexcept;
    bool IsStale() const noexcept;
    // 끄는 중이거나 이름을 고치는 중이면 다시 채우기를 미룬다.
    bool MustWait() const noexcept;
    bool IsRenaming() const noexcept;
    // 도는 그래프의 줄을 강조한다.
    void ShowRunning() noexcept;
    void OnTreeSelectionChanged(ui::SelectionCause cause) noexcept;
    void SelectSilently(uint64 key) noexcept;
    void RevealMember(uint64 key) noexcept;
    // 새로 만든 줄을 고른다. 검색에 가려졌으면 검색어를 지운다.
    void ShowNew(uint64 key) noexcept;
    void ClearSearch() noexcept;
    void OpenPendingName() noexcept;
    void BeginRename(uint64 key, uint32 user) noexcept;
    // 창 좌표 아래의 줄 키다. 빈 곳이면 NoAnimationGraphMemberKey다.
    uint64 RowKeyAt(Vec2 window) const noexcept;

    // ---- 편집(AnimationGraphMembersViewEdit.cpp) ----
    AnimationGraphMemberTarget Target() const noexcept;
    // build의 편집 하나를 실행하고 목록을 다시 채운다. 하지 못했으면 알리고 거짓이다.
    bool Edit(const TextLiteral& title, const EditBuilder& build) noexcept;
    // 새 파라미터의 키다. 넣지 못했으면 NoAnimationGraphMemberKey다.
    uint64 InsertParameter(const TextLiteral& title, const ParameterMaker& make) noexcept;
    // member의 이름을 text로 바꾸는 편집을 change에 만든다.
    static Result<nodegraph::NodeNameCheck>
    BuildRename(const AnimationGraphMembersRead& members, const AnimationGraphMember& member,
                StringView text, AnimationGraphMemberChange& change) noexcept;
    static Text NameProblem(AnimationGraphMemberKind kind,
                            const nodegraph::NodeNameCheck& check) noexcept;
    void Rename(uint64 key, StringView text) noexcept;
    void Remove(uint64 key, const TextLiteral& title) noexcept;
    void Retype(uint64 key, AnimationValueType type) noexcept;
    bool Copy(uint64 key) noexcept;
    void Duplicate(uint64 key) noexcept;
    void Paste() noexcept;
    bool CanPaste() const noexcept;
    // 클립보드에 파라미터의 글이 있으면 out에 쓰고 참이다.
    bool ReadClip(String& out) const noexcept;
    void ShowNode(const AnimationGraphMemberNode& place) noexcept;
    void Notify(Text&& text, Text&& detail = Text()) const noexcept;
    void NotifyFailed(ErrorCode error) const noexcept;

    // ---- 묻기(AnimationGraphMembersViewAsk.cpp) ----
    // 묻지 않아도 되면 바로 하고, 아니면 다음 Update에 묻는다.
    void RequestEdit(RequestKind kind, uint64 key, StringView name = {},
                     AnimationValueType type = AnimationValueType::Float) noexcept;
    void Perform(RequestKind kind, uint64 key, StringView name, AnimationValueType type) noexcept;
    // 물을 글이다. 묻지 않아도 되면 비었다.
    Text QuestionFor(RequestKind kind, const AnimationGraphMember& member, StringView name,
                     AnimationValueType type) noexcept;
    // 파라미터의 타입을 바꾸면 읽는 노드에서 끊기는 선을 묻는 까닭이다. 없으면 비었다.
    Text RetypeReason(const AnimationGraphMember& member, AnimationValueType type) noexcept;
    void AskPending() noexcept;
    void OnAnswer(ui::AppReturnType answer) noexcept;
    // 이 창에서 만들고 아직 저장하거나 적용하지 않은 멤버다. 다른 그래프는 아직 볼 수 없다.
    bool IsFresh(uint64 key) noexcept;
    void MarkFresh(uint64 key) noexcept;
    // 저장했거나 적용했으면 새 멤버의 기록을 비운다.
    void SyncFresh() noexcept;

    // ---- 명령과 메뉴(AnimationGraphMembersViewMenu.cpp) ----
    Result<void> BuildCommands() noexcept;
    const AnimationGraphMember* SelectedMember() const noexcept;
    void RunRename() noexcept;
    void RunDelete() noexcept;
    void RunCut() noexcept;
    void RunCopy() noexcept;
    void RunDuplicate() noexcept;
    bool CanRename() const noexcept;
    bool CanDelete() const noexcept;
    bool CanCut() const noexcept;
    bool CanCopy() const noexcept;
    bool CanDuplicate() const noexcept;
    void AddCreateEntries(ui::MenuBuilder& menu) noexcept;
    Result<SharedPtr<ui::Element>> MakeAddMenu() noexcept;
    Result<SharedPtr<ui::Element>> MakeContextMenu() noexcept;

    // ---- 끌어 놓기(AnimationGraphMembersViewDrag.cpp) ----
    ui::PointerReply BeginMemberDrag(uint64 key) noexcept;
    // 옮긴 뒤의 번호다. 옮길 수 없거나 자리가 그대로면 값이 없다.
    Optional<usize> MoveTarget(const AnimationGraphMemberDragOperation& drag, uint64 target,
                               bool below) const noexcept;
    // 끌어 온 파라미터다. 다른 에셋의 것이거나 사라졌으면 null이다.
    const AnimationGraphMember*
    DraggedParameter(const AnimationGraphMemberDragOperation& drag) const noexcept;
    bool CanPlace(const AnimationGraphMember& parameter, Guid graph) noexcept;

    Allocator& allocator_;
    SharedPtr<ui::TextShaper> shaper_;
    AnimationGraphMembersArgs args_{};
    AnimationGraphMembersModel model_;
    AnimationGraphMembersRowSource source_;
    String assetName_;
    SharedPtr<ui::StackPanel> column_;
    SharedPtr<ui::ActionButton> add_;
    SharedPtr<ui::SearchBox> search_;
    SharedPtr<ui::TreeView> tree_;
    SharedPtr<ui::MenuAnchor> menu_;
    SharedPtr<ui::CommandList> commands_;
    AnimationGraphQuestion question_;
    QuestionHook hook_;
    Request request_;
    // 검색을 시작하기 전에 펼쳐 있던 줄이다.
    Array<uint64> expandedBefore_;
    HashSet<uint64> fresh_;
    // fresh_를 마지막으로 비운 때의 저장 수와 적용한 서명의 번호다.
    uint64 freshSaves_ = 0;
    uint64 freshSignature_ = 0;
    // 마지막으로 읽은 패키지의 편집 세대다.
    uint64 readGeneration_ = 0;
    // 문맥 메뉴를 연 줄이다.
    uint64 menuKey_ = NoAnimationGraphMemberKey;
    // 줄이 생기면 이름 칸을 열 멤버다.
    uint64 renameKey_ = NoAnimationGraphMemberKey;
    uint32 renameUser_ = 0;
    uint32 renameFrames_ = 0;
    bool started_ = false;
    bool rebuildPending_ = false;
    bool shownEditable_ = false;
    // 마지막으로 강조한 실행 자료의 번호다. 0은 없다는 뜻이다.
    uint64 shownLive_ = 0;
    // 이 보기가 고르거나 그래프로 옮기는 중이다. 서로의 선택을 풀지 않는다.
    bool syncing_ = false;
};

} // namespace rocks::editor
