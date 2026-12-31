#include <Plume/PlumeSystemRenderers.h>

#include <Object/ObjectRegistry.h>
#include <Plume/PlumeEmitter.generated.h>
#include <Plume/PlumeEmitter.h>
#include <Plume/PlumeEmitterSlot.h>
#include <Plume/PlumeEmitterVersion.generated.h>
#include <Plume/PlumeEmitterVersion.h>
#include <Plume/PlumeSystem.generated.h>
#include <Plume/PlumeSystem.h>

// 시스템 쿠킹 범위의 렌더러
// 목록이다(Docs/Design/Plume/10-Renderers/10.19-Pu6dMaterialContract.ko.md 10.19.3·10.19.4절).
namespace rocks {

namespace {

// 이미터 사본의 고른 판 렌더러를 out에 더한다.
Result<void> AddSlotRenderers(ObjectRegistry& registry, const ObjectAccessContext& access,
                              const PlumeEmitterSlot& slot, uint32 slotIndex,
                              Array<PlumeSystemRendererEntry>& out) noexcept {
    auto borrowedEmitter = registry.Resolve<PlumeEmitter>(access, slot.emitter.Handle());
    if (!borrowedEmitter) {
        return Result<void>::Failure(borrowedEmitter.Error());
    }

    auto readEmitter = borrowedEmitter.Value().Get();
    if (!readEmitter) {
        return Result<void>::Failure(readEmitter.Error());
    }

    const PlumeEmitter& emitter = *readEmitter.Value();
    const Guid wanted = PlumeSlotEmitterVersionId(slot, emitter);
    for (usize index = 0; index < emitter.versions.Size(); ++index) {
        const ObjectHandle version = emitter.versions[index];
        if (version.IsNull()) {
            continue;
        }

        auto borrowedVersion = registry.Resolve<PlumeEmitterVersion>(access, version);
        if (!borrowedVersion) {
            return Result<void>::Failure(borrowedVersion.Error());
        }

        auto readVersion = borrowedVersion.Value().Get();
        if (!readVersion) {
            return Result<void>::Failure(readVersion.Error());
        }

        const PlumeEmitterVersion& data = *readVersion.Value();
        if (data.version.id != wanted) {
            continue;
        }

        for (usize item = 0; item < data.renderers.Size(); ++item) {
            const ObjectHandle renderer = data.renderers[item];
            if (renderer.IsNull()) {
                continue;
            }

            const PlumeSystemRendererEntry entry{slotIndex, static_cast<uint32>(item), renderer};
            if (auto pushed = out.TryPushBack(entry); !pushed) {
                return pushed;
            }
        }

        return Result<void>::Success();
    }

    return Result<void>::Success();
}

} // namespace

Result<void> CollectPlumeSystemRenderers(ObjectRegistry& registry,
                                         const ObjectAccessContext& access, ObjectHandle system,
                                         Array<PlumeSystemRendererEntry>& out) noexcept {
    if (system.IsNull()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto self = registry.GetOutermost(access, system);
    if (!self) {
        return Result<void>::Failure(self.Error());
    }

    auto borrowed = registry.Resolve<PlumeSystem>(access, system);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    auto read = borrowed.Value().Get();
    if (!read) {
        return Result<void>::Failure(read.Error());
    }

    const PlumeSystem& value = *read.Value();
    for (usize index = 0; index < value.emitters.Size(); ++index) {
        const PlumeEmitterSlot& slot = value.emitters[index];
        const ObjectHandle emitter = slot.emitter.Handle();
        if (!slot.enabled || emitter.IsNull()) {
            continue;
        }

        // 시스템 패키지 안 사본만 본다(시스템 처리기가 굽는 범위 — 10.13.4절).
        auto outermost = registry.GetOutermost(access, emitter);
        if (!outermost) {
            return Result<void>::Failure(outermost.Error());
        }

        if (outermost.Value() != self.Value()) {
            continue;
        }

        if (auto added = AddSlotRenderers(registry, access, slot, static_cast<uint32>(index), out);
            !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
