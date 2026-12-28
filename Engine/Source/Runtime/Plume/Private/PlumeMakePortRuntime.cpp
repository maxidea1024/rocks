#include <Plume/PlumeMakePortRuntime.h>

#include <Object/ObjectRegistry.h>
#include <Object/TypeLease.h>
#include <Plume/PlumeDataPort.generated.h>
#include <Plume/PlumePortClassDesc.h>
#include <Plume/PlumePortRegistry.h>
#include <Plume/PlumePortRuntimeSource.h>

// 포트 객체에서 실행 객체를 만드는 공용 함수다(Docs/Design/Plume/09-DataPorts/
// 09.10-Pu8dPortRuntime.ko.md 9.10.7절).
namespace rocks {

Result<UniquePtr<PlumePortRuntime>> PlumeMakePortRuntime(ObjectRegistry& registry,
                                                         const ObjectAccessContext& access,
                                                         ObjectHandle port,
                                                         PlumeTypeId type) noexcept {
    PlumePortRuntimeSource source;
    source.registry = &registry;
    source.access = &access;
    return PlumeMakePortRuntime(source, port, type);
}

Result<UniquePtr<PlumePortRuntime>> PlumeMakePortRuntime(const PlumePortRuntimeSource& source,
                                                         ObjectHandle port,
                                                         PlumeTypeId type) noexcept {
    using MakeResult = Result<UniquePtr<PlumePortRuntime>>;
    if (source.registry == nullptr || source.access == nullptr) {
        return MakeResult::Failure(ErrorCode::InvalidArgument);
    }

    ObjectRegistry& registry = *source.registry;
    const ObjectAccessContext& access = *source.access;
    if (port.IsNull()) {
        return MakeResult::Failure(ErrorCode::InvalidArgument);
    }

    const PlumePortClassDesc* desc = PlumePortRegistry::Find(type);
    if (desc == nullptr) {
        return MakeResult::Failure(ErrorCode::NotFound);
    }

    auto objectType = registry.AcquireType(access, port);
    if (!objectType) {
        return MakeResult::Failure(objectType.Error());
    }

    if (objectType.Value().Id() != desc->objectType) {
        return MakeResult::Failure(ErrorCode::TypeMismatch);
    }

    auto borrowed = registry.Resolve<PlumeDataPort>(access, port);
    if (!borrowed) {
        return MakeResult::Failure(borrowed.Error());
    }

    auto value = borrowed.Value().Get();
    if (!value) {
        return MakeResult::Failure(value.Error());
    }

    return value.Value()->MakeRuntime(source);
}

} // namespace rocks
