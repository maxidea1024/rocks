// 바깥 끝 Package id(PhysicsModule 7.1.30절 PH6e5a — 텍스처 쿠킹 사본을 옮김).
#include <AssetRuntime/OutermostPackage.h>

#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/Package.h>
#include <Meta/GeneratedType.h>
#include <Object/ObjectRegistry.h>

namespace rocks {

Result<AssetId> OutermostPackageId(ObjectRegistry& registry, const ObjectAccessContext& access,
                                   ObjectHandle object) noexcept {
    auto outermost = registry.GetOutermost(access, object);
    if (!outermost) {
        return Result<AssetId>::Failure(outermost.Error());
    }

    auto type = registry.AcquireType(access, outermost.Value());
    if (!type) {
        return Result<AssetId>::Failure(type.Error());
    }

    if (!type.Value().IsA(TypeIdOf<Package>())) {
        return Result<AssetId>::Success(AssetId{});
    }

    auto package = registry.Resolve<Package>(access, outermost.Value());
    if (!package) {
        return Result<AssetId>::Failure(package.Error());
    }

    auto value = package.Value().Get();
    if (!value) {
        return Result<AssetId>::Failure(value.Error());
    }

    return Result<AssetId>::Success(value.Value()->Id());
}

} // namespace rocks
