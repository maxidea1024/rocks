#include <Base/Compiler.h>

#include <PlumeTools/PlumeSystemAssembly.h>

#include <Core/Containers/Array.h>
#include <Core/Error.h>
#include <Core/Text/NamePool.h>
#include <Meta/GeneratedType.h>
#include <Object/ObjectRegistry.h>
#include <Plume/PlumeEmitter.generated.h>
#include <Plume/PlumeEmitter.h>
#include <Plume/PlumeEmitterSlot.generated.h>
#include <Plume/PlumeEmitterSlot.h>
#include <Plume/PlumeEmitterVersion.generated.h>
#include <Plume/PlumeEmitterVersion.h>
#include <Plume/PlumeRendererProperties.generated.h>
#include <Plume/PlumeRendererProperties.h>
#include <Plume/PlumeSystem.generated.h>
#include <Plume/PlumeSystem.h>

#include "PlumeToolsAllocator.h"

namespace rocks {

namespace {

// outer 아래 이름 name인 T(또는 type)를 찾고, 없으면 만든다. 있는 객체가 T가 아니면 TypeMismatch,
// type이 정해졌는데 정확히 그 타입이 아니면 TypeMismatch다.
template <class T>
Result<ObjectHandle> AssemblyEnsureInner(ObjectRegistry& registry,
                                         const ObjectAccessContext& access, ObjectHandle outer,
                                         TypeId type, StringView name) noexcept {
    auto found = registry.FindChild(access, outer, name);
    if (!found) {
        if (found.Error() != ErrorCode::NotFound) {
            return Result<ObjectHandle>::Failure(found.Error());
        }

        auto made = registry.NewObject<T>(access, type, outer, name);
        if (!made) {
            return Result<ObjectHandle>::Failure(made.Error());
        }

        return Result<ObjectHandle>::Success(made.Value().Handle());
    }

    auto borrowed = registry.Resolve<T>(access, found.Value());
    if (!borrowed) {
        return Result<ObjectHandle>::Failure(borrowed.Error());
    }

    auto value = borrowed.Value().Get();
    if (!value) {
        return Result<ObjectHandle>::Failure(value.Error());
    }

    auto lease = value.Value()->TryGetType();
    if (!lease) {
        return Result<ObjectHandle>::Failure(lease.Error());
    }

    if (lease.Value().Schema().id != type) {
        return Result<ObjectHandle>::Failure(ErrorCode::TypeMismatch);
    }

    return Result<ObjectHandle>::Success(found.Value());
}

// handle의 T를 쓰기로 빌려 run(T&)을 부른다(컨테이너 변경은 owner Borrow가 필요하다).
template <class T, class Run>
Result<void> AssemblyWrite(ObjectRegistry& registry, const ObjectAccessContext& access,
                           ObjectHandle handle, Run&& run) noexcept {
    auto borrowed = registry.ResolveForWrite<T>(access, handle);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    auto value = borrowed.Value().Get();
    if (!value) {
        return Result<void>::Failure(value.Error());
    }

    return run(*value.Value());
}

} // namespace

Result<PlumeEmitterObjects> EnsurePlumeInnerEmitter(ObjectRegistry& registry,
                                                    const ObjectAccessContext& access,
                                                    ObjectHandle system, StringView name,
                                                    StringView versionName,
                                                    Guid versionId) noexcept {
    if (versionId == Guid{}) {
        return Result<PlumeEmitterObjects>::Failure(ErrorCode::InvalidArgument);
    }

    auto emitter =
        AssemblyEnsureInner<PlumeEmitter>(registry, access, system, TypeIdOf<PlumeEmitter>(), name);
    if (!emitter) {
        return Result<PlumeEmitterObjects>::Failure(emitter.Error());
    }

    auto version = AssemblyEnsureInner<PlumeEmitterVersion>(
        registry, access, emitter.Value(), TypeIdOf<PlumeEmitterVersion>(), versionName);
    if (!version) {
        return Result<PlumeEmitterObjects>::Failure(version.Error());
    }

    const ObjectHandle versions[] = {version.Value()};
    auto assigned = AssemblyWrite<PlumeEmitter>(
        registry, access, emitter.Value(), [&](PlumeEmitter& value) noexcept {
            if (auto refs = registry.AssignReferences(access, emitter.Value(), value.versions,
                                                      Span<const ObjectHandle>(versions));
                !refs) {
                return refs;
            }

            value.exposedVersion = versionId;
            return Result<void>::Success();
        });
    if (!assigned) {
        return Result<PlumeEmitterObjects>::Failure(assigned.Error());
    }

    auto stamped = AssemblyWrite<PlumeEmitterVersion>(registry, access, version.Value(),
                                                      [&](PlumeEmitterVersion& value) noexcept {
                                                          value.version.id = versionId;
                                                          return Result<void>::Success();
                                                      });
    if (!stamped) {
        return Result<PlumeEmitterObjects>::Failure(stamped.Error());
    }

    return Result<PlumeEmitterObjects>::Success(
        PlumeEmitterObjects{emitter.Value(), version.Value()});
}

Result<ObjectHandle> EnsurePlumeRenderer(ObjectRegistry& registry,
                                         const ObjectAccessContext& access, ObjectHandle version,
                                         TypeId type, StringView name) noexcept {
    return AssemblyEnsureInner<PlumeRendererProperties>(registry, access, version, type, name);
}

Result<void> AssignPlumeRenderers(ObjectRegistry& registry, const ObjectAccessContext& access,
                                  ObjectHandle version,
                                  Span<const ObjectHandle> renderers) noexcept {
    return AssemblyWrite<PlumeEmitterVersion>(
        registry, access, version, [&](PlumeEmitterVersion& value) noexcept {
            return registry.AssignReferences(access, version, value.renderers, renderers);
        });
}

Result<void> AssignPlumeEmitterSlots(ObjectRegistry& registry, const ObjectAccessContext& access,
                                     NamePool& names, ObjectHandle system,
                                     Span<const PlumeEmitterSlotSpec> slots) noexcept {
    // 슬롯을 지우기 전에 설명과 이름을 모두 검사해 실패하면 그대로 둔다.
    Array<Name> interned(detail::PlumeToolsAllocator());
    if (auto reserved = interned.TryReserve(slots.Size()); !reserved) {
        return reserved;
    }

    for (usize index = 0; index < slots.Size(); ++index) {
        const PlumeEmitterSlotSpec& slot = slots[index];
        if (slot.id == Guid{} || slot.name.IsEmpty()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        for (usize other = 0; other < index; ++other) {
            if (slots[other].id == slot.id) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }
        }

        auto name = names.TryIntern(slot.name);
        if (!name) {
            return Result<void>::Failure(name.Error());
        }

        if (auto pushed = interned.TryPushBack(name.Value()); !pushed) {
            return pushed;
        }
    }

    return AssemblyWrite<PlumeSystem>(registry, access, system, [&](PlumeSystem& value) noexcept {
        if (auto cleared = registry.ClearElements(access, system, value.emitters); !cleared) {
            return cleared;
        }

        for (usize index = 0; index < slots.Size(); ++index) {
            auto added = registry.AddElement(access, system, value.emitters);
            if (!added) {
                return Result<void>::Failure(added.Error());
            }

            PlumeEmitterSlot& slot = value.emitters[added.Value()];
            slot.id = slots[index].id;
            slot.name = interned[index];
            slot.emitterVersion = slots[index].emitterVersion;
            if (auto set =
                    registry.SetElementReference(access, system, value.emitters, added.Value(),
                                                 slot.emitter, slots[index].emitter);
                !set) {
                return set;
            }
        }

        return Result<void>::Success();
    });
}

} // namespace rocks
