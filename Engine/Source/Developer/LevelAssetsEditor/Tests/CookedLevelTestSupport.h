#pragma once

#include "../../AssetDatabase/Tests/AssetDatabaseTestSupport.h"
#include "../../AssetDatabase/Tests/EditorPackageSetTestSupport.h"

#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/PackageLoad.h>
#include <AssetRuntime/PackageReader.h>
#include <Core/Memory/UniquePtr.h>
#include <LevelAssets/LevelBody.h>
#include <Object/ConstructionContext.h>
#include <Object/ObjectRegistryOptions.h>
#include <World/Level.generated.h>
#include <WorldBody/WorldBody.h>

// 쿠킹한 레벨 패키지를 다시 읽어 보는 시험 도구다(LevelComponentCookTests·LevelStreamingCookTests).
namespace rocks::cooked_level_test {

using namespace editor_set_test;

// 쿠킹 패키지를 읽을 패키지 정책 Registry다(쿠킹 결과마다 새로 — 같은 에셋을 여러 번 읽는다).
inline UniquePtr<ObjectRegistry> MakeLoadRegistry(AssetEnv& env, uint64 serial) noexcept {
    RegistryOptions options;
    options.names = &env.names;
    options.policy.packageNativeType = NativeTypeKey<Package>();
    options.policy.rejectWorldOnly = true;
    auto made = UniquePtr<ObjectRegistry>::TryMake(env.allocator, env.allocator, env.types,
                                                   ContextId{0x4c43434cull, serial}, options);
    return made ? Move(made.Value()) : UniquePtr<ObjectRegistry>();
}

// 쿠킹 패키지를 registry로 읽은 결과다. 다른 패키지의 에셋(Hard 의존)은 null로 둔다.
struct LoadedCookedLevel {
    RootRef<Object> root;
    ObjectHandle package{};
    ObjectHandle asset{};
};

inline bool LoadCooked(AssetEnv& env, ObjectRegistry& registry, Span<const uint8> bytes,
                       LoadedCookedLevel& out) noexcept {
    Array<uint8> copy(env.allocator);
    if (!copy.TryAppend(bytes)) {
        return false;
    }

    PackageLoadOptions options;
    options.read.expectedKind = PackageKind::Cooked;
    auto made = UniquePtr<PackageLoadState>::TryMake(env.allocator, env.allocator, registry,
                                                     env.types, registry.OwnerAccess(), options);
    if (!made || !made.Value()->Prepare(Move(copy), nullptr)) {
        return false;
    }

    ConstructionContext transaction(registry, registry.OwnerAccess());
    PackageLoadState* pointers[1] = {made.Value().Get()};
    ObjectHandle handles[1] = {};
    RootRef<Object> roots[1];
    Array<PackageUnresolvedImport> unresolved(env.allocator);
    PackageInstantiateOptions instantiate;
    instantiate.imports = PackageImportPolicy::NullMissing;
    instantiate.unresolved = &unresolved;
    if (!InstantiatePackages(transaction, Span<PackageLoadState* const>(pointers, 1), instantiate,
                             Span<ObjectHandle>(handles), nullptr) ||
        !transaction.Commit(Span<ObjectHandle>(handles), Span<RootRef<Object>>(roots))) {
        return false;
    }

    out.root = Move(roots[0]);
    out.package = handles[0];
    auto child = registry.FindChild(registry.OwnerAccess(), out.package, StringView());
    out.asset = child ? child.Value() : ObjectHandle{};
    return !out.asset.IsNull();
}

// data의 bulk byte를 푼다(codec·rawBytes는 그 bulk의 값): sidecar 배치면 sidecar 파일 안 entry
// 자리에서, 아니면 패키지 bulk에서. inPackage에 패키지 안인지 둔다.
inline bool CookedBulkBytes(AssetEnv& env, ObjectRegistry& registry,
                            const LoadedCookedLevel& loaded, Span<const uint8> packageBytes,
                            Span<const uint8> sidecar, const BulkDataRef& data,
                            WorldBodyCodec codec, uint64 rawBytes, Array<uint8>& out,
                            bool& inPackage) noexcept {
    out.Clear();
    PackageReadOptions read;
    auto contents = ReadPackage(env.allocator, packageBytes, read);
    if (!contents) {
        return false;
    }

    Span<const uint8> stored{};
    bool found = false;
    for (const PackageBulkEntry& entry : contents.Value().bulkEntries) {
        if (entry.bulkId != data.bulkId) {
            continue;
        }

        found = true;
        inPackage = !IsBulkOutsidePackage(entry.flags);
        if (!inPackage) {
            if (entry.offset + entry.storedBytes > sidecar.Size()) {
                return false;
            }

            stored = sidecar.Slice(static_cast<usize>(entry.offset),
                                   static_cast<usize>(entry.storedBytes));
        } else {
            const Package* owner = Pointer<Package>(registry, loaded.package);
            if (owner == nullptr) {
                return false;
            }

            auto bytes = owner->BulkBytes(data);
            if (!bytes) {
                return false;
            }

            stored = bytes.Value();
        }
    }

    Array<uint8> scratch(env.allocator);
    auto bytes = DecodeWorldBodyBytes(codec, rawBytes, MaxLevelBodyBytes, stored, scratch);
    return found && bytes && out.TryAppend(bytes.Value()).IsOk();
}

// 쿠킹한 본문(풀린 graph byte)을 새 Registry로 읽어 fn(registry, level)을 부른다. fn의 결과를
// 돌려주고, 읽지 못하면 거짓이다.
template <class Fn>
bool WithCookedBody(AssetEnv& env, Span<const uint8> bytes, const WorldBodyTables& tables,
                    Fn&& fn) noexcept {
    RegistryOptions options;
    options.names = &env.names;
    ObjectRegistry registry(env.allocator, env.types, ContextId{0x4c434244ull, 1}, options);
    const ObjectAccessContext access = registry.OwnerAccess();
    ObjectAccessScope scope(access);
    bool read = false;
    {
        WorldBodyLoadOptions load;
        load.configuration = ClassDefaultsConfiguration::Cooked;
        auto stage =
            BeginLevelBody(env.allocator, registry, env.types, access, bytes, tables, load);
        if (stage && ValidateWorldBody(*stage.Value())) {
            ConstructionContext transaction(registry, access);
            auto root = CommitLevelBody(*stage.Value(), transaction, {});
            const Level* level = root ? Pointer<Level>(registry, root.Value().Handle()) : nullptr;
            read = level != nullptr && fn(registry, *level);
        }
    }

    return registry.Shutdown(access).IsOk() && read;
}

} // namespace rocks::cooked_level_test
