#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/NamePool.h>
#include <NodeGraph/NodeTypeRegistry.h>
#include <SoundGraphTools/SoundGraphCatalog.h>

// 문서의 NamePool 위에 노드 등록표와 Sound 도메인 등록을 함께 쥔다(Docs/Design/AudioSystem
// 3.57.18절). 쿠킹 처리기·편집 도구가 그 Registry NamePool로 하나 만들어 컴파일에 쓴다.
//
// 사용 예:
//   SoundGraphNodeRegistry nodes(allocator, *registry.Names());
//   if (auto ready = nodes.Initialize(); !ready) { ... }
//   const SoundGraphCompileInput input{document, nodes.Registry(), nodes.Catalog(), nodes.Names(),
//                                      clipIds, assetId};
//
// 수명: allocator·names는 이 값보다 오래 산다. 소멸자가 등록을 푼다.
namespace rocks::soundgraph {

class ROCKS_SOUNDGRAPHTOOLS_API SoundGraphNodeRegistry {
public:
    SoundGraphNodeRegistry(Allocator& allocator, NamePool& names) noexcept;
    ~SoundGraphNodeRegistry() noexcept;

    SoundGraphNodeRegistry(const SoundGraphNodeRegistry&) = delete;
    SoundGraphNodeRegistry& operator=(const SoundGraphNodeRegistry&) = delete;

    // 등록표를 초기화하고 Sound 도메인을 등록한다. 오류: NodeTypeRegistry::Initialize·
    // SoundGraphCatalog::Register의 오류.
    Result<void> Initialize() noexcept;

    const nodegraph::NodeTypeRegistry& Registry() const noexcept {
        return registry_;
    }

    // 바꿀 수 있는 등록표다. 그래프 편집 세션의 결합(GraphBinding)이 요구한다. 종류를 더하거나 빼지
    // 않는다.
    nodegraph::NodeTypeRegistry& MutableRegistry() noexcept {
        return registry_;
    }

    const SoundGraphCatalog& Catalog() const noexcept {
        return catalog_;
    }

    NamePool& Names() const noexcept {
        return *names_;
    }

private:
    NamePool* names_;
    nodegraph::NodeTypeRegistry registry_;
    SoundGraphCatalog catalog_;
};

} // namespace rocks::soundgraph
