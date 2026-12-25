#include <Core/Memory/SystemAllocator.h>
#include <Meta/GeneratedType.h>
#include <NodeGraph/NodePropertyReader.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeLease.h>
#include <Plume/PlumePortRegistry.h>
#include <Plume/PlumeTypeRegistry.h>
#include <PlumeSchema/PlumeInputNodeProperties.generated.h>
#include <PlumeSchema/PlumeNodeKind.h>
#include <PlumeSchema/PlumePortDefaults.h>

// 그래프 주인 portDefaults 검사다(Docs/Design/Plume/09-DataPorts/09.7-Pu8aPortFoundation.ko.md
// 9.7.4절).
namespace rocks {

namespace plume_port_defaults {

namespace {

const nodegraph::GraphNode* FindNode(const nodegraph::GraphDocument& document, Guid id) noexcept {
    for (const nodegraph::Graph& graph : document.graphs) {
        for (const nodegraph::GraphNode& node : graph.nodes) {
            if (node.id == id) {
                return &node;
            }
        }
    }

    return nullptr;
}

// Input 노드 타입의 포트 서술이다(포트 타입이 아니면 null).
Result<const PlumePortClassDesc*> InputPortDesc(const nodegraph::GraphNode& node) noexcept {
    SystemAllocator scratch;
    auto reader = nodegraph::NodePropertyReader::Open(
        scratch, node.properties.bytes.View(), GeneratedType<PlumeInputNodeProperties>::Schema());
    if (!reader) {
        return Result<const PlumePortClassDesc*>::Failure(reader.Error());
    }

    auto typeText = reader.Value().ReadText("type");
    if (!typeText) {
        return Result<const PlumePortClassDesc*>::Failure(typeText.Error());
    }

    auto type = PlumeTypeRegistry::Find(typeText.Value());
    return Result<const PlumePortClassDesc*>::Success(type ? PlumePortRegistry::Find(type.Value())
                                                           : nullptr);
}

// 원소 하나의 첫 문제다. 문제가 없으면 거짓이다.
Result<bool> CheckEntry(const nodegraph::GraphDocument& document,
                        const StructRefArray<PlumeGraphPortDefault>& defaults, usize index,
                        ObjectRegistry& registry, Name inputType,
                        PlumePortDefaultIssueKind& kind) noexcept {
    const PlumeGraphPortDefault& entry = defaults[index];
    for (usize earlier = 0; earlier < index; ++earlier) {
        if (defaults[earlier].node == entry.node) {
            kind = PlumePortDefaultIssueKind::Duplicate;
            return Result<bool>::Success(true);
        }
    }

    const nodegraph::GraphNode* node = FindNode(document, entry.node);
    if (node == nullptr) {
        kind = PlumePortDefaultIssueKind::NodeMissing;
        return Result<bool>::Success(true);
    }

    if (inputType.IsNone() || node->type != inputType) {
        kind = PlumePortDefaultIssueKind::NotInput;
        return Result<bool>::Success(true);
    }

    auto desc = InputPortDesc(*node);
    if (!desc) {
        return Result<bool>::Failure(desc.Error());
    }

    if (desc.Value() == nullptr) {
        kind = PlumePortDefaultIssueKind::NotPortType;
        return Result<bool>::Success(true);
    }

    const ObjectHandle port = entry.port.Handle();
    if (port.IsNull()) {
        kind = PlumePortDefaultIssueKind::Null;
        return Result<bool>::Success(true);
    }

    auto type = registry.AcquireType(registry.OwnerAccess(), port);
    if (!type) {
        // 살아 있지 않은 대상만 진단이다. 그 밖(스레드·문맥·종료·할당)은 부르는 쪽 오류다.
        const ErrorCode error = type.Error();
        if (error != ErrorCode::StaleHandle && error != ErrorCode::Destroyed &&
            error != ErrorCode::NotFound) {
            return Result<bool>::Failure(error);
        }

        kind = PlumePortDefaultIssueKind::Null;
        return Result<bool>::Success(true);
    }

    if (type.Value().Id() != desc.Value()->objectType) {
        kind = PlumePortDefaultIssueKind::ClassMismatch;
        return Result<bool>::Success(true);
    }

    return Result<bool>::Success(false);
}

} // namespace

} // namespace plume_port_defaults

Result<void> PlumeCheckPortDefaults(const nodegraph::GraphDocument& document,
                                    const StructRefArray<PlumeGraphPortDefault>& defaults,
                                    ObjectRegistry& registry,
                                    Array<PlumePortDefaultIssue>& out) noexcept {
    NamePool* names = registry.Names();
    if (names == nullptr) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    Name inputType;
    auto found = names->TryFind(PlumeNodeTypeName(PlumeNodeKind::Input));
    if (found) {
        inputType = found.Value();
    } else if (found.Error() != ErrorCode::NotFound) {
        return Result<void>::Failure(found.Error());
    }

    for (usize index = 0; index < defaults.Size(); ++index) {
        PlumePortDefaultIssueKind kind = PlumePortDefaultIssueKind::NodeMissing;
        auto checked =
            plume_port_defaults::CheckEntry(document, defaults, index, registry, inputType, kind);
        if (!checked) {
            return Result<void>::Failure(checked.Error());
        }

        if (!checked.Value()) {
            continue;
        }

        PlumePortDefaultIssue issue;
        issue.index = index;
        issue.node = defaults[index].node;
        issue.kind = kind;
        if (auto pushed = out.TryPushBack(issue); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
