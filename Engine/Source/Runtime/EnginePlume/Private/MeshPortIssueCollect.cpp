#include "MeshPortIssueCollect.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <EnginePlume/SkeletalMeshPort.generated.h>
#include <EnginePlume/SkeletalMeshPort.h>
#include <EnginePlume/SkeletalMeshPortIssues.h>
#include <EnginePlume/StaticMeshPort.generated.h>
#include <EnginePlume/StaticMeshPort.h>
#include <EnginePlume/StaticMeshPortIssues.h>
#include <Meta/GeneratedType.h>
#include <Object/ObjectRegistry.h>
#include <Plume/PlumePortIssue.h>
#include <Plume/PlumePortIssueContext.h>

// 메시 포트의 문제 수집과 고침이다(Docs/Design/Plume/09-DataPorts/
// 09.23-Pu8hExternalPortAndIssues.ko.md 9.23.3절).
namespace rocks::detail {

namespace {

// 같은 모듈의 다른 파일과 unity 빌드에서 이름이 겹치지 않게 묶는다.
namespace mesh_port_issue_collect {

// Port의 defaultMesh를 비운다.
template <class Port>
Result<void> ClearDefaultMesh(const PlumePortIssueContext& context) noexcept {
    auto borrowed = context.registry.ResolveForWrite<Port>(context.access, context.port);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    auto write = borrowed.Value().Get();
    if (!write) {
        return Result<void>::Failure(write.Error());
    }

    if (write.Value()->defaultMesh.IsNull()) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    return write.Value()->defaultMesh.TryAssign(AssetId{}, StringView());
}

} // namespace mesh_port_issue_collect

} // namespace

Result<void> CollectStaticMeshPortIssues(const PlumePortIssueContext& context,
                                         Array<PlumePortIssue>& out) noexcept {
    Array<StaticMeshPortIssue> issues(out.GetAllocator());
    if (auto checked = StaticMeshPortIssues(context.registry, context.access, context.port, issues);
        !checked) {
        return checked;
    }

    for (const StaticMeshPortIssue& issue : issues) {
        auto added = out.TryEmplaceBack(out.GetAllocator());
        if (!added) {
            return Result<void>::Failure(added.Error());
        }

        added.Value()->kind = static_cast<uint32>(issue.kind);
    }

    return Result<void>::Success();
}

Result<void> CollectSkeletalMeshPortIssues(const PlumePortIssueContext& context,
                                           Array<PlumePortIssue>& out) noexcept {
    Array<SkeletalMeshPortIssue> issues(out.GetAllocator());
    if (auto checked = SkeletalMeshPortIssues(context.registry, context.access, context.port,
                                              SkeletalMeshPortIssueMesh{}, issues);
        !checked) {
        return checked;
    }

    for (const SkeletalMeshPortIssue& issue : issues) {
        auto added = out.TryEmplaceBack(out.GetAllocator());
        if (!added) {
            return Result<void>::Failure(added.Error());
        }

        added.Value()->kind = static_cast<uint32>(issue.kind);
        if (auto copied = added.Value()->detail.TryAssign(issue.detail.View()); !copied) {
            // detail 없는 문제를 남기지 않는다(앞 문제까지만 남긴다).
            if (auto popped = out.TryPopBack(); !popped) {
                return Result<void>::Failure(popped.Error());
            }

            return copied;
        }
    }

    return Result<void>::Success();
}

Result<void> FixStaticMeshDefaultMeshUnused(const PlumePortIssueContext& context,
                                            const PlumePortIssue&) noexcept {
    return mesh_port_issue_collect::ClearDefaultMesh<StaticMeshPort>(context);
}

Result<void> FixSkeletalMeshDefaultMeshUnused(const PlumePortIssueContext& context,
                                              const PlumePortIssue&) noexcept {
    return mesh_port_issue_collect::ClearDefaultMesh<SkeletalMeshPort>(context);
}

} // namespace rocks::detail

#endif
