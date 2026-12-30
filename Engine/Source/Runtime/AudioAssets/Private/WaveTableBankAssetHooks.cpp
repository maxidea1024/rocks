#include <AudioAssets/WaveTableBankAssetHooks.h>

#include <AssetRuntime/OutermostPackage.h>
#include <AudioAssets/WaveTableBank.generated.h>
#include <AudioAssets/WaveTableBank.h>
#include <Base/Compiler.h>
#include <Core/Move.h>
#include <Meta/GeneratedType.h>
#include <Object/ObjectRegistry.h>

// WaveTable bank 에셋 타입 hook이다(Docs/Design/AudioSystem 3.57.47절 f10b).
namespace rocks {

namespace {

#if ROCKS_WITH_EDITOR_DATA

// target 곡선 에셋의 패키지를 Build 의존으로 더한다(null·자기 패키지는 건너뛴다).
Result<void> AddCurveDependency(const AssetTypeHookContext& context, ObjectHandle target,
                                AssetDependencySink& sink) noexcept {
    if (target.IsNull()) {
        return Result<void>::Success();
    }

    auto id = OutermostPackageId(context.registry, context.access, target);
    if (!id) {
        return Result<void>::Failure(id.Error());
    }

    if (id.Value().IsNull() || id.Value() == context.asset) {
        return Result<void>::Success();
    }

    return sink.Add(id.Value());
}

Result<void> WaveTableBankBuildDependencies(const AssetTypeHookContext& context,
                                            AssetDependencySink& sink) noexcept {
    if (auto base = context.CallBaseBuildDependencies(sink); !base) {
        return base;
    }

    auto borrow = context.registry.Resolve<WaveTableBank>(context.access, context.object);
    if (!borrow) {
        return Result<void>::Failure(borrow.Error());
    }

    auto pointer = borrow.Value().Get();
    if (!pointer) {
        return Result<void>::Failure(pointer.Error());
    }

    const WaveTableBank& bank = *pointer.Value();
    for (usize index = 0; index < bank.entries.Size(); ++index) {
        const WaveTableBankEntry& entry = bank.entries[index];
        ObjectHandle target{};
        if (entry.curve == WaveTableEntryCurve::Shared) {
            target = entry.shared.Handle();
        } else if (entry.curve == WaveTableEntryCurve::Custom) {
            target = entry.custom.asset.Handle();
        }

        if (auto added = AddCurveDependency(context, target, sink); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

#endif

} // namespace

Result<void> RegisterWaveTableBankAssetHooks(AssetTypeHookTable& table,
                                             Array<AssetTypeHookRegistration>& out) noexcept {
#if ROCKS_WITH_EDITOR_DATA
    AssetTypeHooks hooks;
    hooks.buildDependencies = &WaveTableBankBuildDependencies;
    auto registered = table.Register(GeneratedType<WaveTableBank>::Id(), hooks);
    if (!registered) {
        return Result<void>::Failure(registered.Error());
    }

    return out.TryPushBack(Move(registered.Value()));
#else
    (void)table;
    (void)out;
    return Result<void>::Success();
#endif
}

} // namespace rocks
