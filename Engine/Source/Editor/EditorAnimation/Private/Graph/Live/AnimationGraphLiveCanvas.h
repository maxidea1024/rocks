#pragma once

#include <Base/Guid.h>
#include <Base/Types.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <GraphView/GraphNodeActivity.h>
#include <GraphView/GraphNodeActivitySource.h>
#include <GraphView/GraphWireActivity.h>
#include <Localization/Text.h>
#include <NodeGraph/GraphDocument.h>

namespace rocks::editor {

class AnimationGraphLive;
class GraphTab;
class GraphTabs;

// 캔버스 하나에 창의 실행 상태를 잇는다(Docs/Design/AnimationGraph 26.2절). 탭마다 하나다. UI
// 스레드 전용이다.
//
// 사용 예(창):
//   canvas->Attach(tab, live);      // 탭을 갖출 때. live는 Detach까지 산다
//   ... 프레임마다: canvas->Refresh(tabs);
//   canvas->Detach();               // 탭을 뗄 때
class AnimationGraphLiveCanvas final : public GraphNodeActivitySource,
                                       public EnableSharedFromThis<AnimationGraphLiveCanvas> {
public:
    // tab의 캔버스에 처리기를 단다. 한 번만 부른다.
    void Attach(GraphTab& tab, const AnimationGraphLive& live) noexcept;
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

    // --- GraphNodeActivitySource ---
    GraphNodeActivity Activity(const nodegraph::GraphNode& node) const noexcept override;
    Result<Text> Caption(Guid node, uint32 caption) const noexcept override;

private:
    GraphWireActivity WireActivity(const nodegraph::GraphEdge& edge) noexcept;

    GraphTab* tab_ = nullptr;
    const AnimationGraphLive* live_ = nullptr;
    // 0은 보인 적이 없다는 뜻이다.
    uint64 shown_ = 0;
};

} // namespace rocks::editor
