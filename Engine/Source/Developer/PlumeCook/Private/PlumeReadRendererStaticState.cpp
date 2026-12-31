#include <Base/Compiler.h>

#include "PlumeReadRendererStaticState.h"

#include <Core/Text/NamePool.h>
#include <Object/ObjectRegistry.h>
#include <Plume/PlumeEmitterSlot.h>
#include <Plume/PlumeRendererProperties.generated.h>
#include <Plume/PlumeRendererProperties.h>
#include <Plume/PlumeResolveStaticBool.h>
#include <Plume/PlumeSystem.generated.h>
#include <Plume/PlumeSystem.h>

// 렌더러 static enabled 판정
// 입력이다(Docs/Design/Plume/10-Renderers/10.19-Pu6dMaterialContract.ko.md 10.19.4.3·10.19.4.4절).
namespace rocks {

Result<void> PlumeCollectSlotNames(ObjectRegistry& registry, const ObjectAccessContext& access,
                                   ObjectHandle system, Array<Name>& out) noexcept {
    out.Clear();
    auto borrowed = registry.Resolve<PlumeSystem>(access, system);
    auto value =
        borrowed ? borrowed.Value().Get() : Result<PlumeSystem*>::Failure(borrowed.Error());
    if (!value) {
        return Result<void>::Failure(value.Error());
    }

    const PlumeSystem& systemValue = *value.Value();
    for (usize index = 0; index < systemValue.emitters.Size(); ++index) {
        if (auto pushed = out.TryPushBack(systemValue.emitters[index].name); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

Result<void> PlumeReadRendererStaticState(ObjectRegistry& registry,
                                          const ObjectAccessContext& access, ObjectHandle renderer,
                                          const PlumeCompiledSystemData& compiled,
                                          StringView emitterName,
                                          PlumeRendererStaticState& out) noexcept {
    out = PlumeRendererStaticState{};
#if ROCKS_WITH_EDITOR_DATA
    auto borrowed = registry.Resolve<PlumeRendererProperties>(access, renderer);
    auto value = borrowed ? borrowed.Value().Get()
                          : Result<PlumeRendererProperties*>::Failure(borrowed.Error());
    if (!value) {
        return Result<void>::Failure(value.Error());
    }

    const PlumeRendererProperties& properties = *value.Value();
    out.enabled = properties.enabled;
    out.bound = !properties.enabledBinding.rootName.IsEmpty();
    out.saved = properties.resolvedStaticEnabled;
    if (!out.bound) {
        return Result<void>::Success();
    }

    auto resolved = PlumeResolveStaticBool(compiled, properties.enabledBinding,
                                           properties.SourceMode(), emitterName);
    if (!resolved) {
        return Result<void>::Failure(resolved.Error());
    }

    if (resolved.Value().status == PlumeStaticBoolStatus::Resolved) {
        out.compiled = resolved.Value().value;
    }

    return Result<void>::Success();
#else
    (void)registry;
    (void)access;
    (void)renderer;
    (void)compiled;
    (void)emitterName;
    return Result<void>::Failure(ErrorCode::Unsupported);
#endif
}

Result<void> PlumeReadSystemRendererStaticStates(
    ObjectRegistry& registry, const ObjectAccessContext& access, ObjectHandle system,
    const PlumeCompiledSystemData& compiled, Array<Name>& slotNames,
    Array<PlumeSystemRendererEntry>& renderers, Array<PlumeRendererStaticState>& states) noexcept {
    renderers.Clear();
    states.Clear();
    if (registry.Names() == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto collected = PlumeCollectSlotNames(registry, access, system, slotNames); !collected) {
        return collected;
    }

    if (auto collected = CollectPlumeSystemRenderers(registry, access, system, renderers);
        !collected) {
        return collected;
    }

    if (auto reserved = states.TryReserve(renderers.Size()); !reserved) {
        return reserved;
    }

    for (const PlumeSystemRendererEntry& entry : renderers) {
        auto lease = registry.Names()->Acquire(slotNames[entry.slot]);
        if (!lease) {
            return Result<void>::Failure(lease.Error());
        }

        PlumeRendererStaticState state;
        if (auto read = PlumeReadRendererStaticState(registry, access, entry.handle, compiled,
                                                     lease.Value().View(), state);
            !read) {
            return read;
        }

        (void)states.TryPushBack(state);
    }

    // 같은 객체의 칸끼리 compiled를 견준다(렌더러 수가 작아 제곱 비교로 충분하다).
    for (usize first = 0; first < renderers.Size(); ++first) {
        for (usize other = first + 1; other < renderers.Size(); ++other) {
            if (!(renderers[other].handle == renderers[first].handle) ||
                states[other].compiled == states[first].compiled) {
                continue;
            }

            for (usize index = 0; index < renderers.Size(); ++index) {
                if (renderers[index].handle == renderers[first].handle) {
                    states[index].compiled = Optional<bool>();
                    states[index].sharedConflict = true;
                }
            }
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
