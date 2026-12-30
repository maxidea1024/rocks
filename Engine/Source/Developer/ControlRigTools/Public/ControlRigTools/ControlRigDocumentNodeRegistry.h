#pragma once

#include <ControlRig/RigNodeRegistry.h>
#include <ControlRigTools/ControlRigCatalog.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/NamePool.h>
#include <NodeGraph/NodeTypeRegistry.h>

namespace rocks {

// rig 문서만 다루는 도구가 쓰는 노드 종류 등록표와 catalog의 묶음이다. 여러 도메인의 등록표를 이미
// 가진 편집기는 ControlRigCatalog를 바로 쓴다.
//
// 사용 예:
//   ControlRigDocumentNodeRegistry nodes(allocator, names, EngineRigNodes());
//   if (auto updated = nodes.Update(); !updated) { return updated; }
//
// 스레드와 수명은 ControlRigCatalog와 같다. 없애면 등록도 풀린다.
class ROCKS_CONTROLRIGTOOLS_API ControlRigDocumentNodeRegistry {
public:
    ControlRigDocumentNodeRegistry(Allocator& allocator, NamePool& names,
                                   const RigNodeRegistry& nodes) noexcept
        : names_(names), registry_(allocator, names), catalog_(allocator, nodes) {
    }

    ~ControlRigDocumentNodeRegistry() noexcept;

    ControlRigDocumentNodeRegistry(const ControlRigDocumentNodeRegistry&) = delete;
    ControlRigDocumentNodeRegistry& operator=(const ControlRigDocumentNodeRegistry&) = delete;

    // 처음이면 등록하고, 그 뒤에는 실행 등록표에 맞춘다. 오류는 ControlRigCatalog와 같다.
    Result<void> Update() noexcept;

    nodegraph::NodeTypeRegistry& Registry() noexcept {
        return registry_;
    }

    const nodegraph::NodeTypeRegistry& Registry() const noexcept {
        return registry_;
    }

    const ControlRigCatalog& Catalog() const noexcept {
        return catalog_;
    }

    NamePool& Names() const noexcept {
        return names_;
    }

private:
    NamePool& names_;
    nodegraph::NodeTypeRegistry registry_;
    ControlRigCatalog catalog_;
    bool initialized_ = false;
};

} // namespace rocks
