#include "PrefabNativeEditData.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Base/Compiler.h>
#include <Core/Containers/Array.h>
#include <Core/Diagnostics/Log.h>
#include <Object/NativeEditData.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeLease.h>

namespace rocks {

namespace {

constexpr LogCategory LogPrefabNativeEditData{"Prefab"};

Result<void> PrefabNativeFail(AssetDiagnostic* failure, AssetDiagnosticCode code, ErrorCode error,
                              AssetId asset) noexcept {
    if (failure != nullptr && failure->code == AssetDiagnosticCode::None) {
        *failure = AssetDiagnostic{};
        failure->code = error == ErrorCode::OutOfMemory ? AssetDiagnosticCode::None : code;
        failure->error = error;
        failure->asset = asset;
    }

    return Result<void>::Failure(error);
}

// object의 레벨 저장용 native 편집 데이터 크기다. hook이 없으면 0이다.
Result<usize> NativeEditDataSize(ObjectRegistry& registry, const ObjectAccessContext& access,
                                 ObjectHandle object, Array<uint8>& scratch) noexcept {
    auto hooked = HasNativeEditData(registry, access, object);
    if (!hooked) {
        return Result<usize>::Failure(hooked.Error());
    }

    scratch.Clear();
#if ROCKS_WITH_EDITOR_DATA
    if (hooked.Value()) {
        if (auto written = WriteNodeNativeEditData(registry, access, object,
                                                   NativeEditDataPurpose::LevelSave, scratch);
            !written) {
            return Result<usize>::Failure(written.Error());
        }
    }
#endif

    return Result<usize>::Success(scratch.Size());
}

} // namespace

Result<void> RefusePrefabNativeEditData(World& world, Span<const ObjectHandle> objects,
                                        AssetId asset, AssetDiagnostic* failure) noexcept {
    ObjectRegistry& registry = world.Objects();
    const ObjectAccessContext access = world.Access();
    Array<uint8> scratch(registry.ObjectAllocator());
    usize refused = 0;
    for (const ObjectHandle object : objects) {
        auto size = NativeEditDataSize(registry, access, object, scratch);
        if (!size) {
            return PrefabNativeFail(failure, AssetDiagnosticCode::None, size.Error(), asset);
        }

        if (size.Value() == 0) {
            continue;
        }

        auto lease = registry.AcquireType(access, object);
        if (!lease) {
            return PrefabNativeFail(failure, AssetDiagnosticCode::None, lease.Error(), asset);
        }

        const Span<const char> name = lease.Value().Schema().name;
        Log::Error(LogPrefabNativeEditData,
                   "Prefab {Prefab} cannot hold {Type} #{Slot}: its {Bytes} bytes of native edit "
                   "data (terrain, painted foliage) are saved only with a level and would be lost",
                   asset.value, StringView(name.Data(), name.Size()), object.slot, size.Value());
        ++refused;
    }

    if (refused != 0) {
        return PrefabNativeFail(failure, AssetDiagnosticCode::PrefabUnsaveableNode,
                                ErrorCode::Unsupported, asset);
    }

    return Result<void>::Success();
}

Result<void> RefusePrefabActorsNativeEditData(World& world, Span<const ObjectHandle> actors,
                                              AssetId asset, AssetDiagnostic* failure) noexcept {
    ObjectRegistry& registry = world.Objects();
    Array<ObjectHandle> objects(registry.ObjectAllocator());
    for (const ObjectHandle actor : actors) {
        if (auto pushed = objects.TryPushBack(actor); !pushed) {
            return PrefabNativeFail(failure, AssetDiagnosticCode::None, pushed.Error(), asset);
        }

        if (auto collected =
                registry.CollectInners(world.Access(), actor, InnerOrder::DepthFirst, objects);
            !collected) {
            return PrefabNativeFail(failure, AssetDiagnosticCode::None, collected.Error(), asset);
        }
    }

    return RefusePrefabNativeEditData(world, objects.View(), asset, failure);
}

Result<void> RefusePrefabInstanceNativeEditData(World& world,
                                                const HashMap<ObjectHandle, uint32>& numbers,
                                                AssetId asset, AssetDiagnostic* failure) noexcept {
    Array<ObjectHandle> objects(world.Objects().ObjectAllocator());
    if (auto reserved = objects.TryReserve(numbers.Count()); !reserved) {
        return PrefabNativeFail(failure, AssetDiagnosticCode::None, reserved.Error(), asset);
    }

    numbers.ForEach([&objects](const ObjectHandle& handle, uint32) noexcept {
        (void)objects.TryPushBack(handle);
    });
    return RefusePrefabNativeEditData(world, objects.View(), asset, failure);
}

} // namespace rocks
