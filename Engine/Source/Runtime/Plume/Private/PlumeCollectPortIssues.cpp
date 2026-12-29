#include "PlumeLog.h"

#include <Base/Compiler.h>
#include <Plume/PlumeCollectPortIssues.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Diagnostics/Log.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeLease.h>
#include <Plume/PlumeCompiledSystemData.h>
#include <Plume/PlumePortRegistry.h>
#include <Plume/PlumeTypeRegistry.h>

// 포트 편집기 문제 모으기다(Docs/Design/Plume/09-DataPorts/09.23-Pu8hExternalPortAndIssues.ko.md
// 9.23.2절 — PUD413).
namespace rocks {

Result<void> PlumeCollectPortIssues(const PlumePortIssueContext& context,
                                    Array<PlumePortIssue>& out) noexcept {
    if (context.port.IsNull()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (context.source != PlumePortIssueNoSource &&
        (context.compiled == nullptr || context.source >= context.compiled->portSources.Size())) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto lease = context.registry.AcquireType(context.access, context.port);
    if (!lease) {
        return Result<void>::Failure(lease.Error());
    }

    auto type = PlumePortRegistry::FindByObjectType(lease.Value().Id());
    if (!type) {
        return Result<void>::Failure(type.Error());
    }

    if (context.source != PlumePortIssueNoSource &&
        context.compiled->portSources[context.source].type != type.Value()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const PlumePortClassDesc* desc = PlumePortRegistry::Find(type.Value());
    if (desc == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (desc->collectIssues == nullptr) {
        return Result<void>::Success();
    }

    const usize start = out.Size();
    if (auto collected = desc->collectIssues(context, out); !collected) {
        // 오류 때 out에 남는 앞 문제도 포트 타입을 단다(FindIssueKind로 글을 찾을 수 있게).
        for (usize index = start; index < out.Size(); ++index) {
            out[index].portType = type.Value();
        }

        return collected;
    }

    for (usize index = start; index < out.Size(); ++index) {
        PlumePortIssue& issue = out[index];
        issue.portType = type.Value();
        if (PlumePortRegistry::FindIssueKind(type.Value(), issue.kind) != nullptr) {
            continue;
        }

        // 외부 포트의 잘못으로 편집기를 끝내지 않는다(명시 오류 — 9.23.2절).
        Log::Error(LogPlume,
                   "Plume port {Class} reported issue kind {Kind} that its descriptor does not "
                   "list",
                   PlumeTypeRegistry::Name(type.Value()), issue.kind);
        if (auto removed = out.TryRemoveAt(start, out.Size() - start); !removed) {
            return removed;
        }

        return Result<void>::Failure(ErrorCode::NotFound);
    }

    return Result<void>::Success();
}

} // namespace rocks

#endif
