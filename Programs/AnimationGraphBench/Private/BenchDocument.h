#pragma once

#include <AnimationGraph/AnimationGraphParameter.h>
#include <AnimationGraph/AnimationGraphRole.h>
#include <AnimationGraphTools/AnimationDocumentNodeRegistry.h>
#include <AnimationGraphTools/AnimationGraphCompiler.h>
#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/StringView.h>
#include <NodeGraph/GraphDocument.h>

namespace rocks::animation_graph_bench {

inline constexpr Guid BenchAsset{0x41474245ull, 1};

// 컴파일할 애니메이션 그래프 문서를 만든다(Docs/Design/AnimationGraph 21.4절). 만들기가 한 번이라도
// 실패하면 isOk가 거짓이고 그 뒤의 호출은 아무것도 하지 않는다.
class BenchDocument {
public:
    BenchDocument(Allocator& allocator, AnimationDocumentNodeRegistry& nodes) noexcept;

    // 주 그래프 하나에 두 자세 섞기를 나무 모양으로 놓는다. 섞기마다 무게를 계산하는 값 노드 넷이
    // 있고 잎은 클립이다. 노드는 nodeCount개를 넘지 않는다.
    bool BuildBlendTree(uint32 nodeCount) noexcept;
    // 상태 기계 하나다. 상태마다 두 클립을 섞는 자세 그래프와, 파라미터를 비교하는 나가는 전이 둘이
    // 있다. 모든 상태에 닿는다. 노드는 nodeCount개를 넘지 않는다.
    bool BuildStateMachine(uint32 nodeCount) noexcept;

    AnimationGraphCompileInput Input() const noexcept;
    // 모든 그래프의 노드 수다.
    uint32 NodeCount() const noexcept;
    uint32 GraphCount() const noexcept;

private:
    // 하위 그래프를 가진 노드다. result는 그 그래프에 함께 생기는 노드다.
    struct Owner {
        Guid node;
        Guid graph;
        Guid result;
    };

    bool Begin() noexcept;
    bool Finish() noexcept;
    Guid AddGraph(Guid owner, AnimationGraphRole role) noexcept;
    Guid Add(Guid graph, StringView type, StringView name = {}) noexcept;
    Guid AddClip(Guid graph) noexcept;
    Guid AddParameter(Guid graph) noexcept;
    Owner AddOwner(Guid graph, StringView type, StringView name, AnimationGraphRole role,
                   StringView result) noexcept;
    void Connect(Guid graph, Guid from, StringView fromPin, Guid to, StringView toPin) noexcept;
    Owner AddState(Guid machine, uint32 index) noexcept;
    void AddTransition(Guid machine, Guid from, Guid to, int32 priority) noexcept;
    // type의 기본 속성에 name(있으면)을 적은 Record를 node에 넣는다.
    bool WriteProperties(nodegraph::GraphNode& node, const AnimationNodeType& type, StringView name,
                         Guid clip, int32 priority) noexcept;
    Guid AddNode(Guid graph, StringView type, StringView name, Guid clip, int32 priority) noexcept;
    nodegraph::Graph* Find(Guid graph) noexcept;
    Name Intern(StringView text) noexcept;

    Allocator& allocator_;
    AnimationDocumentNodeRegistry& nodes_;
    nodegraph::GraphDocument document_;
    Array<AnimationGraphParameter> parameters_;
    Array<AnimationGraphAssetInfo> assets_;
    uint64 nextNode_ = 1;
    uint64 nextGraph_ = 1;
    uint32 nextClip_ = 0;
    uint32 nextParameter_ = 0;
    bool isOk_ = true;
};

} // namespace rocks::animation_graph_bench
