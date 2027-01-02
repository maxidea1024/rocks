#include "InputAssetIdCheck.h"

#include <AssetRuntime/AssetManager.h>
#include <Attenuation/ShapeAttenuation.h>
#include <CurveAssets/CurveAssetSlot.h>
#include <CurveAssets/FloatCurveAsset.generated.h>
#include <InputActions/Haptics/HapticAttenuation.generated.h>
#include <InputActions/Haptics/HapticAttenuation.h>
#include <InputActions/Haptics/HapticEffectAsset.generated.h>
#include <InputActions/Haptics/HapticEffectAsset.h>
#include <InputActions/InputAssetAccess.h>
#include <InputActions/InputContextCollect.h>
#include <Object/ObjectRegistry.h>

namespace rocks::input {

Result<void> CollectInputContext(AssetManager& assets, const AssetLease& context,
                                 InputContextBundle& bundle) noexcept {
    Result<void> collected = Result<void>::Success();
    auto opened = assets.With(context, [&](ObjectHandle object) noexcept {
        ObjectRegistry& registry = assets.Registry();
        collected = CollectInputContext(registry, registry.OwnerAccess(), object, bundle);
    });
    if (!opened) {
        return opened;
    }

    return collected;
}

Result<void> CopyHapticEffect(ObjectRegistry& registry, const ObjectAccessContext& access,
                              ObjectHandle effect, HapticEffect& out) noexcept {
    auto borrow = registry.Resolve<HapticEffectAsset>(access, effect);
    auto pointer =
        borrow ? borrow.Value().Get() : Result<HapticEffectAsset*>::Failure(borrow.Error());
    if (!pointer) {
        return Result<void>::Failure(pointer.Error());
    }

    const HapticEffectAsset& asset = *pointer.Value();
    // 사본에 다 만든 뒤(채널 커브 slot 평탄화 포함 — 2.9절 IA9) 옮긴다(실패면 out 그대로).
    HapticEffect staged(out.channels.GetAllocator());
    Result<void> copied = staged.TryCopyFrom(asset.effect);
    for (usize index = 0; copied && index < staged.channels.Size(); ++index) {
        HapticChannel& channel = staged.channels[index];
        copied = TryResolveCurveSlot(registry, access, asset.curveAssets, channel.curveAsset,
                                     channel.curve);
    }

    if (copied) {
        staged.id = asset.EffectiveId();
        WarnIgnoredAssetId("haptic effect", asset.Id(), asset.effect.id);
        out = Move(staged);
    }

    return copied;
}

Result<void> CopyHapticEffect(AssetManager& assets, const AssetLease& effect,
                              HapticEffect& out) noexcept {
    Result<void> copied = Result<void>::Success();
    auto opened = assets.With(effect, [&](ObjectHandle object) noexcept {
        ObjectRegistry& registry = assets.Registry();
        copied = CopyHapticEffect(registry, registry.OwnerAccess(), object, out);
    });
    if (!opened) {
        return opened;
    }

    return copied;
}

Result<void> CopyHapticAttenuation(ObjectRegistry& registry, const ObjectAccessContext& access,
                                   ObjectHandle attenuation,
                                   ShapeAttenuationSettings& out) noexcept {
    auto borrow = registry.Resolve<HapticAttenuation>(access, attenuation);
    auto pointer =
        borrow ? borrow.Value().Get() : Result<HapticAttenuation*>::Failure(borrow.Error());
    if (!pointer) {
        return Result<void>::Failure(pointer.Error());
    }

    const HapticAttenuation& asset = *pointer.Value();
    ShapeAttenuationSettings staged(out.customCurve.GetAllocator());
    Result<void> copied = staged.TryCopyFrom(asset.attenuation);
    if (copied && !asset.customCurveAsset.Handle().IsNull()) {
        auto curve = registry.Resolve<FloatCurveAsset>(access, asset.customCurveAsset.Handle());
        auto source =
            curve ? curve.Value().Get() : Result<FloatCurveAsset*>::Failure(curve.Error());
        copied = source ? staged.customCurve.TryCopyFrom(source.Value()->curve)
                        : Result<void>::Failure(source.Error());
    }

    if (copied) {
        copied = ValidateShapeAttenuation(staged.View());
    }

    if (copied) {
        out = Move(staged);
    }

    return copied;
}

Result<void> CopyHapticAttenuation(AssetManager& assets, const AssetLease& attenuation,
                                   ShapeAttenuationSettings& out) noexcept {
    Result<void> copied = Result<void>::Success();
    auto opened = assets.With(attenuation, [&](ObjectHandle object) noexcept {
        ObjectRegistry& registry = assets.Registry();
        copied = CopyHapticAttenuation(registry, registry.OwnerAccess(), object, out);
    });
    return opened ? Move(copied) : Move(opened);
}

} // namespace rocks::input
