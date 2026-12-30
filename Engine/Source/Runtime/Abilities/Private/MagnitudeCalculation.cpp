#include <Abilities/MagnitudeCalculation.h>

namespace rocks {

MagnitudeCalculation::MagnitudeCalculation(Allocator&) noexcept {
}
MagnitudeCalculation::~MagnitudeCalculation() noexcept {
}

MagnitudeRuntimeCalculation::~MagnitudeRuntimeCalculation() = default;

EffectDependency*
MagnitudeRuntimeCalculation::DependsOn(const EffectCalculationContext& context) const noexcept {
    (void)context;
    return nullptr;
}

} // namespace rocks
