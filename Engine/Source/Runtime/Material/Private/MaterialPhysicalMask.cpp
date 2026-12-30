#include <Material/Material.generated.h>
#include <Material/Material.h>
#include <Material/MaterialBase.generated.h>
#include <Material/MaterialInstance.generated.h>
#include <Material/MaterialInstance.h>
#include <Material/MaterialPhysicalMask.h>
#include <Object/ObjectRegistry.h>

// 머티리얼의 물리 재질 마스크 해석이다(Docs/Design/PhysicsModule 14.7절).
namespace rocks {

namespace {

// Material과 MaterialInstance가 같은 이름의 두 필드를 가진다.
template <class T>
MaterialPhysicalMask ReadPhysicalMask(const T& material) noexcept {
    MaterialPhysicalMask out;
    bool any = false;
    for (usize color = 0; color < MaterialMaskColorCount; ++color) {
        out.materials[color] =
            material.physicalMaterialMap.At(static_cast<MaterialMaskColor>(color)).Handle();
        any = any || !out.materials[color].IsNull();
    }

    const ObjectHandle mask = material.physicalMaterialMask.Handle();
    if (!any || mask.IsNull()) {
        return MaterialPhysicalMask{};
    }

    out.mask = mask;
    return out;
}

} // namespace

Result<MaterialPhysicalMask> ResolveMaterialPhysicalMask(ObjectRegistry& registry,
                                                         const ObjectAccessContext& access,
                                                         ObjectHandle material) noexcept {
    using MaskResult = Result<MaterialPhysicalMask>;
    if (material.IsNull()) {
        return MaskResult::Failure(ErrorCode::InvalidArgument);
    }

    if (auto root = registry.Resolve<Material>(access, material)) {
        auto value = root.Value().Get();
        return value ? MaskResult::Success(ReadPhysicalMask(*value.Value()))
                     : MaskResult::Failure(value.Error());
    } else if (root.Error() != ErrorCode::TypeMismatch) {
        return MaskResult::Failure(root.Error());
    }

    auto instance = registry.Resolve<MaterialInstance>(access, material);
    if (!instance) {
        return MaskResult::Failure(instance.Error());
    }

    auto value = instance.Value().Get();
    return value ? MaskResult::Success(ReadPhysicalMask(*value.Value()))
                 : MaskResult::Failure(value.Error());
}

} // namespace rocks
