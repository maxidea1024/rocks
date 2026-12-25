#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Text/NamePool.h>
#include <NodeGraph/GraphDocument.h>
#include <NodeGraph/GraphIdSource.h>
#include <NodeGraph/GraphSchema.h>
#include <NodeGraph/NodeTypeRegistry.h>

namespace rocks::graph_view_bench {

inline constexpr Guid BenchGraphId{0x42454e4348ull, 1};
// 노드 자리의 간격이다(그래프 좌표).
inline constexpr Vec2 BenchNodeSpacing{240, 144};

// 측정 도메인이다(핀 타입은 Float 하나).
class BenchSchema final : public nodegraph::GraphSchema {
public:
    Name Domain() const noexcept override {
        return domain;
    }

    const nodegraph::PinTypeTable& PinTypes() const noexcept override {
        return table_;
    }

    Name domain;

private:
    static constexpr nodegraph::PinTypeInfo Types[] = {{"Float"}};
    nodegraph::PinTypeTable table_{Span<const nodegraph::PinTypeInfo>(Types, 1)};
};

// 측정 문서다. 노드 nodeCount개를 정사각형에 가까운 격자에 놓는다. 노드마다 입력 A는 왼쪽 이웃,
// 입력 B는 왼쪽 위 이웃에서 온다. LongWireStride번째 노드의 B는 첫 열의 노드에서 와서 화면을 길게
// 가로지른다.
struct BenchGraph {
    BenchGraph(Allocator& allocator, uint32 nodeCount) noexcept;

    Guid NodeAt(uint32 index) const noexcept {
        return Guid{0x4e4f4445ull, index + 1};
    }

    uint32 columns = 0;
    NamePool names;
    BenchSchema schema;
    nodegraph::NodeTypeRegistry registry;
    nodegraph::GraphDocument document;
    nodegraph::GraphDocumentLayout layout;
    nodegraph::SeededGraphIdSource ids;
    bool ok = false;

private:
    bool Setup(Allocator& allocator, uint32 nodeCount) noexcept;
};

} // namespace rocks::graph_view_bench
