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

// 켜진 slot 하나다(시스템 Borrow를 놓은 뒤 쓴다).
struct EnabledSlot {
    uint32 index = 0;
    ObjectHandle emitter{};
    Guid emitterVersion{};
};

// 이미터 사본의 고른 판 렌더러를 out에 더한다. 열 수 없는 판 칸은 고른 판일 수 없어 건너뛴다(시스템
// 처리기의 이미터 검사와 같다 — 고른 판이 없으면 컴파일이 NotFound로 알린다).
Result<void> AddSlotRenderers(ObjectRegistry& registry, const ObjectAccessContext& access,
                              const EnabledSlot& slot,
                              Array<PlumeSystemRendererEntry>& out) noexcept {
    auto borrowedEmitter = registry.Resolve<PlumeEmitter>(access, slot.emitter);
    if (!borrowedEmitter) {
        return Result<void>::Failure(borrowedEmitter.Error());
    }

    auto readEmitter = borrowedEmitter.Value().Get();
    if (!readEmitter) {
        return Result<void>::Failure(readEmitter.Error());
    }

    const PlumeEmitter& emitter = *readEmitter.Value();
    const Guid wanted =
        slot.emitterVersion == Guid{} ? emitter.exposedVersion : slot.emitterVersion;
    for (usize index = 0; index < emitter.versions.Size(); ++index) {
        auto borrowedVersion =
            registry.Resolve<PlumeEmitterVersion>(access, emitter.versions[index]);
        if (!borrowedVersion) {
            continue;
        }

        auto readVersion = borrowedVersion.Value().Get();
        if (!readVersion || readVersion.Value()->version.id != wanted) {
            continue;
        }

        const PlumeEmitterVersion& data = *readVersion.Value();
        for (usize item = 0; item < data.renderers.Size(); ++item) {
            const ObjectHandle renderer = data.renderers[item];
            if (renderer.IsNull()) {
                continue;
            }

            const PlumeSystemRendererEntry entry{slot.index, static_cast<uint32>(item), renderer,
                                                 emitter.versions[index]};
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

    // 시스템 Borrow는 slot을 모으는 동안만 쥔다(이미터·판을 여는 동안 쥐지 않는다).
    Array<EnabledSlot> slots(out.GetAllocator());
    {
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
            if (!slot.enabled || slot.emitter.Handle().IsNull()) {
                continue;
            }

            const EnabledSlot entry{static_cast<uint32>(index), slot.emitter.Handle(),
                                    slot.emitterVersion};
            if (auto pushed = slots.TryPushBack(entry); !pushed) {
                return pushed;
            }
        }
    }

    for (const EnabledSlot& slot : slots) {
        // 시스템 패키지 안 사본만 본다(시스템 처리기가 굽는 범위 — 10.13.4절).
        auto outermost = registry.GetOutermost(access, slot.emitter);
        if (!outermost) {
            return Result<void>::Failure(outermost.Error());
        }

        if (outermost.Value() != self.Value()) {
            continue;
        }

        if (auto added = AddSlotRenderers(registry, access, slot, out); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
