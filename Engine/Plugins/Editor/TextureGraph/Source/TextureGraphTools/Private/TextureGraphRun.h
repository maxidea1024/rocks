#pragma once

#include "Nodes/TextureNodeCall.h"
#include "Nodes/TextureRowRunner.h"
#include "TextureProgramBuilder.h"

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <NodeGraph/GraphDocument.h>
#include <TextureGraphTools/TextureGraphNodeRegistry.h>
#include <TextureGraphTools/TextureGraphProblem.h>
#include <TextureGraphTools/TextureImage.h>
#include <TextureGraphTools/TextureImageLoader.h>

// 그래프 한 번의 계산이다(Docs/Design/TextureGraph.ko.md 6.1절). TextureGraphEvaluator::Evaluate가
// 만든다.
//
// 1. Order: 목표 노드에서 입력 쪽으로 가며 계산할 노드의 순서와 쓰는 횟수를 정한다.
// 2. Compute: 순서대로 계산하고, 마지막으로 쓴 그림을 놓는다.
namespace rocks::texturegraph {

// 지문에 값 하나를 섞는다(FNV-1a의 64비트 단위다).
constexpr uint64 MixTextureSignature(uint64 signature, uint64 value) noexcept {
    constexpr uint64 Prime = 0x100000001B3ull;
    constexpr uint32 Fold = 32;
    const uint64 mixed = (signature ^ value) * Prime;
    return mixed ^ (mixed >> Fold);
}

class TextureGraphRun {
public:
    struct Settings {
        const nodegraph::Graph& graph;
        const TextureGraphNodeRegistry& nodes;
        TextureImageLoader* loader;
        const TextureRowRunner& rows;
        uint32 width;
        uint32 height;
    };

    TextureGraphRun(Allocator& allocator, const Settings& settings,
                    TextureGraphProblem& problem) noexcept;

    // node의 output번째 출력을 out에 옮긴다. 오류는 TextureGraphEvaluator::Evaluate와 같다.
    Result<void> Run(Guid node, usize output, TextureImage& out) noexcept;
    // Run과 같지만 그림을 계산하지 않고 셰이더의 계산을 out에 쓴다. 색 하나인 그림만 CPU로 정한다.
    // out은 비어 있어야 한다.
    Result<void> Record(Guid node, usize output, TextureGraphProgram& out) noexcept;
    // node의 결과를 정하는 것(종류, 값, 연결)의 지문을 out에 쓴다. 오류는 Run의 순서 찾기와 같다.
    Result<void> Sign(Guid node, uint64& out) noexcept;

private:
    // 재경유를 지나 찾은 출력이다. node가 IndexNone이면 이은 것이 없다.
    struct Source {
        usize node = IndexNone;
        usize output = 0;
    };

    enum class Visit : uint8 {
        New,
        // 입력을 보고 있다. 다시 만나면 순환이다.
        Open,
        Done
    };

    struct NodeState {
        explicit NodeState(Allocator& allocator) noexcept
            : results{TextureImage(allocator), TextureImage(allocator), TextureImage(allocator),
                      TextureImage(allocator)} {
        }

        const nodegraph::GraphNode* node = nullptr;
        // 재경유면 null이다.
        const TextureNodeType* type = nullptr;
        Visit visit = Visit::New;
        // 결과를 아직 읽지 않은 입력의 수다.
        uint32 readers = 0;
        // Sign이 쓰는 지문이다.
        uint64 signature = 0;
        // Record에서 셰이더가 만드는 결과는 비어 있다.
        TextureImage results[MaxTextureNodeOutputs];
        // Record에서 결과를 만드는 계산의 색인이다. 색 하나인 결과는 IndexNone이다.
        usize passes[MaxTextureNodeOutputs] = {IndexNone, IndexNone, IndexNone, IndexNone};
    };

    Result<void> Fail(TextureGraphProblemKind kind, Guid node) noexcept;
    Result<void> IndexNodes() noexcept;
    usize FindNode(Guid id) const noexcept;
    const nodegraph::GraphEdge* FindEdge(Guid node, Name pin) const noexcept;
    const nodegraph::GraphEdge* FindFirstEdge(Guid node) const noexcept;
    // edge를 거슬러 재경유가 아닌 노드의 출력을 찾는다.
    Result<Source> Follow(const nodegraph::GraphEdge* edge) noexcept;
    Result<Source> FindSource(const NodeState& state, usize pin) noexcept;
    Result<void> Order(usize target) noexcept;
    // state의 입력 노드 가운데 아직 보지 않은 것을 stack에 더한다. 있었으면 참이다.
    Result<bool> OpenInputs(const NodeState& state, Array<usize>& stack) noexcept;
    // 입력 노드의 지문이 정해진 state의 지문이다.
    Result<uint64> SignNode(const NodeState& state) noexcept;
    // node의 output을 만드는 노드의 출력을 찾아 순서까지 정한다. 이은 것이 없으면 node가
    // IndexNone이고 그림은 constant의 색 하나다.
    Result<Source> Prepare(Guid node, usize output, TextureImage& constant) noexcept;
    Result<void> Compute(usize index) noexcept;
    // call을 계산하는 대신 builder_에 더한다.
    Result<void> RecordNode(NodeState& state, const TextureNodeCall& call) noexcept;
    Result<void> ReadPin(const NodeState& state, usize pin, TextureNodeCall& call,
                         TextureImage& constant) noexcept;
    Result<void> ReadConnectedPin(const NodeState& state, usize pin, Source source,
                                  TextureNodeCall& call) noexcept;
    Result<void> LoadTexture(const NodeState& state, TextureNodeCall& call,
                             TextureImage& texture) noexcept;
    void ReleaseInputs(const NodeState& state) noexcept;

    Allocator& allocator_;
    const Settings& settings_;
    TextureGraphProblem& problem_;
    Array<NodeState> nodes_;
    // 계산할 노드의 색인이다. 입력이 먼저다.
    Array<usize> order_;
    // Record에서만 있다.
    TextureProgramBuilder* builder_ = nullptr;
};

} // namespace rocks::texturegraph
