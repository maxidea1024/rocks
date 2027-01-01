#include <Base/Compiler.h>

#include "PlumeStaticSwitchVariables.h"

#include <Core/Text/NamePool.h>
#include <Object/ObjectRegistry.h>
#include <Plume/PlumeAttributeBinding.h>
#include <Plume/PlumeBindingNames.h>
#include <Plume/PlumeMaterialStaticBoolParameter.h>
#include <Plume/PlumeRendererMaterialAccess.h>
#include <Plume/PlumeRendererMaterialParameters.h>
#include <Plume/PlumeRendererProperties.generated.h>
#include <Plume/PlumeRendererProperties.h>
#include <Plume/PlumeResolveStaticBool.h>

// static bool 머티리얼 binding의 변수 모드 값이다(Docs/Design/Plume/10-Renderers/
// 10.19-Pu6dMaterialContract.ko.md 10.19.5절).
namespace rocks {

namespace {

#if ROCKS_WITH_EDITOR_DATA

// 렌더러 하나를 slot 이미터 이름 emitterName으로 푼다(머티리얼 매개변수가 없는 종류면 out을
// 비운다 — Sprite·Ribbon·Mesh가 가진다).
Result<void> ResolveStaticSwitchOne(ObjectRegistry& registry, const ObjectAccessContext& access,
                                    const PlumeCompiledSystemData& compiled, ObjectHandle renderer,
                                    StringView emitterName, Array<Optional<bool>>& out) noexcept {
    out.Clear();
    NamePool& names = *registry.Names();
    auto borrowed = registry.Resolve<PlumeRendererProperties>(access, renderer);
    auto value = borrowed ? borrowed.Value().Get()
                          : Result<PlumeRendererProperties*>::Failure(borrowed.Error());
    if (!value) {
        return Result<void>::Failure(value.Error());
    }

    const PlumeRendererMaterialParameters* parameters =
        PlumeRendererMaterialParametersOf(*value.Value());
    if (parameters == nullptr) {
        return Result<void>::Success();
    }

    const PlumeRendererSourceMode sourceMode = value.Value()->SourceMode();
    const auto& bindings = parameters->staticBoolParameters;
    if (auto reserved = out.TryReserve(bindings.Size()); !reserved) {
        return reserved;
    }

    for (const PlumeMaterialStaticBoolParameter& binding : bindings) {
        (void)out.TryPushBack(Optional<bool>());
        if (binding.staticValue.HasValue() || binding.staticVariableName.IsNone()) {
            continue;
        }

        auto lease = names.Acquire(binding.staticVariableName);
        if (!lease) {
            return Result<void>::Failure(lease.Error());
        }

        PlumeAttributeBinding attribute(out.GetAllocator());
        if (auto named =
                PlumeSetBindingName(attribute, lease.Value().View(), sourceMode, emitterName);
            !named) {
            return named;
        }

        auto resolved = PlumeResolveStaticBool(compiled, attribute, sourceMode, emitterName);
        if (!resolved) {
            return Result<void>::Failure(resolved.Error());
        }

        if (resolved.Value().status == PlumeStaticBoolStatus::Resolved) {
            out[out.Size() - 1] = Optional<bool>(resolved.Value().value);
        }
    }

    return Result<void>::Success();
}

#endif

} // namespace

Result<void> PlumeResolveStaticSwitchVariables(ObjectRegistry& registry,
                                               const ObjectAccessContext& access,
                                               const PlumeCompiledSystemData& compiled,
                                               Span<const Name> slotNames,
                                               Span<const PlumeSystemRendererEntry> renderers,
                                               usize at, Array<Optional<bool>>& out,
                                               bool& conflict) noexcept {
    out.Clear();
    conflict = false;
#if ROCKS_WITH_EDITOR_DATA
    if (registry.Names() == nullptr || at >= renderers.Size()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const ObjectHandle handle = renderers[at].handle;
    Array<Optional<bool>> other(out.GetAllocator());
    bool first = true;
    for (const PlumeSystemRendererEntry& entry : renderers) {
        if (!(entry.handle == handle)) {
            continue;
        }

        auto lease = registry.Names()->Acquire(slotNames[entry.slot]);
        if (!lease) {
            return Result<void>::Failure(lease.Error());
        }

        Array<Optional<bool>>& target = first ? out : other;
        if (auto resolved = ResolveStaticSwitchOne(registry, access, compiled, handle,
                                                   lease.Value().View(), target);
            !resolved) {
            out.Clear();
            return resolved;
        }

        if (first) {
            first = false;
            continue;
        }

        for (usize index = 0; index < out.Size() && index < other.Size(); ++index) {
            if (!(out[index] == other[index])) {
                out[index] = Optional<bool>();
                conflict = true;
            }
        }
    }

    return Result<void>::Success();
#else
    (void)registry;
    (void)access;
    (void)compiled;
    (void)slotNames;
    (void)renderers;
    (void)at;
    return Result<void>::Failure(ErrorCode::Unsupported);
#endif
}

} // namespace rocks
