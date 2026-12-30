#include <Core/Math/MathUtility.h>
#include <Core/Optional.h>
#include <Material/Material.generated.h>
#include <Material/Material.h>
#include <Material/MaterialBase.generated.h>
#include <Material/MaterialInstance.generated.h>
#include <Material/MaterialInstance.h>
#include <Material/MaterialInstanceParameters.h>
#include <Material/MaterialWorldOffsetResolution.h>
#include <Object/ObjectRegistry.h>

// 최대 WPO 변위의 인스턴스 사슬 해석이다(Docs/Design/Renderer 53.5절 FU5).
namespace rocks {

Result<float> ResolveMaterialMaxWorldPositionOffset(ObjectRegistry& registry,
                                                    const ObjectAccessContext& access,
                                                    ObjectHandle material) noexcept {
    using FloatResult = Result<float>;
    if (material.IsNull()) {
        return FloatResult::Failure(ErrorCode::InvalidArgument);
    }

    Optional<float> limit;
    ObjectHandle current = material;
    for (usize step = 0; step < MaxMaterialInstanceChain; ++step) {
        if (current.IsNull()) {
            return FloatResult::Failure(ErrorCode::NotFound);
        }

        if (auto root = registry.Resolve<Material>(access, current)) {
            auto value = root.Value().Get();
            if (!value) {
                return FloatResult::Failure(value.Error());
            }

            const float result =
                limit.HasValue() ? limit.Value() : value.Value()->traits.maxWorldPositionOffset;
            if (!math::IsFinite(result)) {
                return FloatResult::Failure(ErrorCode::CorruptData);
            }

            return FloatResult::Success(math::Max(result, 0.0f));
        } else if (root.Error() != ErrorCode::TypeMismatch) {
            return FloatResult::Failure(root.Error());
        }

        auto instance = registry.Resolve<MaterialInstance>(access, current);
        if (!instance) {
            return FloatResult::Failure(instance.Error());
        }

        auto value = instance.Value().Get();
        if (!value) {
            return FloatResult::Failure(value.Error());
        }

        const material::MaterialTraitOverrides& own = value.Value()->traitOverrides;
        if (!limit.HasValue() && own.maxWorldPositionOffset.HasValue()) {
            limit = own.maxWorldPositionOffset;
        }

        current = value.Value()->parent.Handle();
    }

    return FloatResult::Failure(ErrorCode::CorruptData);
}

} // namespace rocks
