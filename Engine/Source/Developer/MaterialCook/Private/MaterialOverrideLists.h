#pragma once

#include <Core/Result.h>
#include <Material/MaterialFunctionInstance.h>
#include <MaterialSchema/MaterialParameterType.h>

namespace rocks::detail {

// type의 override 배열에 visit을 부른다. Instance는 MaterialInstance나 MaterialFunctionInstance다
// (const도 된다). 함수 인스턴스에는 dynamic bool이 없다(UE와 같다 — MaterialSystem 12.9절 MS6c).
// 그 배열이 없는 종류면 Unsupported다.
template <typename Instance, typename Visit>
Result<bool> VisitMaterialOverrides(Instance& instance, material::MaterialParameterType type,
                                    Visit&& visit) noexcept {
    switch (type) {
    case material::MaterialParameterType::Scalar:
        return visit(instance.scalarOverrides);
    case material::MaterialParameterType::Vector:
        return visit(instance.vectorOverrides);
    case material::MaterialParameterType::DoubleVector:
        return visit(instance.doubleVectorOverrides);
    case material::MaterialParameterType::Texture:
        return visit(instance.textureOverrides);
    case material::MaterialParameterType::TextureCollection:
        return visit(instance.textureCollectionOverrides);
    case material::MaterialParameterType::Font:
        return visit(instance.fontOverrides);
    case material::MaterialParameterType::RuntimeVirtualTexture:
        return visit(instance.virtualTextureOverrides);
    case material::MaterialParameterType::SparseVolumeTexture:
        return visit(instance.sparseVolumeTextureOverrides);
    case material::MaterialParameterType::ParameterCollection:
        return visit(instance.collectionOverrides);
    case material::MaterialParameterType::StaticSwitch:
        return visit(instance.staticSwitchOverrides);
    case material::MaterialParameterType::StaticComponentMask:
        return visit(instance.staticComponentMaskOverrides);
    case material::MaterialParameterType::StaticEnum:
        return visit(instance.staticEnumOverrides);
    case material::MaterialParameterType::DynamicBool:
        if constexpr (requires { instance.dynamicBoolOverrides; }) {
            return visit(instance.dynamicBoolOverrides);
        } else {
            return Result<bool>::Failure(ErrorCode::Unsupported);
        }
    }

    return Result<bool>::Failure(ErrorCode::InvalidArgument);
}

} // namespace rocks::detail
