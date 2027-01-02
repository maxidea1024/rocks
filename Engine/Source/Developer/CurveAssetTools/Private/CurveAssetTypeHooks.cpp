#include <AssetRuntime/AssetBoundsDataExtension.h>
#include <Core/Move.h>
#include <CurveAssets/FloatCurveAsset.generated.h>
#include <CurveAssets/FloatCurveAsset.h>
#include <CurveAssets/FloatCurveBoundsData.h>
#include <CurveAssetTools/CurveAssetTypeHooks.h>
#include <Object/ObjectRegistry.h>

namespace rocks {

namespace curve_asset_type_hooks_cpp {

namespace {

Result<SharedPtr<const AssetBoundsData>> ReadFloatCurveBoundsData(Allocator& allocator,
                                                                  ObjectRegistry& registry,
                                                                  const ObjectAccessContext& access,
                                                                  ObjectHandle object) noexcept {
    using DataResult = Result<SharedPtr<const AssetBoundsData>>;
    auto data = SharedPtr<FloatCurveBoundsData>::TryMake(allocator, allocator);
    if (!data) {
        return DataResult::Failure(data.Error());
    }

    auto borrowed = registry.Resolve<FloatCurveAsset>(access, object);
    if (!borrowed) {
        return DataResult::Failure(borrowed.Error());
    }

    auto asset = borrowed.Value().Get();
    if (!asset) {
        return DataResult::Failure(asset.Error());
    }

    if (auto copied = data.Value()->curve.TryCopyFrom(asset.Value()->curve); !copied) {
        return DataResult::Failure(copied.Error());
    }

    return DataResult::Success(SharedPtr<const AssetBoundsData>(Move(data.Value())));
}

constexpr AssetBoundsDataHook FloatCurveBoundsDataHook{&ReadFloatCurveBoundsData};

} // namespace

} // namespace curve_asset_type_hooks_cpp

Result<void> RegisterCurveAssetTypeHooks(AssetTypeHookTable& table,
                                         Array<AssetTypeHookRegistration>& tokens) noexcept {
    AssetTypeHooks hooks;
    hooks.extension = &curve_asset_type_hooks_cpp::FloatCurveBoundsDataHook;
    hooks.extensionKind = AssetBoundsDataExtension;
    auto registered = table.Register(GeneratedType<FloatCurveAsset>::Id(), hooks);
    if (!registered) {
        return Result<void>::Failure(registered.Error());
    }

    return tokens.TryPushBack(Move(registered.Value()));
}

} // namespace rocks
