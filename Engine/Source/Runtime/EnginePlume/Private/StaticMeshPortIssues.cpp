#include <EnginePlume/StaticMeshPortIssues.h>

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <EnginePlume/StaticMeshPort.generated.h>
#include <EnginePlume/StaticMeshPort.h>
#include <Meta/GeneratedType.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeLease.h>

// StaticMesh 포트의 편집기 문제 판정이다(Docs/Design/Plume/09-DataPorts/
// 09.20.10-Pu8g3EditorTestsDecisions.ko.md 9.20.10절 — UE GetFeedback 3342).
namespace rocks {

Result<void> StaticMeshPortIssues(ObjectRegistry& registry, const ObjectAccessContext& access,
                                  ObjectHandle port, Array<StaticMeshPortIssue>& out) noexcept {
    if (port.IsNull()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto type = registry.AcquireType(access, port);
    if (!type) {
        return Result<void>::Failure(type.Error());
    }

    if (type.Value().Id() != TypeIdOf<StaticMeshPort>()) {
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    auto borrowed = registry.Resolve<StaticMeshPort>(access, port);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    auto read = borrowed.Value().Get();
    if (!read) {
        return Result<void>::Failure(read.Error());
    }

    const StaticMeshPort& settings = *read.Value();
    // UE는 로드된 Actor·미리보기 메시만 있음으로 본다. 판정은 로드하지 않으므로 빈 참조만
    // 본다(PUD361).
    if (settings.sourceActor.IsNull() && settings.defaultMesh.IsNull() &&
        settings.previewMesh.IsNull()) {
        if (auto added = out.TryPushBack(StaticMeshPortIssue{StaticMeshPortIssueKind::NoMesh});
            !added) {
            return added;
        }
    }

    if (settings.sourceMode == PlumeStaticMeshSourceMode::Default &&
        !settings.defaultMesh.IsNull()) {
        if (auto added =
                out.TryPushBack(StaticMeshPortIssue{StaticMeshPortIssueKind::DefaultMeshUnused});
            !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks

#endif
