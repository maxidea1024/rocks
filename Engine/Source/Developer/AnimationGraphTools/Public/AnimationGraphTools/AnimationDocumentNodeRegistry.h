#pragma once

#include <AnimationGraph/AnimationNodeRegistry.h>
#include <AnimationGraphTools/AnimationGraphCatalog.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/NamePool.h>
#include <NodeGraph/NodeTypeRegistry.h>

namespace rocks {

// 애니메이션 그래프만 등록한 NodeTypeRegistry다. 문서가 쓰는 NamePool마다 하나를 만든다. 쿠킹,
// 시험, 명령줄 도구가 쓴다. 편집기는 앱의 등록표에 AnimationGraphCatalog를 등록한다.
//
// 사용 예:
//   AnimationDocumentNodeRegistry nodes(allocator, *registry.Names(), EngineAnimationNodes());
//   if (auto ready = nodes.Update(); !ready) { return ready; }
//   compile({... .registry = nodes.Registry(), .catalog = nodes.Catalog()});
class ROCKS_ANIMATIONGRAPHTOOLS_API AnimationDocumentNodeRegistry {
public:
    AnimationDocumentNodeRegistry(Allocator& allocator, NamePool& names,
                                  const AnimationNodeRegistry& nodes) noexcept
        : names_(names), registry_(allocator, names), catalog_(allocator, nodes) {
    }

    ~AnimationDocumentNodeRegistry() noexcept;

    AnimationDocumentNodeRegistry(const AnimationDocumentNodeRegistry&) = delete;
    AnimationDocumentNodeRegistry& operator=(const AnimationDocumentNodeRegistry&) = delete;

    // 처음에는 등록하고, 그 뒤로는 실행 등록표의 바뀐 것을 맞춘다. 문서를 쓰기 전에 부른다.
    // 오류: 등록과 할당의 오류. 실패한 뒤에 다시 부를 수 있다.
    Result<void> Update() noexcept;

    nodegraph::NodeTypeRegistry& Registry() noexcept {
        return registry_;
    }

    const nodegraph::NodeTypeRegistry& Registry() const noexcept {
        return registry_;
    }

    const AnimationGraphCatalog& Catalog() const noexcept {
        return catalog_;
    }

    NamePool& Names() const noexcept {
        return names_;
    }

private:
    NamePool& names_;
    nodegraph::NodeTypeRegistry registry_;
    AnimationGraphCatalog catalog_;
    bool initialized_ = false;
};

} // namespace rocks
