#pragma once

#include "AnimationGraphLiveContent.h"

#include <AnimationGraphTools/AnimationSourceValue.h>
#include <Base/Guid.h>
#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <GraphView/GraphHit.h>
#include <GraphView/GraphNodeActivity.h>
#include <GraphView/GraphNodeActivitySource.h>
#include <GraphView/GraphNodeMark.h>
#include <GraphView/GraphNodeMarkSource.h>
#include <GraphView/GraphWireActivity.h>
#include <Localization/Text.h>
#include <NodeGraph/GraphDocument.h>

namespace rocks::ui {

class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

class AnimationGraphLive;
class AnimationGraphLiveControl;
class AnimationGraphPoseWatching;
class GraphTab;
class GraphTabs;

// 캔버스 하나에 창의 실행 상태를 잇는다(Docs/Design/AnimationGraph 26.2절): 노드와 선의 활동, 노드
// 안의 막대와 그림, 값 핀의 툴팁, 대상이 옛 판이라는 알림, 지켜보는 노드의 눈(28.4절). 탭마다
// 하나다. UI 스레드 전용이다.
//
// 사용 예(창):
//   (void)canvas->Attach(tab, live, control, watching, shaper);   // 탭을 갖출 때
//   ... 프레임마다: canvas->Refresh(tabs);
//   canvas->Detach();               // 탭을 뗄 때
class AnimationGraphLiveCanvas final : public GraphNodeActivitySource,
                                       public GraphNodeMarkSource,
                                       public EnableSharedFromThis<AnimationGraphLiveCanvas> {
public:
    explicit AnimationGraphLiveCanvas(Allocator& allocator) noexcept : allocator_(allocator) {
    }

    // tab의 캔버스에 처리기를 단다. 한 번만 부른다. watching이 없으면 눈이 없다. tab, live,
    // control은 Detach까지 산다. 오류: 할당 실패. 그때는 달지 않는다.
    Result<void> Attach(GraphTab& tab, const AnimationGraphLive& live,
                        AnimationGraphLiveControl& control,
                        const SharedPtr<AnimationGraphPoseWatching>& watching,
                        const SharedPtr<ui::TextShaper>& shaper) noexcept;
    // 처리기를 뗀다. 여러 번 불러도 된다. 캔버스가 이 객체를 더 쥐고 있어도 live를 보지 않는다.
    void Detach() noexcept;

    // 이을 탭이 tab인지다.
    bool IsOf(const GraphTab& tab) const noexcept {
        return tab_ == &tab;
    }

    // 마지막으로 보인 뒤 값이 바뀌었고 탭이 보이면 캔버스를 다시 그리게 한다. 가려진 탭은 보일 때
    // 한 번 한다.
    void Refresh(const GraphTabs& tabs) noexcept;
    bool NeedsRefresh(const GraphTabs& tabs) const noexcept;

    // 노드 안의 것들이다. Detach 뒤에는 null이다.
    const SharedPtr<AnimationGraphLiveContent>& Content() const noexcept {
        return content_;
    }

    // 핀의 글에 지금 값을 더한 것이다. 더할 값이 없으면 빈 글이고 캔버스가 핀의 글을 쓴다. 툴팁이
    // 뜬 핀마다 캔버스가 묻는다.
    Text PinToolTip(const GraphPinRef& pin) noexcept;

    // --- GraphNodeActivitySource ---
    GraphNodeActivity Activity(const nodegraph::GraphNode& node) const noexcept override;
    Result<Text> Caption(Guid node, uint32 caption) const noexcept override;

    // --- GraphNodeMarkSource ---
    GraphNodeMark Mark(Guid node) const noexcept override;
    void Press(Guid node) noexcept override;
    Text ToolTip(Guid node) const noexcept override;

private:
    // 눈이 지금 목록과 다른지다.
    bool AreMarksStale() const noexcept;
    GraphWireActivity WireActivity(const nodegraph::GraphEdge& edge) noexcept;
    // pin이 내거나 받는 값을 value에 쓴다. 재경유 점과 접은 그래프를 지난다. 프로그램에 없는
    // 값이면 비운다. 문서를 읽지 못했으면 거짓이다.
    bool FindPinValue(const GraphPinRef& pin, Optional<AnimationSourceValue>& value) const noexcept;

    Allocator& allocator_;
    GraphTab* tab_ = nullptr;
    const AnimationGraphLive* live_ = nullptr;
    AnimationGraphLiveControl* control_ = nullptr;
    SharedPtr<AnimationGraphPoseWatching> watching_;
    SharedPtr<AnimationGraphLiveContent> content_;
    // 마지막으로 보인 번호들이다. 0은 보인 적이 없다는 뜻이다.
    uint64 shown_ = 0;
    uint64 shownFrame_ = 0;
    uint64 shownWatches_ = 0;
    bool hadTarget_ = false;
    // 대상이 옛 판을 재생한다는 알림이 떠 있다.
    bool hasNotice_ = false;
    // 툴팁이 떠 있는 동안 프레임마다 문서를 거슬러 올라가지 않으려고 둔다.
    Optional<GraphPinRef> valuePin_;
    uint64 valuePlan_ = 0;
    Optional<AnimationSourceValue> value_;
};

} // namespace rocks::editor
