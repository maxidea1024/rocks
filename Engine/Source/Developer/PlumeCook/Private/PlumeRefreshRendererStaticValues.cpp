#include <Base/Compiler.h>

#include <PlumeCook/PlumeRefreshRendererStaticValues.h>

#include <Object/ObjectRegistry.h>
#include <Plume/PlumeRendererProperties.generated.h>
#include <Plume/PlumeRendererProperties.h>
#include <Plume/PlumeSpriteRendererProperties.generated.h>
#include <Plume/PlumeSpriteRendererProperties.h>
#include <Plume/PlumeSystemRenderers.h>

#include "PlumeReadRendererStaticState.h"
#include "PlumeStaticSwitchVariables.h"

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
        const usize first = changes.Size();
        if (!(state.saved == state.compiled)) {
            PlumeRendererStaticValueChange change;
            change.slot = entry.slot;
            change.renderer = entry.renderer;
            change.handle = entry.handle;
            change.before = state.saved;
            change.after = state.compiled;
            if (auto pushed = changes.TryPushBack(change); !pushed) {
                return pushed;
            }
        }

        // static bool binding의 칸이다(변수 모드만 값을 가진다).
        Array<Optional<bool>> variables(allocator);
        bool conflict = false;
        if (auto resolved =
                PlumeResolveStaticSwitchVariables(registry, access, compiled, slotNames.View(),
                                                  renderers.View(), at, variables, conflict);
            !resolved) {
            return resolved;
        }

        if (!variables.IsEmpty()) {
            auto borrowed = registry.Resolve<PlumeRendererProperties>(access, entry.handle);
            auto value = borrowed ? borrowed.Value().Get()
                                  : Result<PlumeRendererProperties*>::Failure(borrowed.Error());
            if (!value) {
                return Result<void>::Failure(value.Error());
            }

            const PlumeSpriteRendererProperties* sprite = value.Value()->AsSprite();
            const auto& bindings = sprite->materialParameters.staticBoolParameters;
            for (usize index = 0; index < bindings.Size() && index < variables.Size(); ++index) {
                if (bindings[index].resolvedStaticValue == variables[index]) {
                    continue;
                }

                PlumeRendererStaticValueChange change;
                change.slot = entry.slot;
                change.renderer = entry.renderer;
                change.handle = entry.handle;
                change.binding = static_cast<int32>(index);
                change.before = bindings[index].resolvedStaticValue;
                change.after = variables[index];
                if (auto pushed = changes.TryPushBack(change); !pushed) {
                    return pushed;
                }
            }
        }

        if (!apply || changes.Size() == first) {
            continue;
        }

        auto borrowed = registry.ResolveForWrite<PlumeRendererProperties>(access, entry.handle);
        auto value = borrowed ? borrowed.Value().Get()
                              : Result<PlumeRendererProperties*>::Failure(borrowed.Error());
        if (!value) {
            return Result<void>::Failure(value.Error());
        }

        PlumeRendererProperties& properties = *value.Value();
        PlumeSpriteRendererProperties* sprite =
            properties.AsSprite() != nullptr
                ? static_cast<PlumeSpriteRendererProperties*>(&properties)
                : nullptr;
        for (usize index = first; index < changes.Size(); ++index) {
            const PlumeRendererStaticValueChange& change = changes[index];
            if (change.binding < 0) {
                properties.resolvedStaticEnabled = change.after;
            } else if (sprite != nullptr) {
                sprite->materialParameters.staticBoolParameters[static_cast<usize>(change.binding)]
                    .resolvedStaticValue = change.after;
            }
        }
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
