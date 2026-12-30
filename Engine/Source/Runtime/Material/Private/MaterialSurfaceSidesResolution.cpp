#include <Core/Optional.h>
#include <Material/Material.generated.h>
#include <Material/Material.h>
#include <Material/MaterialBase.generated.h>
#include <Material/MaterialInstance.generated.h>
#include <Material/MaterialInstance.h>
#include <Material/MaterialInstanceParameters.h>
#include <Material/MaterialSurfaceSidesResolution.h>
#include <Object/ObjectRegistry.h>

// blend mode·양면의 인스턴스 사슬 해석이다(Docs/Design/Renderer 37.5a절).
namespace rocks {

Result<MaterialSurfaceSides> ResolveMaterialSurfaceSides(ObjectRegistry& registry,
                                                         const ObjectAccessContext& access,
                                                         ObjectHandle material) noexcept {
    using SidesResult = Result<MaterialSurfaceSides>;
    if (material.IsNull()) {
        return SidesResult::Failure(ErrorCode::InvalidArgument);
    }

    Optional<BlendMode> blendMode;
    Optional<bool> twoSided;
    ObjectHandle current = material;
    for (usize step = 0; step < MaxMaterialInstanceChain; ++step) {
        if (current.IsNull()) {
            return SidesResult::Failure(ErrorCode::NotFound);
        }

        if (auto root = registry.Resolve<Material>(access, current)) {
            auto value = root.Value().Get();
            if (!value) {
                return SidesResult::Failure(value.Error());
            }

            MaterialSurfaceSides sides;
            const material::MaterialTraitsDesc& traits = value.Value()->traits;
            sides.blendMode = blendMode.HasValue() ? blendMode.Value() : traits.blendMode;
            sides.twoSided = twoSided.HasValue() ? twoSided.Value() : traits.twoSided;
            return SidesResult::Success(sides);
        } else if (root.Error() != ErrorCode::TypeMismatch) {
            return SidesResult::Failure(root.Error());
        }

        auto instance = registry.Resolve<MaterialInstance>(access, current);
        if (!instance) {
            return SidesResult::Failure(instance.Error());
        }

        auto value = instance.Value().Get();
        if (!value) {
            return SidesResult::Failure(value.Error());
        }

        const material::MaterialTraitOverrides& own = value.Value()->traitOverrides;
        if (!blendMode.HasValue() && own.blendMode.HasValue()) {
            blendMode = own.blendMode;
        }

        if (!twoSided.HasValue() && own.twoSided.HasValue()) {
            twoSided = own.twoSided;
        }

        current = value.Value()->parent.Handle();
    }

    return SidesResult::Failure(ErrorCode::CorruptData);
}

} // namespace rocks
