#include "PlumeRendererLayoutBuilder.h"

#include <Core/Move.h>
#include <Plume/PlumeBindingNames.h>
#include <Plume/PlumeDataSetLayout.h>

namespace rocks {

namespace {

bool LayoutBuilderAllows(const PlumeLayoutTypes& allowed, PlumeTypeId type) noexcept {
    for (usize index = 0; index < allowed.count; ++index) {
        if (allowed.types[index] == type) {
            return true;
        }
    }

    return false;
}

// out.name의 열을 찾는다(name은 이미 채워져 있다).
void LayoutBuilderFind(const PlumeDataSetLayout& particles, const PlumeLayoutTypes& allowed,
                       PlumeLayoutPlacement& out) noexcept {
    auto found = particles.FindVariable(out.name.View());
    if (!found) {
        out.status = PlumeLayoutPlaceStatus::NotFound;
        return;
    }

    const PlumeDataSetVariable variable = particles.Variable(found.Value());
    out.type = variable.type;
    if (!LayoutBuilderAllows(allowed, variable.type)) {
        out.status = PlumeLayoutPlaceStatus::WrongType;
        return;
    }

    out.status = PlumeLayoutPlaceStatus::Placed;
    if (variable.halfCount != 0) {
        out.column.half = true;
        out.column.column = variable.halfStart;
    } else if (variable.floatCount != 0) {
        out.column.column = variable.floatStart;
    } else {
        out.column.column = variable.int32Start;
    }
}

void LayoutBuilderReset(PlumeLayoutPlacement& out) noexcept {
    out.status = PlumeLayoutPlaceStatus::Unbound;
    out.name.Clear();
    out.column = PlumeRendererColumn();
    out.type = PlumeTypeId();
}

} // namespace

Result<void> PlumeLayoutPlace(const PlumeAttributeBinding& binding, PlumeRendererSourceMode mode,
                              StringView emitterName, const PlumeDataSetLayout& particles,
                              const PlumeLayoutTypes& allowed, PlumeLayoutPlacement& out) noexcept {
    LayoutBuilderReset(out);
    PlumeResolvedBinding resolved(out.name.GetAllocator());
    if (auto made = PlumeResolveBinding(binding, mode, emitterName, resolved); !made) {
        return made;
    }

    if (!resolved.bound) {
        return Result<void>::Success();
    }

    out.name = Move(resolved.parameterName);
    if (!resolved.particle) {
        out.status = PlumeLayoutPlaceStatus::Parameter;
        return Result<void>::Success();
    }

    LayoutBuilderFind(particles, allowed, out);
    return Result<void>::Success();
}

Result<void> PlumeLayoutPlaceName(StringView name, const PlumeDataSetLayout& particles,
                                  const PlumeLayoutTypes& allowed,
                                  PlumeLayoutPlacement& out) noexcept {
    LayoutBuilderReset(out);
    if (auto assigned = out.name.TryAssign(name); !assigned) {
        return assigned;
    }

    LayoutBuilderFind(particles, allowed, out);
    return Result<void>::Success();
}

} // namespace rocks
