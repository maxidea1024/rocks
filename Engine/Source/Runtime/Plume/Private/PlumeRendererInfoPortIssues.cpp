#include "PlumeRendererInfoPortIssues.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Meta/GeneratedType.h>
#include <Object/ObjectRegistry.h>
#include <Plume/MeshRendererInfoPort.generated.h>
#include <Plume/MeshRendererInfoPort.h>
#include <Plume/PlumePortIssue.h>
#include <Plume/PlumePortIssueContext.h>
#include <Plume/PlumeMeshRendererProperties.generated.h>
#include <Plume/PlumeMeshRendererProperties.h>
#include <Plume/PlumeRendererInfoIssues.h>
#include <Plume/PlumeRendererProperties.generated.h>
#include <Plume/PlumeRendererProperties.h>
#include <Plume/RendererInfoPortBase.generated.h>
#include <Plume/PlumeSpriteRendererProperties.generated.h>
#include <Plume/PlumeSpriteRendererProperties.h>
#include <Plume/RendererInfoPortBase.h>
#include <Plume/SpriteRendererInfoPort.generated.h>
#include <Plume/SpriteRendererInfoPort.h>

// 렌더러 정보 포트의 문제 수집과 고침이다(Docs/Design/Plume/09-DataPorts/
// 09.23-Pu8hExternalPortAndIssues.ko.md 9.23.3절, 판정은 09.14-Pu8f3RendererInfoPorts.ko.md
// 9.14.7절).
namespace rocks::detail {

namespace {

// 포트가 고른 렌더러 handle이다(빈 참조면 null).
Result<ObjectHandle> PortRenderer(const PlumePortIssueContext& context) noexcept {
    auto borrowed = context.registry.Resolve<RendererInfoPortBase>(context.access, context.port);
    if (!borrowed) {
        return Result<ObjectHandle>::Failure(borrowed.Error());
    }

    auto read = borrowed.Value().Get();
    if (!read) {
        return Result<ObjectHandle>::Failure(read.Error());
    }

    return Result<ObjectHandle>::Success(read.Value()->RendererHandle());
}

// T 포트의 렌더러 참조 field를 비운다.
template <class Port, class Field>
Result<void> ClearRenderer(const PlumePortIssueContext& context, Field Port::* field) noexcept {
    auto borrowed = context.registry.ResolveForWrite<Port>(context.access, context.port);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    auto write = borrowed.Value().Get();
    if (!write) {
        return Result<void>::Failure(write.Error());
    }

    return context.registry.SetReference(context.access, context.port, write.Value()->*field,
                                         ObjectHandle{});
}

} // namespace

Result<void> CollectRendererInfoPortIssues(const PlumePortIssueContext& context,
                                           Array<PlumePortIssue>& out) noexcept {
    Array<PlumeRendererInfoIssue> issues(out.GetAllocator());
    if (auto checked = PlumeRendererInfoIssues(context.registry, context.access, context.port,
                                               context.system, issues);
        !checked) {
        return checked;
    }

    for (const PlumeRendererInfoIssue& issue : issues) {
        auto added = out.TryEmplaceBack(out.GetAllocator());
        if (!added) {
            return Result<void>::Failure(added.Error());
        }

        added.Value()->kind = RendererInfoIssueKindNumber(issue.kind);
    }

    return Result<void>::Success();
}

Result<void> FixRendererInfoDisabled(const PlumePortIssueContext& context,
                                     const PlumePortIssue&) noexcept {
    auto renderer = PortRenderer(context);
    if (!renderer) {
        return Result<void>::Failure(renderer.Error());
    }

    if (renderer.Value().IsNull()) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    auto borrowed =
        context.registry.ResolveForWrite<PlumeRendererProperties>(context.access, renderer.Value());
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    auto write = borrowed.Value().Get();
    if (!write) {
        return Result<void>::Failure(write.Error());
    }

    write.Value()->enabled = true;
    return Result<void>::Success();
}

Result<void> FixSpriteRendererInfoOrphaned(const PlumePortIssueContext& context,
                                           const PlumePortIssue&) noexcept {
    return ClearRenderer(context, &SpriteRendererInfoPort::spriteRenderer);
}

Result<void> FixMeshRendererInfoOrphaned(const PlumePortIssueContext& context,
                                         const PlumePortIssue&) noexcept {
    return ClearRenderer(context, &MeshRendererInfoPort::meshRenderer);
}

} // namespace rocks::detail

#endif
