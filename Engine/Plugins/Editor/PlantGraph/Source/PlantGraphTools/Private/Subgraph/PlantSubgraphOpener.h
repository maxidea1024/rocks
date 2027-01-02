#pragma once

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <NodeGraph/GraphDocument.h>
#include <Object/AssetId.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectRegistry.h>
#include <PlantGraph/Subgraph/PlantSubgraphSettings.h>
#include <PlantGraphTools/Graph/PlantGraphNodeRegistry.h>
#include <PlantGraphTools/Graph/PlantGraphProblem.h>
#include <PlantGraphTools/Subgraph/PlantNodeOrigins.h>
#include <PlantGraphTools/Subgraph/PlantSubgraphSource.h>

// 푼 문서의 Subgraph 노드를 접은 노드로 바꾸고 안쪽 그래프를 그 접힌 그래프로
// 넣는다(Docs/Design/Foliage 21.10절). PlantResolvedDocument::OpenSubgraphs가 만들어 한 번 쓴다.
namespace rocks::plant {

// 겹쳐 넣을 수 있는 깊이다.
inline constexpr uint32 PlantSubgraphMaxDepth = 16;

class PlantSubgraphOpener {
public:
    struct Settings {
        const PlantGraphNodeRegistry& nodes;
        ObjectRegistry& objects;
        const ObjectAccessContext& access;
        PlantSubgraphSource& source;
        nodegraph::GraphDocument& document;
        PlantNodeOrigins& origins;
        Array<PlantGraphProblem>& problems;
    };

    explicit PlantSubgraphOpener(const Settings& settings) noexcept;

    // 오류: PlantResolvedDocument::OpenSubgraphs와 같다.
    Result<void> Run(AssetId self) noexcept;

private:
    // 안쪽 그래프 하나를 넣은 자리다. 0번은 보는 그래프다.
    struct Level {
        AssetId asset{};
        uint32 parent = 0;
        uint32 depth = 0;
        Guid rootNode{};
        Guid rootGraph{};
    };

    // 문서에서 노드가 있는 자리다.
    struct Place {
        usize graph = 0;
        usize node = 0;
    };

    nodegraph::GraphNode& At(const Place& place) noexcept {
        return settings_.document.graphs[place.graph].nodes[place.node];
    }

    // 보는 그래프의 Graph Input과 Graph Output을 재경유로 바꾼다.
    Result<void> TurnPinsIntoReroutes() noexcept;
    Result<void> Open(const Place& place) noexcept;
    // 펼칠 수 없으면 그 까닭이다. 펼칠 수 있으면 None이고 inside에 값을 넣은 안쪽 문서가 있다.
    Result<PlantNodeOrigins::Unopened> ReadInside(const Place& place, uint32 level,
                                                  PlantSubgraphSettings& node,
                                                  nodegraph::GraphDocument& inside) noexcept;
    // 안쪽 문서의 그래프를 모두 넣고 노드를 접은 노드로 바꾼다.
    Result<void> Insert(const Place& place, uint32 parent, const PlantSubgraphSettings& node,
                        const nodegraph::GraphDocument& inside) noexcept;
    Result<void> InsertNodes(const nodegraph::Graph& source, Guid outer, uint32 level,
                             nodegraph::Graph& out) noexcept;
    Result<void> InsertEdges(const nodegraph::Graph& source, Guid outer,
                             nodegraph::Graph& out) noexcept;
    // 안쪽 주 그래프의 핀을 경계로 만든다.
    Result<void> InsertBoundary(Guid outer, uint32 level, const PlantSubgraphSettings& node,
                                nodegraph::Graph& out) noexcept;

    Settings settings_;
    Allocator& allocator_;
    Name inputType_;
    Name outputType_;
    Name subgraphType_;
    Name exportType_;
    Array<Level> levels_;
    // 문서의 그래프마다 levels_의 번호다.
    Array<uint32> levelOf_;
};

} // namespace rocks::plant
