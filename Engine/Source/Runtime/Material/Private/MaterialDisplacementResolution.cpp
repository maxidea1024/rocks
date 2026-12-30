#include <Core/Math/MathUtility.h>
#include <Core/Optional.h>
#include <Material/Material.generated.h>
#include <Material/Material.h>
#include <Material/MaterialBase.generated.h>
#include <Material/MaterialDisplacementResolution.h>
#include <Material/MaterialInstance.generated.h>
#include <Material/MaterialInstance.h>
#include <Material/MaterialInstanceParameters.h>
#include <Object/ObjectRegistry.h>

// 변위 값의 인스턴스 사슬 해석이다(Docs/Design/Polyte 9.2절).
namespace rocks {

namespace material_displacement_resolution {

// 사슬에서 모은 override다.
struct Overrides {
    Optional<bool> enableTessellation;
    Optional<float> magnitude;
    Optional<float> center;
    Optional<bool> enableFade;
    Optional<float> fadeStartSizePixels;
    Optional<float> fadeEndSizePixels;
};

// 잎에서 뿌리로 가며 처음 만난 값만 남긴다.
template <typename T>
void TakeFirst(Optional<T>& kept, const Optional<T>& own) noexcept {
    if (!kept.HasValue() && own.HasValue()) {
        kept = own;
    }
}

template <typename T>
void Override(const Optional<T>& from, T& to) noexcept {
    if (from.HasValue()) {
        to = from.Value();
    }
}

bool IsValid(const material::MaterialDisplacementTraits& traits) noexcept {
    return math::IsFinite(traits.magnitude) && math::IsFinite(traits.center) &&
           math::IsFinite(traits.fadeStartSizePixels) && math::IsFinite(traits.fadeEndSizePixels) &&
           traits.fadeStartSizePixels >= 0.0f && traits.fadeEndSizePixels >= 0.0f;
}

} // namespace material_displacement_resolution

Result<material::MaterialDisplacementTraits>
ResolveMaterialDisplacement(ObjectRegistry& registry, const ObjectAccessContext& access,
                            ObjectHandle material) noexcept {
    using namespace material_displacement_resolution;
    using Out = Result<material::MaterialDisplacementTraits>;
    if (material.IsNull()) {
        return Out::Failure(ErrorCode::InvalidArgument);
    }

    Overrides kept;
    ObjectHandle current = material;
    for (usize step = 0; step < MaxMaterialInstanceChain; ++step) {
        if (current.IsNull()) {
            return Out::Failure(ErrorCode::NotFound);
        }

        if (auto root = registry.Resolve<Material>(access, current)) {
            auto value = root.Value().Get();
            if (!value) {
                return Out::Failure(value.Error());
            }

            material::MaterialDisplacementTraits result = value.Value()->traits.displacement;
            Override(kept.enableTessellation, result.enableTessellation);
            Override(kept.magnitude, result.magnitude);
            Override(kept.center, result.center);
            Override(kept.enableFade, result.enableFade);
            Override(kept.fadeStartSizePixels, result.fadeStartSizePixels);
            Override(kept.fadeEndSizePixels, result.fadeEndSizePixels);
            return IsValid(result) ? Out::Success(result) : Out::Failure(ErrorCode::CorruptData);
        } else if (root.Error() != ErrorCode::TypeMismatch) {
            return Out::Failure(root.Error());
        }

        auto instance = registry.Resolve<MaterialInstance>(access, current);
        if (!instance) {
            return Out::Failure(instance.Error());
        }

        auto value = instance.Value().Get();
        if (!value) {
            return Out::Failure(value.Error());
        }

        const material::MaterialTraitOverrides& own = value.Value()->traitOverrides;
        TakeFirst(kept.enableTessellation, own.enableTessellation);
        TakeFirst(kept.magnitude, own.displacementMagnitude);
        TakeFirst(kept.center, own.displacementCenter);
        TakeFirst(kept.enableFade, own.enableDisplacementFade);
        TakeFirst(kept.fadeStartSizePixels, own.displacementFadeStartSizePixels);
        TakeFirst(kept.fadeEndSizePixels, own.displacementFadeEndSizePixels);
        current = value.Value()->parent.Handle();
    }

    return Out::Failure(ErrorCode::CorruptData);
}

} // namespace rocks
