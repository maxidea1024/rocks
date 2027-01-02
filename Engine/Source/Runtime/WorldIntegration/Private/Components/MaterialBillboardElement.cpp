#include <WorldIntegration/Components/MaterialBillboardElement.h>

#include <Core/Math/MathUtility.h>
#include <Core/Move.h>

// 머티리얼 빌보드의 요소 값이다(Docs/Design/EngineRuntime 48.2절).
namespace rocks {

Result<void> MaterialBillboardElement::TryCopyFrom(const MaterialBillboardElement& other) noexcept {
    if (this == &other) {
        return Result<void>::Success();
    }

    MaterialBillboardElement copy(material.objectPath.GetAllocator());
    if (auto assigned = copy.material.TryAssign(other.material); !assigned) {
        return assigned;
    }

    if (auto assigned = copy.distanceToSizeCurve.TryAssign(other.distanceToSizeCurve); !assigned) {
        return assigned;
    }

    if (auto assigned = copy.distanceToOpacityCurve.TryAssign(other.distanceToOpacityCurve);
        !assigned) {
        return assigned;
    }

    halfHeight = other.halfHeight;
    halfWidth = other.halfWidth;
    sizeIsInScreenSpace = other.sizeIsInScreenSpace;
    material = Move(copy.material);
    distanceToSizeCurve = Move(copy.distanceToSizeCurve);
    distanceToOpacityCurve = Move(copy.distanceToOpacityCurve);
    return Result<void>::Success();
}

Result<void> MaterialBillboardElement::CheckValues() const noexcept {
    if (!math::IsFinite(halfHeight) || halfHeight < 0.0f || !math::IsFinite(halfWidth) ||
        halfWidth < 0.0f) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto valid = material.Validate(); !valid) {
        return valid;
    }

    if (auto valid = distanceToSizeCurve.Validate(); !valid) {
        return valid;
    }

    return distanceToOpacityCurve.Validate();
}

} // namespace rocks
