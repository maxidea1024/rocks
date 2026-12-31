#pragma once

#include "../Details/AnimationCells.h"
#include "AnimationGraphNameLists.h"

#include <Base/Guid.h>
#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <EditorFramework/Shell/AssetDetailsLayout.h>
#include <Localization/Text.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class AnimationDocumentNodeRegistry;
class EditorPackageSet;

} // namespace rocks

namespace rocks::ui {

class DockManager;

} // namespace rocks::ui

namespace rocks::editor {

class AnimationGraphAssetLayout;
class AnimationGraphMembersView;
class AnimationGraphNodeLayout;
class AnimationGraphSignatures;
class GraphCanvas;
class GraphDetails;
class GraphViewModel;
struct AssetDetailsContent;
struct AssetEditorArgs;
struct GraphDetailsNode;
struct GraphNodePropertyChange;
struct GraphNodePropertyEdit;

// 재료다. editor는 Start 동안만, 나머지 포인터가 가리키는 것은 Release까지 산다.
struct AnimationGraphDetailsArgs {
    const AssetEditorArgs* editor = nullptr;
    EditorPackageSet* packages = nullptr;
    const AnimationDocumentNodeRegistry* nodes = nullptr;
    // 불린 그래프의 적용한 서명이다.
    const AnimationGraphSignatures* signatures = nullptr;
    SharedPtr<GraphViewModel> model{};
    SharedPtr<GraphCanvas> canvas{};
    SharedPtr<ui::DockManager> docks{};
    SharedPtr<AnimationGraphMembersView> members{};
    // 세부 공장이 만든 내용이다. retarget이 있어야 한다.
    AssetDetailsContent* content = nullptr;
    AssetId asset{};
    // 하지 못한 편집을 창 알림으로 보인다. 글과 보조 글이다.
    Delegate<void(Text&&, Text&&)> notify{};
    // Slot 노드의 단추가 Slot Manager를 연다. None이면 슬롯을 고르지 않는다.
    Delegate<void(Name)> openSlotManager{};
    // 전이의 단추가 문서의 하위 그래프로 들어간다.
    Delegate<void(Guid)> openGraph{};
    // 고른 전이의 전이 그래프로 들어간다. 없으면 만든다.
    Delegate<void()> editBlendGraph{};
};

// 애니메이션 그래프 창의 Details 탭이다(Docs/Design/AnimationGraph 24.8.3절). 그래프에서 고른 노드,
// 없으면 Members에서 고른 멤버, 그것도 없으면 에셋을 보인다. 고친 값은 문서의 규칙에 맞춘다:
//   - 노드의 이름을 고치면 그 이름을 가리키는 노드도 함께 고친다. 받지 않는 이름이면 쓰지 않는다.
//   - 부르는 그래프를 바꾸면 핀도 그 그래프의 것으로 바꾼다. 자기를 부르게 되면 쓰지 않는다.
//   - 전이의 섞는 방식을 Custom으로 바꾸면 전이 그래프도 만든다.
//
// 사용 예(창):
//   if (auto made = nodeDetails_.Initialize(); !made) { ... }
//   detailsArgs.instanceLayouts = nodeDetails_.Layouts();
//   details_ = extensions->MakeAssetDetails(detailsArgs) ...;
//   if (auto started = nodeDetails_.Start({.content = &details_, ...}); !started) { ... }
//   nodeDetails_.Update();   // 프레임마다
//   ... 닫을 때: nodeDetails_.Stop(); details_.release; nodeDetails_.Release();
//
// 수명: 세부 내용을 놓은 뒤 Release를 부른다. UI 스레드 전용이다.
class AnimationGraphDetails final {
public:
    explicit AnimationGraphDetails(Allocator& allocator) noexcept;
    ~AnimationGraphDetails() noexcept;

    AnimationGraphDetails(const AnimationGraphDetails&) = delete;
    AnimationGraphDetails& operator=(const AnimationGraphDetails&) = delete;

    // 배치를 만든다. 세부 내용을 짓기 전에 부른다. 오류: 할당 실패.
    Result<void> Initialize() noexcept;
    // 세부 공장에 줄 배치다. Release까지 유효하다.
    Span<const InspectorInstanceLayout> Layouts() const noexcept;

    // 고른 것을 따라가기 시작한다. 캔버스의 선택 통지는 창이 잇는다. 오류: Initialize 전 NotReady,
    // 두 번째 호출 AlreadyExists, 빠진 재료 InvalidArgument, GraphDetails::Start의 오류.
    Result<void> Start(AnimationGraphDetailsArgs&& args) noexcept;
    // 선택 통지를 끊고 칸을 뗀다. 세부 내용은 아직 대리 객체를 볼 수 있다.
    void Stop() noexcept;
    // 대리 객체와 배치를 놓는다.
    void Release() noexcept;

    void OnGraphSelectionChanged() noexcept;
    // 활성 캔버스가 바뀌었다. 그 선택을 따라간다.
    void SetCanvas(const SharedPtr<GraphCanvas>& canvas) noexcept;
    // Members의 선택을 따라가고 보이는 줄을 문서에 맞춘다. Members를 갱신한 뒤에 부른다.
    void Update() noexcept;
    bool NeedsUpdate() const noexcept;

    // 따라가는 중인 세부 내용이다. 시작하지 않았으면 null이다.
    GraphDetails* Following() const noexcept {
        return details_.Get();
    }

private:
    // Members에서 고른 멤버의 노드다. 노드가 없는 멤버면 비었다.
    GraphDetailsNode MemberNode() const noexcept;
    Result<void> OnPropertyChange(GraphNodePropertyChange& change) noexcept;
    // 새 이름을 검사하고, 그 이름을 가리키는 노드를 고치는 명령을 더한다.
    Result<void> AdjustName(GraphNodePropertyChange& change, GraphNodePropertyEdit& edit) noexcept;
    // 부르는 그래프가 바뀌었으면 핀을 맞춘다.
    Result<void> AdjustCall(GraphNodePropertyChange& change, GraphNodePropertyEdit& edit) noexcept;
    Result<void> FitCall(AssetId called, GraphNodePropertyChange& change,
                         GraphNodePropertyEdit& edit) noexcept;
    // 섞는 방식이 Custom으로 바뀌었고 전이 그래프가 없으면 만드는 명령을 더한다.
    Result<void> AdjustBlend(GraphNodePropertyChange& change,
                             const GraphNodePropertyEdit& edit) noexcept;
    Text TakeRejectReason() noexcept;

    static constexpr usize LayoutCount = 2;

    Allocator& allocator_;
    AnimationGraphDetailsArgs args_{};
    // AnimationGraph 객체다.
    ObjectHandle object_{};
    AnimationGraphNameLists lists_;
    AnimationCells cells_;
    SharedPtr<AnimationGraphNodeLayout> nodeLayout_;
    SharedPtr<AnimationGraphAssetLayout> assetLayout_;
    InspectorInstanceLayout layouts_[LayoutCount];
    // 이름 목록을 빌린다.
    UniquePtr<GraphDetails> details_;
    // 마지막으로 알린 멤버다.
    uint64 shownMember_ = 0;
    // 속성 처리기가 거절한 까닭이다. 알림이 가져간다.
    Text rejectReason_{};
    bool running_ = false;
};

} // namespace rocks::editor
