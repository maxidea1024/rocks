#include "PlumeRendererAttributeNames.h"

#include <Core/Move.h>
#include <Plume/PlumeBindingNames.h>

namespace rocks {

Result<void> PlumeAddBoundAttribute(const PlumeAttributeBinding& binding,
                                    PlumeRendererSourceMode mode, StringView emitterName,
                                    Array<String>& out) noexcept {
    PlumeResolvedBinding resolved(out.GetAllocator());
    if (auto made = PlumeResolveBinding(binding, mode, emitterName, resolved); !made) {
        return made;
    }

    if (resolved.bound && !out.TryPushBack(Move(resolved.parameterName))) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    return Result<void>::Success();
}

Result<void> PlumeAddPreviousAttribute(const PlumeAttributeBinding& source,
                                       PlumeRendererSourceMode mode, StringView emitterName,
                                       Array<String>& out) noexcept {
    PlumeAttributeBinding previous(out.GetAllocator());
    if (auto made = PlumeMakePreviousBinding(source, mode, emitterName, previous); !made) {
        return made;
    }

    return PlumeAddBoundAttribute(previous, mode, emitterName, out);
}

Result<void> PlumeAddMaterialAttributeNames(const PlumeRendererMaterialParameters& parameters,
                                            StringView emitterName, Array<String>& out) noexcept {
    for (const PlumeMaterialAttributeBinding& binding : parameters.attributeBindings) {
        if (binding.variableName.IsEmpty()) {
            continue;
        }

        String name(out.GetAllocator());
        if (auto made = PlumeResolveEmitterAlias(binding.variableName.View(), emitterName, name);
            !made) {
            return made;
        }

        if (!out.TryPushBack(Move(name))) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    return Result<void>::Success();
}

Result<void> PlumeAddAttributeName(StringView name, Array<String>& out) noexcept {
    String value(out.GetAllocator());
    if (auto assigned = value.TryAssign(name); !assigned) {
        return assigned;
    }

    return out.TryPushBack(Move(value));
}

} // namespace rocks
