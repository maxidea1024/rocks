#include <Plume/PlumePortCopy.h>

#include "PlumeLog.h"

#include <Core/Diagnostics/Log.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeLease.h>
#include <Plume/PlumeDataPort.generated.h>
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
    if (source == destination) {
        return PortCopyFail(ErrorCode::InvalidArgument,
                            "the source and destination are one object");
    }

    auto sourceType = registry.AcquireType(access, source);
    if (!sourceType) {
        return PortCopyFail(sourceType.Error(), "the source port class could not be read");
    }

    auto destinationType = registry.AcquireType(access, destination);
    if (!destinationType) {
        return PortCopyFail(destinationType.Error(),
                            "the destination port class could not be read");
    }

    if (sourceType.Value().Id() != destinationType.Value().Id()) {
        return PortCopyFail(ErrorCode::TypeMismatch, "the objects have different classes");
    }

    auto read = registry.Resolve<PlumeDataPort>(access, source);
    if (!read) {
        return PortCopyFail(read.Error(), "the source port could not be borrowed");
    }

    auto write = registry.ResolveForWrite<PlumeDataPort>(access, destination);
    if (!write) {
        return PortCopyFail(write.Error(), "the destination port could not be borrowed for write");
    }

    auto from = read.Value().Get();
    if (!from) {
        return PortCopyFail(from.Error(), "the source object is not a data port");
    }

    auto to = write.Value().Get();
    if (!to) {
        return PortCopyFail(to.Error(), "the destination object is not a data port");
    }

    const PlumePortCopyTarget target{registry, access, destination};
    if (auto copied = from.Value()->CopyToInternal(target, *to.Value()); !copied) {
        return PortCopyFail(copied.Error(), "the port class could not copy its fields");
    }

    if (!from.Value()->Equals(*to.Value())) {
        return PortCopyFail(ErrorCode::Unsupported, "the port class did not copy every field");
    }

    return Result<void>::Success();
}

} // namespace rocks
