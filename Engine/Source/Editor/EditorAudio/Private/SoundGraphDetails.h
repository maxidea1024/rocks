#pragma once

#include "SoundGraphEditing.h"

#include <Base/Guid.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Localization/Text.h>
#include <Object/AssetId.h>
#include <SoundGraph/SoundGraphTypes.h>

namespace rocks::ui {

class DockManager;

} // namespace rocks::ui

namespace rocks::editor {

class GraphCanvas;
class GraphDetails;
class SoundGraphMembersView;
class SoundGraphNodeLayout;
struct AssetDetailsContent;
struct AssetEditorArgs;
struct GraphDetailsNode;
struct GraphNodePropertyChange;
struct GraphNodePropertyEdit;
struct InspectorInstanceLayout;

// SoundGraphDetails의 재료다. 가리키는 것은 Stop까지 산다.
struct SoundGraphDetailsArgs {
    SoundGraphEditTarget target;
    AssetId asset{};
    const AssetEditorArgs* editor = nullptr;
    SharedPtr<GraphCanvas> canvas;
    SharedPtr<ui::DockManager> docks;
    SharedPtr<SoundGraphMembersView> members;
    // 세부 공장이 만든 내용이다. retarget이 있어야 한다.
    AssetDetailsContent* content = nullptr;
};

// SoundGraph 창의 Details 탭이다(Docs/Design/AudioSystem 3.60a.9절 — UE MetaSound 편집기의
// OnSelectedNodesChanged). 고른 노드나 Members 탭의 멤버를 보이고, 고친 값을 멤버 규칙에 맞춘다:
//   - 멤버의 속성은 그 멤버의 모든 노드에 쓴다. 받지 않는 이름이면 쓰지 않고 알린다.
//   - Patch를 고르면 핀 사본도 바꾼다. 자기를 부르게 되는 Patch는 받지 않는다.
//   - 타입 콤보는 멤버의 노드를 새 종류로 바꾼다.
//
// 사용 예(창):
//   if (auto made = nodeDetails_.Initialize(target); !made) { ... }
//   detailsArgs.instanceLayouts = nodeDetails_.Layouts();
//   details_ = extensions->MakeAssetDetails(detailsArgs) ...;
//   if (auto started = nodeDetails_.Start({.content = &details_, ...}); !started) { ... }
//   ... 닫을 때: nodeDetails_.Stop(); details_.release; nodeDetails_.Release();
//
// 수명: 세부 내용을 놓은 뒤 Release를 부른다. UI 스레드 전용이다.
class SoundGraphDetails final {
public:
    explicit SoundGraphDetails(Allocator& allocator) noexcept;
    ~SoundGraphDetails() noexcept;

    SoundGraphDetails(const SoundGraphDetails&) = delete;
    SoundGraphDetails& operator=(const SoundGraphDetails&) = delete;

    // 배치를 만든다(세부 내용을 짓기 전). 오류: 할당 실패.
    Result<void> Initialize(const soundgraph::SoundGraphNodeRegistry& nodes, bool patch) noexcept;
    // 세부 공장에 줄 배치다(Release까지 유효하다).
    Span<const InspectorInstanceLayout> Layouts() const noexcept;

    // 고른 것을 따라가기 시작한다. 캔버스와 Members 탭의 선택 통지는 창이 잇는다. 오류:
    // Initialize 전 NotReady, GraphDetails::Start의 오류.
    Result<void> Start(const SoundGraphDetailsArgs& args) noexcept;
    // 선택 통지를 끊는다. 세부 내용은 아직 대리 객체를 볼 수 있다.
    void Stop() noexcept;
    // 대리 객체와 배치를 놓는다.
    void Release() noexcept;

    void OnGraphSelectionChanged() noexcept;
    // Members 탭의 멤버나 그 노드가 바뀌었을 수 있다. 같은 노드면 할 일이 없다.
    void OnMembersChanged() noexcept;

    // 읽기 전용이 바뀌었으면 행을 다시 짓게 한다(셸 프레임마다).
    void Update() noexcept;

    // 따라가는 중인 세부 내용이다(시작하지 않았으면 null).
    GraphDetails* Following() const noexcept {
        return details_.Get();
    }

    // 보이는 멤버의 값 타입을 바꾼다(되돌리기 한 번). 멤버가 아니거나 바꾸지 못하면 거짓이다.
    bool ChangeType(soundgraph::SoundPinType type) noexcept;

private:
    // Members 탭에서 고른 멤버의 첫 노드다(없으면 빈 값).
    GraphDetailsNode MemberNode() const noexcept;
    // nodes 가운데 하나라도 Details가 보이는지다(고른 노드, 없으면 Members에서 고른 멤버).
    bool ShowsAny(Span<const soundgraph::SoundGraphMemberNode> nodes) const noexcept;
    bool CanEdit() const noexcept;
    Result<void> OnPropertyChange(GraphNodePropertyChange& change) noexcept;
    // edit의 노드가 다른 Patch를 부르게 됐으면 핀 사본을 그 Patch의 것으로 바꾼다.
    Result<void> AdjustPatch(const soundgraph::SoundGraphMemberEditContext& context,
                             GraphNodePropertyChange& change, GraphNodePropertyEdit& edit) noexcept;
    Text TakeRejectReason() noexcept;

    Allocator& allocator_;
    SoundGraphDetailsArgs args_{};
    SharedPtr<SoundGraphNodeLayout> layout_;
    UniquePtr<GraphDetails> details_;
    // 마지막으로 알린 멤버 노드다.
    Guid memberGraph_;
    Guid memberNode_;
    // 속성 처리기가 거절한 까닭이다. 알림이 가져간다.
    Text rejectReason_{};
};

} // namespace rocks::editor
