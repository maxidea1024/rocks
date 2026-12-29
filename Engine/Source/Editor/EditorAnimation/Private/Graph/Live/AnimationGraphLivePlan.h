#pragma once

#include <AnimationGraphTools/AnimationGraphSourceMap.h>
#include <Base/Guid.h>
#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <NodeGraph/GraphReadView.h>

namespace rocks {

class AnimationGraphCatalog;

} // namespace rocks

namespace rocks::editor {

// 문서의 노드와 선마다 도는 프로그램의 어느 번호를 보면
// 되는지다(Docs/Design/AnimationGraph 26.2절). 문서와 대응표 하나로 만들고, 문서의 내용이나 표가
// 바뀔 때만 다시 만든다. 하위 그래프까지 문서 전체다. UI 스레드 전용이다.
//
// 사용 예:
//   (void)plan.Build(read.View(), catalog, known->map);
//   const uint32 node = plan.Find(id);
//   if (node != AnimationGraphLivePlan::NoIndex) { ... plan.Nodes()[node].kind ... }
class AnimationGraphLivePlan final {
public:
    static constexpr uint32 NoIndex = NumericLimits<uint32>::Max();

    enum class NodeKind : uint8 {
        // 자세를 내는 노드다. index는 프로그램의 pose 번호다.
        Pose,
        // 재경유 점, 접은 그래프의 노드와 입출구다. 자세를 보내는 노드의 값을 보인다.
        Relay,
        // 그래프의 결과다. Relay와 같고 글이 있다.
        Result,
        // 아래의 index는 프로그램의 상태 기계 번호다.
        State,
        Junction,
        Transition
    };

    struct Node {
        Guid id;
        NodeKind kind = NodeKind::Pose;
        uint32 index = 0;
        // Relay와 Result의 첫 출처다(Sources). 없으면 NoIndex다.
        uint32 firstSource = NoIndex;
        // 자세 입력의 이름이다(InputName). 고르기와 여럿 섞기에만 있다. 문서의 이름은 고치는 중일
        // 수 있어 대응표의 것을 쓴다.
        uint32 firstName = 0;
        uint32 nameCount = 0;
    };

    // Relay나 Result를 지나는 자세 하나가 어디서 오는지다.
    struct Source {
        // 접은 그래프의 노드와 입구면 나가는 핀, 출구와 결과면 들어오는 핀이다.
        Name pin;
        // 자세를 보내는 노드(Nodes)다. 표에 없는 노드라 모르면 NoIndex다.
        uint32 node = NoIndex;
        // 같은 노드의 다음 출처다. 끝이면 NoIndex다.
        uint32 next = NoIndex;
    };

    explicit AnimationGraphLivePlan(Allocator& allocator) noexcept;

    AnimationGraphLivePlan(const AnimationGraphLivePlan&) = delete;
    AnimationGraphLivePlan& operator=(const AnimationGraphLivePlan&) = delete;

    // 다시 만든다. 표에만 있고 문서에 없는 노드는 남지만 아무도 묻지 않는다. 문서가 깨져 고리가
    // 있어도 끝난다. 오류: 할당 실패. 실패하면 비운다.
    Result<void> Build(const nodegraph::GraphReadView& view, const AnimationGraphCatalog& catalog,
                       const AnimationGraphSourceMap& map) noexcept;

    void Clear() noexcept;

    // 값을 말할 수 있는 노드다. 표에 없는 노드와 값 노드는 여기에 없다.
    Span<const Node> Nodes() const noexcept {
        return nodes_.View();
    }

    Span<const Source> Sources() const noexcept {
        return sources_.View();
    }

    // id인 노드의 번호다. 없으면 NoIndex다.
    uint32 Find(Guid id) const noexcept;
    // node의 pin을 지나는 자세의 출처다. 값 핀이거나 이어지지 않았으면 null이다.
    const Source* FindSource(uint32 node, Name pin) const noexcept;
    // 상태 기계 안의 번호로 찾은 노드다. 없으면 NoIndex다.
    uint32 FindState(uint32 machine, uint32 state) const noexcept;
    uint32 FindTransition(uint32 machine, uint32 transition) const noexcept;

    // node의 index번째 자세 입력의 이름이다. 모르면 비어 있다.
    StringView InputName(uint32 node, uint32 index) const noexcept;

private:
    // 접은 그래프 하나다. 문서가 깨졌으면 null이나 빈 id가 있다.
    struct Collapsed {
        const nodegraph::Graph* inside = nullptr;
        const nodegraph::Graph* outside = nullptr;
        Guid output;
    };

    // Build 동안만 있는 것이다.
    struct Work {
        Work(Allocator& allocator, const nodegraph::GraphReadView& view,
             const AnimationGraphCatalog& catalog, const AnimationGraphSourceMap& map) noexcept
            : view(view), catalog(catalog), map(map), collapsed(allocator), byOwner(allocator) {
        }

        const nodegraph::GraphReadView& view;
        const AnimationGraphCatalog& catalog;
        const AnimationGraphSourceMap& map;
        Array<Collapsed> collapsed;
        // 접은 그래프의 노드로 collapsed의 번호를 찾는다.
        HashMap<Guid, uint32> byOwner;
        usize nodeCount = 0;
    };

    Result<void> Fill(Work& work) noexcept;
    Result<void> AddProgram(const AnimationGraphSourceMap& map) noexcept;
    // 접은 그래프들과 노드의 수를 적는다.
    Result<void> CollectGraphs(Work& work) noexcept;
    Result<void> AddDocumentNode(Work& work, const nodegraph::Graph& graph,
                                 const nodegraph::GraphNode& node) noexcept;
    Result<void> AddInputNames(Node& entry, const AnimationGraphSourceMap& map) noexcept;
    Result<void> AddSources(const Work& work, const nodegraph::Graph& graph) noexcept;
    Result<void> AddSource(uint32 node, Name pin, const Work& work, const nodegraph::Graph& graph,
                           const nodegraph::GraphEdge& edge) noexcept;
    // edge로 자세를 보내는 노드다. 모르면 NoIndex이고, 자세가 오지 않으면 비어 있다.
    Optional<uint32> Trace(const Work& work, const nodegraph::Graph& graph,
                           const nodegraph::GraphEdge& edge) const noexcept;
    // id인 노드가 없으면 더한다. 있으면 그 번호다.
    Result<uint32> AddNode(Guid id, NodeKind kind, uint32 index) noexcept;

    Allocator& allocator_;
    // 프로그램의 pose가 앞에 있다.
    Array<Node> nodes_;
    HashMap<Guid, uint32> byId_;
    Array<Source> sources_;
    Array<String> names_;
    // 대응표의 범위와, 그 상태와 전이의 노드다.
    Array<AnimationSourceMachine> machines_;
    Array<uint32> states_;
    Array<uint32> transitions_;
};

} // namespace rocks::editor
