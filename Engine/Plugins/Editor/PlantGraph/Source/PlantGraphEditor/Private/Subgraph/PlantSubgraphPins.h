#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Object/AssetId.h>
#include <PlantGraphExport/PlantPackageGraphs.h>

namespace rocks::nodegraph {

struct GraphNode;

} // namespace rocks::nodegraph

namespace rocks::editor {

class EditorAssetSession;
class GraphViewModel;
struct GraphNodePropertyChange;

} // namespace rocks::editor

namespace rocks::plant {

class PlantGraphNodeRegistry;
struct PlantSubgraphSettings;

// 열린 그래프의 Subgraph 노드에 적힌 핀을 가리키는 그래프의 지금 핀에 맞춘다(Docs/Design/Foliage
// 21.10절). 그래프를 연 뒤 처음 한 번, 새 노드가 생길 때, 가리키는 그래프가 바뀔 때 본다. 달라진
// 노드가 있으면 되돌리기 하나인 편집을 한다. 노드마다 마지막으로 맞춘 핀을 기억하므로, 사용자가 그
// 편집을 되돌리면 가리키는 그래프의 핀이 다시 바뀔 때까지 그대로 둔다.
//
// 사용 예(창, 프레임마다):
//   pins.Follow();
//   if (pins.HasWork(revision)) {
//       const Result<usize> fixed = pins.Update(*model, revision);
//       if (fixed && fixed.Value() != 0) { ... 고친 노드의 수를 알린다 ... }
//   }
//
// 수명: session과 nodes가 이 값보다 오래 산다. UI 스레드 전용이다.
class PlantSubgraphPins final {
public:
    PlantSubgraphPins(Allocator& allocator, editor::EditorAssetSession& session,
                      const PlantGraphNodeRegistry& nodes) noexcept;

    PlantSubgraphPins(const PlantSubgraphPins&) = delete;
    PlantSubgraphPins& operator=(const PlantSubgraphPins&) = delete;

    // 가리키는 그래프가 바뀌었는지 본다.
    void Follow() noexcept;

    // revision인 문서에 Update가 할 일이 있는지다.
    bool HasWork(uint64 revision) const noexcept {
        return isDue_ || revision != seenRevision_;
    }

    // 모든 Subgraph 노드를 맞추고 고친 노드의 수를 준다. 고칠 수 있는 모델일 때 부른다. revision은
    // 그 문서의 지금 revision이다. 읽을 수 없는 그래프를 가리키는 노드는 그대로 둔다. 다른 편집이
    // 열려 있으면 아무것도 하지 않고 다음에 다시 한다. 오류: 모델 읽기, 편집의 거절, 할당 실패.
    // 문서와 그래프가 그대로면 되풀이하지 않는다.
    Result<usize> Update(editor::GraphViewModel& model, uint64 revision) noexcept;

    // 세부 정보가 쓰려는 값에 핀을 맞춘다. 그래프를 바꾸는 편집과 핀이 되돌리기 하나가 된다
    // (GraphDetailsArgs::propertyChange). 오류: 할당 실패.
    Result<void> Adjust(editor::GraphNodePropertyChange& change) noexcept;

    // graph를 가리키는 새 노드의 설정이다. 오류: 그래프를 읽지 못함, 할당 실패.
    Result<void> FillNew(AssetId graph, Array<uint8>& properties) noexcept;

    PlantPackageGraphs& Graphs() noexcept {
        return graphs_;
    }

    // 가리키는 그래프가 바뀌었을 때마다 커진다.
    uint64 GraphRevision() const noexcept {
        return graphRevision_;
    }

private:
    // 맞춰 본 노드와 그때의 핀이다.
    struct Handled {
        Guid node{};
        AssetId graph{};
        ContentHash pins{};
    };

    struct Fit {
        explicit Fit(Allocator& allocator) noexcept : properties(allocator) {
        }

        // 고칠 것이 없으면 비었다.
        Array<uint8> properties;
        AssetId graph{};
        // 그래프의 지금 핀이다. 읽지 못했으면 0이다.
        ContentHash pins{};
    };

    Result<void> ReadPins(PlantSubgraphSettings& settings, bool& isChanged,
                          ContentHash& pins) noexcept;
    Result<void> FitNode(const nodegraph::GraphNode& node, Fit& out) noexcept;
    Result<void> Remember(const Guid& node, const Fit& fit) noexcept;
    const Handled* FindHandled(const Guid& node) const noexcept;

    Allocator& allocator_;
    editor::EditorAssetSession& session_;
    const PlantGraphNodeRegistry& nodes_;
    PlantPackageGraphs graphs_;
    // 지운 노드의 것도 남긴다. 지우기를 되돌려도 같은 노드다.
    Array<Handled> handled_;
    uint64 seenRevision_ = 0;
    uint64 assetRevision_ = 0;
    uint64 graphRevision_ = 1;
    bool isDue_ = true;
};

} // namespace rocks::plant

#endif // ROCKS_WITH_EDITOR_DATA
