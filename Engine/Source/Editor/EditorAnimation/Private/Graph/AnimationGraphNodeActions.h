#pragma once

#include "AnimationGraphQuestion.h"

#include <Base/Guid.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <GraphView/GraphHit.h>
#include <Localization/Loc.h>
#include <Localization/Text.h>
#include <Object/AssetId.h>
#include <ToolElements/Dialogs/AppReturnType.h>
#include <UiFramework/Notifications/NotificationCompletionState.h>

namespace rocks {

class AnimationDocumentNodeRegistry;
class EditorPackageSet;

} // namespace rocks

namespace rocks::nodegraph {

class GraphCommandList;

} // namespace rocks::nodegraph

namespace rocks::ui {

class CommandList;
class MenuBuilder;
class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

class AnimationGraphLiveControl;
class AnimationGraphPoseWatching;
class AnimationGraphSignatures;
class GraphCanvas;
struct GraphActiveCanvas;
class GraphViewModel;
struct GraphContextMenuContext;

// 노드 메뉴의 애니메이션 명령이다(Docs/Design/AnimationGraph 24.8.2절). 값은 메뉴의 차례다.
enum class AnimationGraphNodeAction : uint8 {
    OpenAsset,
    ConvertToSampleClip,
    ConvertToPlayClip,
    ConvertToSampleBlend,
    ConvertToPlayBlend,
    AddPosePin,
    AddCurvePin,
    RefreshPins,
    // 여기부터는 상태 기계의 명령이다(25.4절).
    CreateSelfTransition,
    ReverseTransition,
    EnableTransition,
    DisableTransition,
    EditBlendGraph,
    // 도는 상태 기계를 그 상태로 들어가게 한다(26.4절). 문서를 바꾸지 않는다.
    SetActiveState,
    // 고른 노드들의 자세를 지켜보거나 그만둔다(28.3절). 문서를 바꾸지 않는다.
    TogglePoseWatch,
    Count
};

// 명령 하나의 id와 글이다. label은 실행 취소의 이름이기도 하다.
struct AnimationGraphNodeActionInfo {
    Guid command;
    TextLiteral label;
    TextLiteral toolTip;
};

const AnimationGraphNodeActionInfo&
AnimationGraphNodeActionInfoOf(AnimationGraphNodeAction action) noexcept;

// 재료다. 포인터가 가리키는 것은 Stop까지 산다.
struct AnimationGraphNodeActionsArgs {
    // 명령은 부를 때의 활성 캔버스에 한다.
    SharedPtr<GraphActiveCanvas> active{};
    EditorPackageSet* packages = nullptr;
    const AnimationDocumentNodeRegistry* nodes = nullptr;
    // 불린 그래프의 적용한 서명이다.
    const AnimationGraphSignatures* signatures = nullptr;
    // 도는 그래프를 조작한다. 없으면 SetActiveState가 나오지 않는다.
    AnimationGraphLiveControl* live = nullptr;
    // 지켜보는 자세들이다. 없으면 TogglePoseWatch가 나오지 않는다.
    AnimationGraphPoseWatching* watching = nullptr;
    // 고치는 그래프다.
    AssetId asset{};
    SharedPtr<ui::TextShaper> shaper{};
    Delegate<void(AssetId)> openAsset{};
    // 문서의 하위 그래프로 들어간다.
    Delegate<void(Guid)> openGraph{};
    // 창 알림을 띄운다. 글과 보조 글(없으면 빈 Text)이다.
    Delegate<void(Text&&, Text&&, ui::NotificationCompletionState)> notify{};
};

// 노드 메뉴와 핀 메뉴의 애니메이션 명령을 실행한다. 노드 명령은 고른 노드에, 핀 명령은 메뉴를 연
// 핀에 한다. 편집마다 실행 취소는 하나다. 하지 못하면 로그를 남기고 창 알림을 띄운다.
//
// 사용 예:
//   auto actions = SharedPtr<AnimationGraphNodeActions>::TryMake(allocator, allocator);
//   (void)actions.Value()->Start({.active = active, .packages = &packages, .nodes = &nodes, ...});
//   if (actions.Value()->CanRun(AnimationGraphNodeAction::AddPosePin)) {
//       actions.Value()->Run(AnimationGraphNodeAction::AddPosePin);
//   }
//   actions.Value()->Update();   // 프레임마다. 밀린 물음을 띄운다
//   actions.Value()->Stop();     // 모델을 놓기 전
//
// 명령과 메뉴는 이 객체를 약하게 잡는다. 창보다 오래 산다. UI 스레드 전용이다.
class AnimationGraphNodeActions final {
public:
    explicit AnimationGraphNodeActions(Allocator& allocator) noexcept;
    ~AnimationGraphNodeActions() noexcept;

    AnimationGraphNodeActions(const AnimationGraphNodeActions&) = delete;
    AnimationGraphNodeActions& operator=(const AnimationGraphNodeActions&) = delete;

    // 한 번만 부른다. 오류: 빠진 재료 InvalidArgument, 이미 시작함 AlreadyExists.
    Result<void> Start(AnimationGraphNodeActionsArgs&& args) noexcept;
    // 떠 있는 물음을 답 없이 닫고 재료를 놓는다. 그 뒤 명령은 꺼진다.
    void Stop() noexcept;
    // 밀린 물음을 띄운다. 그래프를 고칠 수 없게 됐으면 물음을 닫는다.
    void Update() noexcept;

