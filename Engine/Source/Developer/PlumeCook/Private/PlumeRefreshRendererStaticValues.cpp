#include <Base/Compiler.h>

#include <PlumeCook/PlumeRefreshRendererStaticValues.h>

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
    Array<PlumeSystemRendererEntry> renderers(allocator);
    Array<PlumeRendererStaticState> states(allocator);
    if (auto read = PlumeReadSystemRendererStaticStates(registry, access, system, compiled,
                                                        slotNames, renderers, states);
        !read) {
        return read;
    }

    for (usize at = 0; at < renderers.Size(); ++at) {
        const PlumeSystemRendererEntry& entry = renderers[at];
        const PlumeRendererStaticState& state = states[at];
        // 같은 객체의 칸은 판정이 같다(slot마다 다르면 PlumeReadSystemRendererStaticStates가
        // 비웠다). 처음 칸에서만 고친다.
        bool seen = false;
        for (usize before = 0; before < at; ++before) {
            seen = seen || renderers[before].handle == entry.handle;
        }

        if (seen) {
            continue;
        }

        // 묶이지 않은 렌더러·풀리지 않은 렌더러의 칸은 비운다.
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
