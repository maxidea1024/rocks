#include <Core/Diagnostics/Log.h>
#include <Material/Material.generated.h>
#include <Material/Material.h>
#include <Material/MaterialBase.generated.h>
#include <Material/MaterialInstance.generated.h>
#include <Material/MaterialInstance.h>
#include <Material/MaterialPhysicalMaterial.h>
#include <Object/ObjectRegistry.h>

// 머티리얼 사슬의 물리 재질 해석이다(Docs/Design/PhysicsModule 7.1.32절 PH7b1a).
namespace rocks {

namespace {

constexpr LogCategory LogMaterialPhysics{"Material.PhysicalMaterial"};

} // namespace

Result<ObjectHandle>
ResolveMaterialPhysicalMaterial(ObjectRegistry& registry, const ObjectAccessContext& access,
                                ObjectHandle material,
                                const MaterialRootSubstitute& substitute) noexcept {
    using HandleResult = Result<ObjectHandle>;
    if (material.IsNull()) {
        return HandleResult::Failure(ErrorCode::InvalidArgument);
    }

    // 순환 경고에 찍을 처음 인스턴스의 에셋 id다(handle 칸 번호는 사용자에게 뜻이 없다).
    AssetId origin{};
    ObjectHandle current = substitute.Follow(material);
    for (usize step = 0; step < MaxMaterialPhysicalMaterialChain; ++step) {
        // 사슬 끝(부모 없는 인스턴스)은 엔진 기본이다(UE — 부모가 없으면 DefaultPhysMaterial).
        if (current.IsNull()) {
            return HandleResult::Success(ObjectHandle{});
        }

        if (auto root = registry.Resolve<Material>(access, current)) {
            auto value = root.Value().Get();
            if (!value) {
                return HandleResult::Failure(value.Error());
            }

            return HandleResult::Success(value.Value()->physicalMaterial.Handle());
        } else if (root.Error() != ErrorCode::TypeMismatch) {
            return HandleResult::Failure(root.Error());
        }

        auto instance = registry.Resolve<MaterialInstance>(access, current);
        if (!instance) {
            return HandleResult::Failure(instance.Error());
        }

        auto value = instance.Value().Get();
        if (!value) {
            return HandleResult::Failure(value.Error());
        }

        if (step == 0) {
            origin = value.Value()->Id();
        }

        if (value.Value()->overridePhysicalMaterial) {
            return HandleResult::Success(value.Value()->physicalMaterial.Handle());
        }

        current = substitute.Follow(value.Value()->parent.Handle());
    }

    Log::Warning(LogMaterialPhysics,
                 "Material instance {Asset} physical material chain exceeds {Limit} steps; using "
                 "the engine default physical material",
                 origin, static_cast<uint64>(MaxMaterialPhysicalMaterialChain));
    return HandleResult::Success(ObjectHandle{});
}

} // namespace rocks
