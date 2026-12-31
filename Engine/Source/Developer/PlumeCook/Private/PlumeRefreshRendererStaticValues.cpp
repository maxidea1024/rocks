#include <Base/Compiler.h>

#include <PlumeCook/PlumeRefreshRendererStaticValues.h>

#include <Core/Text/NamePool.h>
#include <Object/ObjectRegistry.h>
#include <Plume/PlumeRendererProperties.generated.h>
#include <Plume/PlumeRendererProperties.h>
#include <Plume/PlumeSystemRenderers.h>

#include "PlumeReadRendererStaticState.h"

// 렌더러 저장 칸 다시 고치기다(Docs/Design/Plume/10-Renderers/10.19-Pu6dMaterialContract.ko.md
// 10.19.4.4절).
namespace rocks {

Result<void>
PlumeRefreshRendererStaticValues(ObjectRegistry& registry, const ObjectAccessContext& access,
                                 ObjectHandle system, const PlumeCompiledSystemData& compiled,
                                 bool apply,
                                 Array<PlumeRendererStaticValueChange>& changes) noexcept {
    changes.Clear();
#if ROCKS_WITH_EDITOR_DATA
    if (registry.Names() == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Allocator& allocator = changes.GetAllocator();
    Array<Name> slotNames(allocator);
    if (auto collected = PlumeCollectSlotNames(registry, access, system, slotNames); !collected) {
        return collected;
    }

    Array<PlumeSystemRendererEntry> renderers(allocator);
    if (auto collected = CollectPlumeSystemRenderers(registry, access, system, renderers);
        !collected) {
        return collected;
    }

    for (const PlumeSystemRendererEntry& entry : renderers) {
        bool seen = false;
        for (const PlumeRendererStaticValueChange& change : changes) {
            seen = seen || change.handle == entry.handle;
        }

        if (seen) {
            continue;
        }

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

        // 묶이지 않은 렌더러의 칸은 쓰이지 않으므로 비운다(풀리지 않은 값과 같다).
        const Optional<bool> wanted = state.compiled;
        if (state.saved == wanted) {
            continue;
        }

        PlumeRendererStaticValueChange change;
        change.slot = entry.slot;
        change.renderer = entry.renderer;
        change.handle = entry.handle;
        change.before = state.saved;
        change.after = wanted;
        if (auto pushed = changes.TryPushBack(change); !pushed) {
            return pushed;
        }

        if (!apply) {
            continue;
        }

        auto borrowed = registry.Resolve<PlumeRendererProperties>(access, entry.handle);
        auto value = borrowed ? borrowed.Value().Get()
                              : Result<PlumeRendererProperties*>::Failure(borrowed.Error());
        if (!value) {
            return Result<void>::Failure(value.Error());
        }

        value.Value()->resolvedStaticEnabled = wanted;
    }

    return Result<void>::Success();
#else
    (void)registry;
    (void)access;
    (void)system;
    (void)compiled;
    (void)apply;
    return Result<void>::Failure(ErrorCode::Unsupported);
#endif
}

} // namespace rocks
