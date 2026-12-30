#include <Plume/PlumeRendererInfoIssues.h>

#include <Meta/GeneratedType.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeLease.h>
#include <Plume/PlumeEmitterVersion.generated.h>
#include <Plume/PlumeEmitterVersion.h>
#include <Plume/PlumeRendererInSystem.h>
#include <Plume/PlumeRendererProperties.generated.h>
#include <Plume/PlumeRendererProperties.h>
#include <Plume/PlumeSystem.generated.h>
#include <Plume/RendererInfoPortBase.generated.h>
#include <Plume/RendererInfoPortBase.h>

// 렌더러 정보 포트의 편집기 문제 판정이다(Docs/Design/Plume/09-DataPorts/
// 09.14-Pu8f3RendererInfoPorts.ko.md 9.14.7절 — UE GetFeedback).
namespace rocks {

namespace {

// 참조가 깨져 빌리지 못한 오류인가(BrokenReference 문제 — 다른 오류는 함수의 오류).
bool IsBrokenReference(ErrorCode error) noexcept {
    return error == ErrorCode::NotFound || error == ErrorCode::StaleHandle ||
           error == ErrorCode::Destroyed;
}

// renderer가 Outer 판의 renderers에 있는가(UE IsContainedInEmitterRendererArray). Outer가 판이
// 아니면 거짓이다.
Result<bool> RendererInOuterVersion(ObjectRegistry& registry, const ObjectAccessContext& access,
                                    ObjectHandle renderer) noexcept {
    auto outer = registry.GetOuter(access, renderer);
    if (!outer) {
        return Result<bool>::Failure(outer.Error());
    }

    if (outer.Value().IsNull()) {
        return Result<bool>::Success(false);
    }

    auto outerType = registry.AcquireType(access, outer.Value());
    if (!outerType) {
        return Result<bool>::Failure(outerType.Error());
    }

    if (outerType.Value().Id() != TypeIdOf<PlumeEmitterVersion>()) {
        return Result<bool>::Success(false);
    }

    auto borrowed = registry.Resolve<PlumeEmitterVersion>(access, outer.Value());
    if (!borrowed) {
        return Result<bool>::Failure(borrowed.Error());
    }

    auto read = borrowed.Value().Get();
    if (!read) {
        return Result<bool>::Failure(read.Error());
    }

    const PlumeEmitterVersion& version = *read.Value();
    for (usize index = 0; index < version.renderers.Size(); ++index) {
        if (version.renderers[index] == renderer) {
            return Result<bool>::Success(true);
        }
    }

    return Result<bool>::Success(false);
}

Result<void> Add(Array<PlumeRendererInfoIssue>& out, PlumeRendererInfoIssueKind kind) noexcept {
    return out.TryPushBack(PlumeRendererInfoIssue{kind});
}

} // namespace

Result<void> PlumeRendererInfoIssues(ObjectRegistry& registry, const ObjectAccessContext& access,
                                     ObjectHandle port, ObjectHandle system,
                                     Array<PlumeRendererInfoIssue>& out) noexcept {
    if (port.IsNull()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (!system.IsNull()) {
        auto systemType = registry.AcquireType(access, system);
        if (!systemType) {
            return Result<void>::Failure(systemType.Error());
        }

        if (systemType.Value().Id() != TypeIdOf<PlumeSystem>()) {
            return Result<void>::Failure(ErrorCode::TypeMismatch);
        }
    }

    ObjectHandle renderer;
    {
        auto borrowed = registry.Resolve<RendererInfoPortBase>(access, port);
        if (!borrowed) {
            return Result<void>::Failure(borrowed.Error());
        }

        auto read = borrowed.Value().Get();
        if (!read) {
            return Result<void>::Failure(read.Error());
        }

        renderer = read.Value()->RendererHandle();
    }

    if (renderer.IsNull()) {
        return Add(out, PlumeRendererInfoIssueKind::NoRenderer);
    }

    {
        auto borrowed = registry.Resolve<PlumeRendererProperties>(access, renderer);
        if (!borrowed) {
            if (IsBrokenReference(borrowed.Error())) {
                return Add(out, PlumeRendererInfoIssueKind::BrokenReference);
            }

            return Result<void>::Failure(borrowed.Error());
        }

        auto read = borrowed.Value().Get();
        if (!read) {
            return Result<void>::Failure(read.Error());
        }

        if (!read.Value()->enabled) {
            return Add(out, PlumeRendererInfoIssueKind::RendererDisabled);
        }
    }

    auto contained = RendererInOuterVersion(registry, access, renderer);
    if (!contained) {
        return Result<void>::Failure(contained.Error());
    }

    if (!contained.Value()) {
        return Add(out, PlumeRendererInfoIssueKind::RendererOrphaned);
    }

    if (system.IsNull()) {
        return Result<void>::Success();
    }

    auto inside = PlumeRendererInSystem(registry, access, system, renderer);
    if (!inside) {
        return Result<void>::Failure(inside.Error());
    }

    if (!inside.Value()) {
        return Add(out, PlumeRendererInfoIssueKind::RendererOutsideSystem);
    }

    return Result<void>::Success();
}

} // namespace rocks
