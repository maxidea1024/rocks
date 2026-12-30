#pragma once

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashSet.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <GraphView/GraphViewModelListener.h>

namespace rocks::editor {

class GraphCanvas;
class GraphViewModel;

// 고른 노드와 관련 없는 노드를 흐리게 한다(Docs/Design/MaterialEditor 13.3절 MED59·MED61 — UE
// HideUnrelatedNodes). 관련 있는 노드는 고른 노드와, 거기서 출력 쪽과 입력 쪽으로 끝까지 간
// 노드다. 고른 노드가 없으면 아무것도 흐리게 하지 않는다. 어느 그래프 편집기든 쓴다.
//
// 사용 예(창 짓기):
//   const Name clear[] = {outputType};
//   auto hide = SharedPtr<GraphHideUnrelated>::TryMake(allocator, allocator);
//   if (auto started = hide.Value()->Start(canvas, clear); !started) { return started; }
//   hide.Value()->SetHiding(true);
//   hide.Value()->Update();   // 프레임마다
//   hide.Value()->Stop();     // 모델을 놓기 전
//
// 수명: 캔버스를 약하게 잡고, Start부터 Stop까지 그 모델을 구독한다. 명령과 메뉴는 이 객체를 약하게
// 잡는다. 스레드: UI 스레드 전용이다.
class ROCKS_GRAPHVIEW_API GraphHideUnrelated final : public GraphViewModelListener {
public:
    explicit GraphHideUnrelated(Allocator& allocator) noexcept;
    ~GraphHideUnrelated() noexcept;

    GraphHideUnrelated(const GraphHideUnrelated&) = delete;
    GraphHideUnrelated& operator=(const GraphHideUnrelated&) = delete;

    // canvas의 지금 모델을 따른다. alwaysClear는 늘 또렷하고 순회가 지나가지 않는 노드 종류다
    // (모든 가지가 만나는 결과 노드). 오류: 모델 없음 NotReady, 이미 시작함 AlreadyExists, 구독과
    // 할당 실패.
    Result<void> Start(const SharedPtr<GraphCanvas>& canvas, Span<const Name> alwaysClear) noexcept;
    // 구독을 끊고 흐린 것을 모두 또렷하게 한다(여러 번 불러도 된다).
    void Stop() noexcept;

    bool IsStarted() const noexcept {
        return static_cast<bool>(model_);
    }

    // 흐리게 할지다. 끄면 아래 옵션 셋도 꺼진다(UE와 같다).
    void SetHiding(bool isHiding) noexcept;

    bool IsHiding() const noexcept {
        return isHiding_;
    }

    // 켜 둔 동안 선택이나 그래프가 바뀌어도 흐린 노드가 그대로다. 끄면 다시 계산한다. 먼저 켜 두면
    // 흐리게 하기를 켤 때 한 번 계산한 것이 그대로다.
    void SetLocked(bool isLocked) noexcept;

    bool IsLocked() const noexcept {
        return isLocked_;
    }

    // 출력 쪽으로 닿은 노드마다 그 입력 쪽 끝까지도 관련 있는 것으로 본다.
    void SetFocusesChain(bool focusesChain) noexcept;

    bool FocusesChain() const noexcept {
        return focusesChain_;
    }

    // 관련 있는 노드를 모두 고른다. FocusesChain일 때만 일한다. 껐다 켜면 그때 고른 노드에서 다시
    // 센다.
    void SetSelectsRelated(bool selectsRelated) noexcept;

    bool SelectsRelated() const noexcept {
        return selectsRelated_;
    }

    // 선택, 문서, 보이는 그래프, 옵션 가운데 바뀐 것이 있으면 다시 계산한다. 몸짓 중이면 끝난 뒤에
    // 한다. 프레임마다 부른다. 실패는 Warning이고 다음 변경에 다시 한다.
    void Update() noexcept;

    void OnModelChanged(const nodegraph::GraphChangeBatch& batch, bool own) noexcept override;
    void OnModelClosed() noexcept override;

private:
    // 고른 것이 seen_과 다른지다(보이는 그래프가 바뀐 것도 든다).
    bool SelectionChanged(const GraphCanvas& canvas) const noexcept;
    Result<void> RememberSelection(const GraphCanvas& canvas, Array<Guid>& out) const noexcept;
    // 관련 있는 노드와 흐린 노드·주석을 구한다. 고른 노드가 없으면 셋 다 비어 있다.
    Result<void> Compute(const GraphCanvas& canvas, Span<const Guid> selected, Array<Guid>& related,
                         Array<Guid>& fadedNodes, Array<Guid>& fadedComments) const noexcept;
    Result<void> Refresh(GraphCanvas& canvas) noexcept;
    bool IsAlwaysClear(Name type) const noexcept;

    // 흐린 노드를 그대로 두는지다. 켠 뒤 처음에는 잠가도 한 번 계산한다.
    bool HoldsFaded() const noexcept {
        return isLocked_ && !isFirst_;
    }

    Allocator& allocator_;
    WeakPtr<GraphCanvas> canvas_;
    SharedPtr<GraphViewModel> model_;
    Array<Name> alwaysClear_;
    // 마지막으로 본 선택과 그래프다.
    Array<Guid> seen_;
    Guid seenGraph_{};
    // 관련 있는 노드를 고르기 전에 사용자가 고른 것이다. 넓힌 선택이 그대로인 동안에는 여기서 다시
    // 센다.
    Array<Guid> chosen_;
    bool isWidened_ = false;
    bool isHiding_ = false;
    bool isLocked_ = false;
    // 켠 뒤 아직 한 번도 흐리게 하지 않았다.
    bool isFirst_ = false;
    bool focusesChain_ = false;
    bool selectsRelated_ = false;
    // 다음 Update가 다시 계산한다.
    bool isStale_ = false;
    // 다음 Update가 선택을 넓힌다(잠근 동안 Select Focused Nodes를 켬).
    bool wantsSelection_ = false;
};

} // namespace rocks::editor
