#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/NamePool.h>
#include <NodeGraph/NodeTypeRegistry.h>
#include <PlantGraphTools/Graph/PlantGraphCatalog.h>

// 문서의 NamePool 위에 노드 등록표와 `Plant` 도메인 등록을 함께
// 쥔다(Docs/Design/Foliage 15.4절). 편집기와 도구가 그 NamePool마다 하나 만든다.
//
// 사용 예:
//   PlantGraphNodeRegistry nodes(allocator, names);
//   if (auto ready = nodes.Initialize(); !ready) { ... }
//   plan.Build(nodes, objects, access, document, targets, problems);
//
// 수명: allocator와 names는 이 값보다 오래 산다. 소멸자가 등록을 푼다.
namespace rocks::plant {

class ROCKS_PLANTGRAPHTOOLS_API PlantGraphNodeRegistry {
public:
    PlantGraphNodeRegistry(Allocator& allocator, NamePool& names) noexcept;
    ~PlantGraphNodeRegistry() noexcept;

    PlantGraphNodeRegistry(const PlantGraphNodeRegistry&) = delete;
    PlantGraphNodeRegistry& operator=(const PlantGraphNodeRegistry&) = delete;

    // 등록표를 초기화하고 도메인을 등록한다. 오류: NodeTypeRegistry::Initialize와
    // PlantGraphCatalog::Register의 오류.
    Result<void> Initialize() noexcept;

    const nodegraph::NodeTypeRegistry& Registry() const noexcept {
        return registry_;
    }

    // 바꿀 수 있는 등록표다. 그래프 편집 세션의 결합(GraphBinding)이 요구한다. 종류를 더하거나 빼지
    // 않는다.
    nodegraph::NodeTypeRegistry& MutableRegistry() noexcept {
        return registry_;
    }

    const PlantGraphCatalog& Catalog() const noexcept {
        return catalog_;
    }

    NamePool& Names() const noexcept {
        return *names_;
    }

private:
    NamePool* names_;
    nodegraph::NodeTypeRegistry registry_;
    PlantGraphCatalog catalog_;
};

} // namespace rocks::plant
