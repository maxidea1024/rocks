#pragma once

#include "AnimationGraphLiveCaption.h"

#include <Base/Guid.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <GraphView/GraphNodeActivity.h>
#include <GraphView/GraphWireActivity.h>
#include <Localization/Text.h>
#include <NodeGraph/GraphDocument.h>

namespace rocks::editor {

class AnimationGraphLiveNames;
class AnimationGraphLivePlan;
struct AnimationGraphLiveFrame;

// 도는 그래프의 상태를 문서의 노드와 선의 활동으로 바꾼 것이다(Docs/Design/AnimationGraph 26.3절).
// 노드마다 미리 계산해 두므로 묻는 것은 찾기 한 번이다. UI 스레드 전용이다.
//
// 사용 예:
//   const auto changed = values.Update(frame);
//   if (changed && changed.Value()) { canvas.RefreshNodeActivity(); canvas.RefreshWireActivity(); }
class AnimationGraphLiveValues final {
public:
    // 둘은 이 객체보다 오래 산다.
    AnimationGraphLiveValues(Allocator& allocator, const AnimationGraphLivePlan& plan,
                             const AnimationGraphLiveNames& names) noexcept
        : allocator_(allocator), plan_(plan), names_(names), shown_(allocator), next_(allocator) {
    }

    AnimationGraphLiveValues(const AnimationGraphLiveValues&) = delete;
    AnimationGraphLiveValues& operator=(const AnimationGraphLiveValues&) = delete;

    // frame의 값을 계산하고, 보이는 것이 달라졌는지를 준다. frame은 plan을 만든 프로그램의 것이고
    // isValid다. plan을 다시 만들었으면 먼저 Clear를 부른다. 오류: 할당 실패(앞의 값이 남는다).
    Result<bool> Update(const AnimationGraphLiveFrame& frame) noexcept;

    // 모두 None으로 한다. 값이 있었으면 참이다.
    bool Clear() noexcept;

    GraphNodeActivity Activity(Guid node) const noexcept;
    GraphWireActivity WireActivity(const nodegraph::GraphEdge& edge) const noexcept;
    // node의 지금 글이다. 오류: 글이 없는 노드 NotFound.
    Result<Text> Caption(Guid node) const noexcept;

private:
    struct Value {
        GraphNodeActivity activity;
        AnimationGraphLiveCaption caption;
    };

    void ReadPoses(const AnimationGraphLiveFrame& frame) noexcept;
    // 자세를 내는 노드들을 계산한 뒤에 부른다.
    void ReadRelays() noexcept;
    void ReadStates(const AnimationGraphLiveFrame& frame) noexcept;
    void ReadTransitions(const AnimationGraphLiveFrame& frame) noexcept;
    AnimationGraphLiveCaption PoseCaption(const AnimationGraphLiveFrame& frame,
                                          uint32 node) const noexcept;
    // next_를 shown_으로 옮기고 달라졌는지를 준다. 글이 바뀐 노드에 새 번호를 준다.
    bool Show() noexcept;
    uint32 NextCaption() noexcept;

    Allocator& allocator_;
    const AnimationGraphLivePlan& plan_;
    const AnimationGraphLiveNames& names_;
    // plan의 노드와 같은 순서다. 값이 없으면 비어 있다.
    Array<Value> shown_;
    Array<Value> next_;
    // 마지막으로 준 글 번호다. 되돌리지 않는다. 노드마다 따로면 표를 다시 만든 뒤 같은 번호가 다른
    // 글이 될 수 있다.
    uint32 lastCaption_ = 0;
};

} // namespace rocks::editor
