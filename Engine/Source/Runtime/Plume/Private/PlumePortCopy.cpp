#include <Plume/PlumePortCopy.h>

#include "PlumeLog.h"

#include <Core/Diagnostics/Log.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeLease.h>
#include <Plume/PlumeDataPort.generated.h>
#include <Plume/PlumePortCopySource.h>
#include <Plume/PlumePortCopyTarget.h>

namespace rocks {

namespace {

Result<void> PortCopyFail(ErrorCode error, const char* cause) noexcept {
    Log::Error(LogPlume, "Plume port copy failed: {Cause} ({Error})", cause, ErrorCodeName(error));
    return Result<void>::Failure(error);
}

} // namespace

Result<void> PlumeCopyPort(ObjectRegistry& registry, const ObjectAccessContext& access,
                           ObjectHandle source, ObjectHandle destination) noexcept {
    return PlumeCopyPort(PlumePortCopySource{registry, access, source},
                         PlumePortCopyTarget{registry, access, destination, nullptr});
}

Result<void> PlumeCopyPort(const PlumePortCopySource& source,
                           const PlumePortCopyTarget& target) noexcept {
    if (&source.registry == &target.registry && source.object == target.destination) {
        return PortCopyFail(ErrorCode::InvalidArgument,
                            "the source and destination are one object");
    }

    // 원본은 원본 문맥 범위에서, 대상은 대상 문맥 범위에서 빌린다(다른 Registry면 부른 쪽 범위가
    // 다른 문맥일 수 있다 — Borrow 포인터는 그 문맥 범위에서만 얻는다). 범위는 역순으로 닫힌다.
    ObjectAccessScope sourceScope(source.access);
    auto sourceType = source.registry.AcquireType(source.access, source.object);
    if (!sourceType) {
        return PortCopyFail(sourceType.Error(), "the source port class could not be read");
    }

    // class 대조를 Borrow보다 먼저 한다(포트가 아닌 원본도 TypeMismatch — 헤더 오류 목록).
    auto destinationType = target.registry.AcquireType(target.access, target.destination);
    if (!destinationType) {
        return PortCopyFail(destinationType.Error(),
                            "the destination port class could not be read");
    }

    if (sourceType.Value().Id() != destinationType.Value().Id()) {
        return PortCopyFail(ErrorCode::TypeMismatch, "the objects have different classes");
    }

    auto read = source.registry.Resolve<PlumeDataPort>(source.access, source.object);
    if (!read) {
        return PortCopyFail(read.Error(), "the source port could not be borrowed");
    }

    auto from = read.Value().Get();
    if (!from) {
        return PortCopyFail(from.Error(), "the source object is not a data port");
    }

    ObjectAccessScope targetScope(target.access);
    auto write = target.registry.ResolveForWrite<PlumeDataPort>(target.access, target.destination);
    if (!write) {
        return PortCopyFail(write.Error(), "the destination port could not be borrowed for write");
    }

    auto to = write.Value().Get();
    if (!to) {
        return PortCopyFail(to.Error(), "the destination object is not a data port");
    }

    const PlumePortCopyTarget inner{target.registry, target.access, target.destination,
                                    &source.registry};
    if (auto copied = from.Value()->CopyToInternal(inner, *to.Value()); !copied) {
        return PortCopyFail(copied.Error(), "the port class could not copy its fields");
    }

    if (!from.Value()->Equals(*to.Value())) {
        return PortCopyFail(ErrorCode::Unsupported, "the port class did not copy every field");
    }

    return Result<void>::Success();
}

} // namespace rocks
