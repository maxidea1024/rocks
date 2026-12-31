#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/NamePool.h>
#include <NodeGraph/NodeTypeRegistry.h>
#include <TextureGraphTools/TextureGraphCatalog.h>

// 문서의 NamePool 위에 노드 등록표와 `Texture` 도메인 등록을 함께
// 쥔다(Docs/Design/TextureGraph.ko.md 4.2절). 편집기와 도구가 그 NamePool마다 하나 만든다.
//
// 사용 예:
//   TextureGraphNodeRegistry nodes(allocator, names);
//   if (auto ready = nodes.Initialize(); !ready) { ... }
//   TextureGraphEvaluator evaluator(allocator, nodes);
//
// 수명: allocator와 names는 이 값보다 오래 산다. 소멸자가 등록을 푼다.
namespace rocks::texturegraph {

class ROCKS_TEXTUREGRAPHTOOLS_API TextureGraphNodeRegistry {
public:
    TextureGraphNodeRegistry(Allocator& allocator, NamePool& names) noexcept;
    ~TextureGraphNodeRegistry() noexcept;

    TextureGraphNodeRegistry(const TextureGraphNodeRegistry&) = delete;
    TextureGraphNodeRegistry& operator=(const TextureGraphNodeRegistry&) = delete;

    // 등록표를 초기화하고 도메인을 등록한다. 오류: NodeTypeRegistry::Initialize와
    // TextureGraphCatalog::Register의 오류.
    Result<void> Initialize() noexcept;

    const nodegraph::NodeTypeRegistry& Registry() const noexcept {
        return registry_;
    }

    // 바꿀 수 있는 등록표다. 그래프 편집 세션의 결합(GraphBinding)이 요구한다. 종류를 더하거나 빼지
    // 않는다.
    nodegraph::NodeTypeRegistry& MutableRegistry() noexcept {
        return registry_;
    }

    const TextureGraphCatalog& Catalog() const noexcept {
        return catalog_;
    }

    NamePool& Names() const noexcept {
        return *names_;
    }

private:
    NamePool* names_;
    nodegraph::NodeTypeRegistry registry_;
    TextureGraphCatalog catalog_;
};

} // namespace rocks::texturegraph
