#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Material/Material.generated.h>
#include <Material/Material.h>
#include <Material/MaterialBase.generated.h>
#include <Material/MaterialInstance.generated.h>
#include <Material/MaterialInstance.h>
#include <Material/MaterialInstanceParameters.h>
#include <Material/MaterialLightBakeResolve.h>
#include <Object/ObjectRegistry.h>

// 조명 굽기 설정의 인스턴스 사슬이다(Docs/Design/MaterialSystem 4.6.1절).
namespace rocks {

namespace {

namespace material_light_bake_resolve {

constexpr LogCategory LogMaterialLightBake{"Material.LightBake"};

// value에 값이 없을 때만 부모 쪽 upper로 채운다(잎에 가까운 값이 이긴다).
template <typename T>
void FillMissing(Optional<T>& value, const Optional<T>& upper) noexcept {
    if (!value.HasValue() && upper.HasValue()) {
        value.Emplace(upper.Value());
    }
}

void FillMissing(MaterialLightBakeOverrides& value,
                 const MaterialLightBakeOverrides& upper) noexcept {
    FillMissing(value.castShadowAsMasked, upper.castShadowAsMasked);
    FillMissing(value.emissiveBoost, upper.emissiveBoost);
    FillMissing(value.diffuseBoost, upper.diffuseBoost);
    FillMissing(value.exportResolutionScale, upper.exportResolutionScale);
}

template <typename T>
T ValueOr(const Optional<T>& value, T fallback) noexcept {
    return value.HasValue() ? value.Value() : fallback;
}

// 비교가 거짓인 NaN은 0이 된다.
float NonNegative(float value) noexcept {
    return value > 0.0f ? value : 0.0f;
}

float ClampScale(float value) noexcept {
    return math::IsNaN(value) ? MinLightBakeExportResolutionScale
                              : math::Clamp(value, MinLightBakeExportResolutionScale,
                                            MaxLightBakeExportResolutionScale);
}

MaterialLightBakeSettings Effective(const MaterialLightBakeSettings& root,
                                    const MaterialLightBakeOverrides& overrides) noexcept {
    MaterialLightBakeSettings settings;
    settings.castShadowAsMasked = ValueOr(overrides.castShadowAsMasked, root.castShadowAsMasked);
    settings.emissiveBoost = NonNegative(ValueOr(overrides.emissiveBoost, root.emissiveBoost));
    settings.diffuseBoost = NonNegative(ValueOr(overrides.diffuseBoost, root.diffuseBoost));
    settings.exportResolutionScale =
        ClampScale(ValueOr(overrides.exportResolutionScale, root.exportResolutionScale));
    return settings;
}

} // namespace material_light_bake_resolve

} // namespace

Result<MaterialLightBakeSettings>
ResolveMaterialLightBakeSettings(ObjectRegistry& registry, const ObjectAccessContext& access,
                                 ObjectHandle material,
                                 const MaterialRootSubstitute& substitute) noexcept {
    using SettingsResult = Result<MaterialLightBakeSettings>;
    if (material.IsNull()) {
        return SettingsResult::Failure(ErrorCode::InvalidArgument);
    }

    MaterialLightBakeOverrides overrides;
    ObjectHandle current = substitute.Follow(material);
    for (usize step = 0; step <= MaxMaterialInstanceChain; ++step) {
        if (current.IsNull()) {
            return SettingsResult::Failure(ErrorCode::NotFound);
        }

        if (auto root = registry.Resolve<Material>(access, current)) {
            auto value = root.Value().Get();
            if (!value) {
                return SettingsResult::Failure(value.Error());
            }

            return SettingsResult::Success(material_light_bake_resolve::Effective(
                value.Value()->lightBakeSettings, overrides));
        } else if (root.Error() != ErrorCode::TypeMismatch) {
            return SettingsResult::Failure(root.Error());
        }

        if (step == MaxMaterialInstanceChain) {
            Log::Error(material_light_bake_resolve::LogMaterialLightBake,
                       "Material instance parent chain exceeds {Limit} steps",
                       static_cast<uint64>(MaxMaterialInstanceChain));
            return SettingsResult::Failure(ErrorCode::CorruptData);
        }

        auto instance = registry.Resolve<MaterialInstance>(access, current);
        auto value = instance ? instance.Value().Get()
                              : Result<MaterialInstance*>::Failure(instance.Error());
        if (!value) {
            return SettingsResult::Failure(value.Error());
        }

        material_light_bake_resolve::FillMissing(overrides, value.Value()->lightBakeOverrides);
        current = substitute.Follow(value.Value()->parent.Handle());
    }

    return SettingsResult::Failure(ErrorCode::CorruptData);
}

} // namespace rocks
