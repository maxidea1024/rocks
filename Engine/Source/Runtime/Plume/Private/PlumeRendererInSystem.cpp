#include <Plume/PlumeRendererInSystem.h>

#include <Object/ObjectRegistry.h>
#include <Plume/PlumeEmitter.generated.h>
#include <Plume/PlumeEmitter.h>
#include <Plume/PlumeEmitterSlot.h>
#include <Plume/PlumeEmitterVersion.generated.h>
#include <Plume/PlumeEmitterVersion.h>
#include <Plume/PlumeSystem.generated.h>
#include <Plume/PlumeSystem.h>

// 렌더러 참조 판정이다(Docs/Design/Plume/09-DataPorts/09.14-Pu8f3RendererInfoPorts.ko.md 9.14.6절).
namespace rocks {

namespace {

// slot 이미터의 고른 판(PlumeSlotEmitterVersionId)의 renderers에 renderer가 있는가.
Result<bool> RendererInSlot(ObjectRegistry& registry, const ObjectAccessContext& access,
                            const PlumeEmitterSlot& slot, ObjectHandle renderer) noexcept {
    auto borrowedEmitter = registry.Resolve<PlumeEmitter>(access, slot.emitter.Handle());
    if (!borrowedEmitter) {
        return Result<bool>::Failure(borrowedEmitter.Error());
    }

    auto readEmitter = borrowedEmitter.Value().Get();
    if (!readEmitter) {
        return Result<bool>::Failure(readEmitter.Error());
    }

    const PlumeEmitter& value = *readEmitter.Value();
    const Guid wanted = PlumeSlotEmitterVersionId(slot, value);
    for (usize index = 0; index < value.versions.Size(); ++index) {
        const ObjectHandle version = value.versions[index];
        if (version.IsNull()) {
            continue;
        }

        auto borrowedVersion = registry.Resolve<PlumeEmitterVersion>(access, version);
        if (!borrowedVersion) {
            return Result<bool>::Failure(borrowedVersion.Error());
        }

        auto readVersion = borrowedVersion.Value().Get();
        if (!readVersion) {
            return Result<bool>::Failure(readVersion.Error());
        }

        const PlumeEmitterVersion& data = *readVersion.Value();
        if (data.version.id != wanted) {
            continue;
        }

        for (usize item = 0; item < data.renderers.Size(); ++item) {
            if (data.renderers[item] == renderer) {
                return Result<bool>::Success(true);
            }
        }

        return Result<bool>::Success(false);
    }

    return Result<bool>::Success(false);
}

} // namespace

Result<bool> PlumeRendererInSystem(ObjectRegistry& registry, const ObjectAccessContext& access,
                                   ObjectHandle system, ObjectHandle renderer) noexcept {
    if (system.IsNull() || renderer.IsNull()) {
        return Result<bool>::Failure(ErrorCode::InvalidArgument);
    }

    auto borrowed = registry.Resolve<PlumeSystem>(access, system);
    if (!borrowed) {
        return Result<bool>::Failure(borrowed.Error());
    }

    auto read = borrowed.Value().Get();
    if (!read) {
        return Result<bool>::Failure(read.Error());
    }

    const PlumeSystem& value = *read.Value();
    for (usize index = 0; index < value.emitters.Size(); ++index) {
        const PlumeEmitterSlot& slot = value.emitters[index];
        if (!slot.enabled || slot.emitter.Handle().IsNull()) {
            continue;
        }

        auto inside = RendererInSlot(registry, access, slot, renderer);
        if (!inside) {
            return inside;
        }

        if (inside.Value()) {
            return inside;
        }
    }

    return Result<bool>::Success(false);
}

} // namespace rocks