    bool NeedsUpdate() const noexcept {
        return asks_ || question_.IsOpen();
    }

    // node의 메뉴에 action을 두는지다. 노드의 종류를 본다. 상태 기계의 명령은 함께 고른 노드도
    // 보고, 할 수 없는 것은 두지 않는다. 읽기 전용이어도 둔다(CanRun이 끈다).
    bool IsOffered(AnimationGraphNodeAction action, Guid node) const noexcept;
    // 지금 고른 노드로 할 수 있는지다.
    bool CanRun(AnimationGraphNodeAction action) const noexcept;
    void Run(AnimationGraphNodeAction action) noexcept;

    // 보이는 그래프의 node가 에셋 하나를 가리키면 그 id다. 아니면 빈 id다. 오류: 문서를 읽을 수
    // 없음, 할당 실패.
    Result<AssetId> ReadNodeAsset(Guid node) const noexcept;

    // 부르는 노드 node에 핀이 없는 파라미터를 불린 그래프의 순서로 out에 모은다. 오류: 부르는
    // 노드가 아님 InvalidArgument, 불린 그래프가 열려 있지 않음 NotFound, 읽기와 할당의 오류.
    Result<void> CollectMissingParameters(Guid node, Array<Name>& out) const noexcept;
    // 핀을 더한다. parameter가 빈 이름이면 빠진 것을 모두 더한다.
    void AddParameterPins(Guid node, Name parameter) noexcept;
    // pin이 뺄 수 있는 입력 묶음의 핀인지다.
    bool CanRemovePin(const GraphPinRef& pin) const noexcept;
    // pin이 든 묶음을 뺀다.
    void RemovePin(const GraphPinRef& pin) noexcept;

    // 문맥이 가리키는 자리에 항목을 더한다: 노드 메뉴의 "Node Actions" 맨 앞과 핀 메뉴의 "Pin
    // Actions" 끝. commands는 명령을 매핑한 목록이고 메뉴보다 오래 산다.
    static void AddMenuEntries(const WeakPtr<AnimationGraphNodeActions>& weak,
                               const GraphContextMenuContext& context,
                               const ui::CommandList& commands, ui::MenuBuilder& menu) noexcept;

private:
    // 문서를 읽어 read(NodeRead)에 준다. 정의는 cpp에 있다.
    struct NodeRead;

    template <class Read>
    Result<void> ReadNodes(Guid graph, Read&& read) const noexcept;
    // build(NodeRead, commands)가 만든 명령을 실행 취소 하나로 넣는다. 만든 명령이 없으면 성공이고
    // 아무것도 하지 않는다. 실패는 알린다.
    template <class Build>
    bool Edit(Guid graph, const TextLiteral& title, Build&& build) noexcept;

    // 지금 고칠 수 있는 모델이다. 없거나 끄는 중이면 null이다.
    SharedPtr<GraphViewModel> EditableModel() const noexcept;
    // 활성 캔버스다. Stop 뒤에는 비었다.
    SharedPtr<GraphCanvas> Canvas() const noexcept;
    // 캔버스가 보이는 그래프다.
    Guid ShownGraph() const noexcept;
    // 고른 노드가 하나면 그 노드다. 아니면 빈 id다.
    Guid SingleSelection() const noexcept;
    Result<void> CollectSelection(Array<Guid>& out) const noexcept;
    bool CanRefresh() const noexcept;
    // node가 하나만 고른 상태이고 볼 대상이 있는지다.
    bool OffersSetState(Guid node) const noexcept;
    // nodes로 상태 기계의 명령 action을 할 수 있는지다. 고칠 수 있는지는 보지 않는다.
    bool SuitsMachineAction(AnimationGraphNodeAction action, Span<const Guid> nodes) const noexcept;
    // 고른 Custom 전이의 전이 그래프다. 그런 전이가 아니거나 아직 없으면 0이다.
    Guid SelectedBlendGraph() const noexcept;

    void OpenSelectedAsset() noexcept;
    // 고른 상태마다 자기 전이를 만들거나 고른 전이를 고친다.
    void EditMachine(AnimationGraphNodeAction action) noexcept;
    void EditBlendGraph() noexcept;
    void ConvertSelection(AnimationGraphNodeAction action) noexcept;
    void AddInput(AnimationGraphNodeAction action) noexcept;
    // asked_의 노드들의 핀을 맞춘다. 끊기는 선이 있고 isConfirmed가 아니면 다음 Update에 묻는다.
    void RefreshAsked(bool isConfirmed) noexcept;
    void OnAnswer(ui::AppReturnType answer) noexcept;
    void NotifyFailed(const TextLiteral& title, ErrorCode error) const noexcept;

    static void AddPinEntry(const WeakPtr<AnimationGraphNodeActions>& weak, const GraphPinRef& pin,
                            ui::MenuBuilder& menu) noexcept;
    static void AddParameterMenu(const WeakPtr<AnimationGraphNodeActions>& weak, Guid node,
                                 ui::MenuBuilder& menu) noexcept;

    Allocator& allocator_;
    AnimationGraphNodeActionsArgs args_{};
    AnimationGraphQuestion question_;
    Text questionText_;
    // 핀을 맞출 노드와 그 그래프다. 묻는 동안 선택이 바뀌어도 물은 것에 한다.
    Array<Guid> asked_;
    Guid askedGraph_{};
    bool asks_ = false;
    bool started_ = false;
};

} // namespace rocks::editor
