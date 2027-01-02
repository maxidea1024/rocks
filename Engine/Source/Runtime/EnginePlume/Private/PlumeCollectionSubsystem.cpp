#include <EnginePlume/PlumeCollectionSubsystem.h>

#include "EnginePlumeLog.h"
#include "PlumeMakeRuntimePort.h"

#include <AssetRuntime/AssetManager.h>
#include <AssetRuntime/OutermostPackage.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringBuilder.h>
#include <EngineAssets/ComponentAssetLoader.h>
#include <EnginePlume/PlumeCollectionValues.generated.h>
#include <EnginePlume/PlumeRegistryMeshBoundsLookup.h>
#include <EnginePlume/PlumeSystemRuntimeData.h>
#include <Meta/GeneratedType.h>
#include <Object/ObjectRegistry.h>
#include <Plume/PlumeParameterCollection.generated.h>
#include <Plume/PlumeParameterCollection.h>
#include <Plume/PlumeParameterCollectionInstance.generated.h>
#include <Plume/PlumeParameterCollectionInstance.h>
#include <Plume/PlumeTypeClass.h>
#include <Plume/PlumeTypeLayout.h>
#include <Plume/PlumeTypeRegistry.h>

ROCKS_DEFINE_NATIVE_TYPE_KEY(rocks::PlumeCollectionSubsystem)

namespace rocks {

namespace {

// 매개변수 컬렉션 자산 하나의 빌린 값이다(자산 관리자의 Registry — 빌림이 끝나면 포인터도 끝난다).
struct BorrowedCollection {
    ObjectHandle handle;
    Borrow<PlumeParameterCollection> borrow;
    const PlumeParameterCollection* value = nullptr;
};

struct BorrowedInstance {
    Borrow<PlumeParameterCollectionInstance> borrow;
    const PlumeParameterCollectionInstance* value = nullptr;
};

// asset의 대표 객체(found)를 T로 빌린다. class 다름은 그 오류와 Error 로그다.
template <class T, class Out>
Result<void> BorrowAsset(AssetManager& manager, const ObjectAccessContext& access, AssetId asset,
                         ObjectHandle found, const char* what, ObjectHandle& handle,
                         Out& out) noexcept {
    auto borrowed = manager.Registry().Resolve<T>(access, found);
    if (!borrowed) {
        Log::Error(LogEnginePlume, "Plume {What} {Asset} could not be opened ({Error})", what,
                   asset, ErrorCodeName(borrowed.Error()));
        return Result<void>::Failure(borrowed.Error());
    }

    auto value = borrowed.Value().Get();
    if (!value) {
        Log::Error(LogEnginePlume, "Plume {What} {Asset} could not be opened ({Error})", what,
                   asset, ErrorCodeName(value.Error()));
        return Result<void>::Failure(value.Error());
    }

    handle = found;
    out.value = value.Value();
    out.borrow = Move(borrowed.Value());
    return Result<void>::Success();
}

} // namespace

PlumeCollectionSubsystem::PlumeCollectionSubsystem(Allocator& allocator) noexcept
    : allocator_(allocator), worldValues_(allocator), instanceValues_(allocator),
      created_(allocator), layouts_(allocator), assets_(allocator) {
}

PlumeCollectionSubsystem::~PlumeCollectionSubsystem() = default;

WorldSubsystemType PlumeCollectionSubsystem::Type() noexcept {
    WorldSubsystemType type;
    type.key = SubsystemKeyOf<PlumeCollectionSubsystem>();
    type.name = "PlumeCollections";
    type.create = [](Allocator& allocator) noexcept -> Result<UniquePtr<WorldSubsystem>> {
        auto created = UniquePtr<PlumeCollectionSubsystem>::TryMake(allocator, allocator);
        if (!created) {
            return Result<UniquePtr<WorldSubsystem>>::Failure(created.Error());
        }

        return Result<UniquePtr<WorldSubsystem>>::Success(
            UniquePtr<WorldSubsystem>(Move(created.Value())));
    };
    // 전용 서버 World에도 둔다(PUD542 — Set·Get은 되고 읽는 효과만 없다).
    type.shouldCreate = &WorldSubsystemWithPreview;
    return type;
}

Result<void> PlumeCollectionSubsystem::Initialize(World& world) noexcept {
    world_ = &world;
    return Result<void>::Success();
}

void PlumeCollectionSubsystem::Deinitialize(World&) noexcept {
    worldValues_.Clear();
    instanceValues_.Clear();
    created_.Clear();
    layouts_.Clear();
    assets_.Clear();
    world_ = nullptr;
}

AssetManager* PlumeCollectionSubsystem::Manager() const noexcept {
    if (world_ == nullptr) {
        return nullptr;
    }

    const ComponentAssetLoader* loader = world_->GetSubsystem<ComponentAssetLoader>();
    return loader != nullptr ? loader->Manager() : nullptr;
}

Result<SharedPtr<const PlumeCollectionLayout>>
PlumeCollectionSubsystem::LayoutOf(AssetId collection, ObjectHandle object,
                                   const PlumeParameterCollection& asset,
                                   NamePool& names) noexcept {
    for (const CachedLayout& cached : layouts_) {
        if (cached.asset == collection && cached.object == object) {
            return Result<SharedPtr<const PlumeCollectionLayout>>::Success(cached.layout);
        }
    }

    // PlumeCollectionLayout::Make는 잘못된 컬렉션마다 Error 로그를 낸다.
    auto made = PlumeCollectionLayout::Make(allocator_, asset, collection, names);
    if (!made) {
        return made;
    }

    CachedLayout cached;
    cached.asset = collection;
    cached.object = object;
    cached.layout = made.Value();
    if (auto pushed = layouts_.TryPushBack(Move(cached)); !pushed) {
        return Result<SharedPtr<const PlumeCollectionLayout>>::Failure(pushed.Error());
    }

    return made;
}

Result<ObjectHandle> PlumeCollectionSubsystem::HoldAsset(AssetManager& manager, AssetId asset,
                                                         const char* what) noexcept {
    using Held = Result<ObjectHandle>;
    for (const HeldAsset& held : assets_) {
        if (held.asset == asset) {
            return Held::Success(held.lease.Object());
        }
    }

    // 값과 포트 실행 객체가 자산 객체에서 왔으므로 World가 끝날 때까지 상주를 쥔다(12.12.4절 —
    // 시스템이 모두 내려가도 World 값은 산다). 새 판은 watch가 본다(12.12.8절).
    auto lease = manager.AcquireResidentLease(asset);
    if (!lease) {
        Log::Error(LogEnginePlume, "Plume {What} {Asset} is not loaded in the World ({Error})",
                   what, asset, ErrorCodeName(lease.Error()));
        return Held::Failure(lease.Error());
    }

    HeldAsset held;
    held.asset = asset;
    held.watch.Note(manager, asset);
    held.lease = Move(lease.Value());
    const ObjectHandle object = held.lease.Object();
    if (auto pushed = assets_.TryPushBack(Move(held)); !pushed) {
        return Held::Failure(pushed.Error());
    }

    return Held::Success(object);
}

Result<AssetId> PlumeCollectionSubsystem::InstanceCollection(AssetId instance) noexcept {
    using Found = Result<AssetId>;
    AssetManager* manager = Manager();
    if (manager == nullptr) {
        Log::Error(LogEnginePlume,
                   "Plume parameter collection instance {Instance}: the World has no asset manager",
                   instance);
        return Found::Failure(world_ == nullptr ? ErrorCode::WrongContext : ErrorCode::NotReady);
    }

    ObjectRegistry& registry = manager->Registry();
    const ObjectAccessContext access = registry.OwnerAccess();
    auto instanceObject = HoldAsset(*manager, instance, "parameter collection instance");
    if (!instanceObject) {
        return Found::Failure(instanceObject.Error());
    }

    ObjectHandle handle;
    BorrowedInstance borrowed;
    if (auto opened = BorrowAsset<PlumeParameterCollectionInstance>(
            *manager, access, instance, instanceObject.Value(), "parameter collection instance",
            handle, borrowed);
        !opened) {
        return Found::Failure(opened.Error());
    }

    const ObjectHandle owner = borrowed.value->collection.Handle();
    if (owner.IsNull()) {
        Log::Error(LogEnginePlume,
                   "Plume parameter collection instance {Instance} has no collection", instance);
        return Found::Failure(ErrorCode::InvalidArgument);
    }

    // 컬렉션은 자기 패키지의 대표 객체다(형식 컬렉션 표의 id 규칙 — 12.12.10절).
    auto id = OutermostPackageId(registry, access, owner);
    if (!id || id.Value().IsNull()) {
        const ErrorCode error = id ? ErrorCode::InvalidArgument : id.Error();
        Log::Error(LogEnginePlume,
                   "Plume parameter collection instance {Instance}: its collection has no asset "
                   "id ({Error})",
                   instance, ErrorCodeName(error));
        return Found::Failure(error);
    }

    return Found::Success(id.Value());
}

Result<RootRef<PlumeCollectionValues>> PlumeCollectionSubsystem::MakeValues(AssetId collection,
                                                                            AssetId seed) noexcept {
    using Made = Result<RootRef<PlumeCollectionValues>>;
    AssetManager* manager = Manager();
    if (manager == nullptr) {
        Log::Error(LogEnginePlume,
                   "Plume parameter collection {Collection}: the World has no asset manager",
                   collection);
        return Made::Failure(world_ == nullptr ? ErrorCode::WrongContext : ErrorCode::NotReady);
    }

    ObjectRegistry& registry = manager->Registry();
    NamePool* names = registry.Names();
    if (names == nullptr) {
        return Made::Failure(ErrorCode::NotReady);
    }

    const ObjectAccessContext access = registry.OwnerAccess();
    auto collectionObject = HoldAsset(*manager, collection, "parameter collection");
    if (!collectionObject) {
        return Made::Failure(collectionObject.Error());
    }

    ObjectHandle seedObject;
    if (!seed.IsNull()) {
        auto held = HoldAsset(*manager, seed, "parameter collection instance");
        if (!held) {
            return Made::Failure(held.Error());
        }

        seedObject = held.Value();
    }

    SharedPtr<PlumeCollectionStore> store;
    {
        BorrowedCollection asset;
        if (auto opened = BorrowAsset<PlumeParameterCollection>(
                *manager, access, collection, collectionObject.Value(), "parameter collection",
                asset.handle, asset);
            !opened) {
            return Made::Failure(opened.Error());
        }

        auto layout = LayoutOf(collection, asset.handle, *asset.value, *names);
        if (!layout) {
            return Made::Failure(layout.Error());
        }

        auto created = PlumeCollectionStore::Create(allocator_, layout.Value());
        if (!created) {
            return Made::Failure(created.Error());
        }

        store = Move(created.Value());

        // seed가 있으면 그 인스턴스 자산, 없으면 기본 인스턴스를 입힌다(12.12.4절).
        BorrowedInstance instance;
        if (!seed.IsNull()) {
            ObjectHandle seedHandle;
            if (auto opened = BorrowAsset<PlumeParameterCollectionInstance>(
                    *manager, access, seed, seedObject, "parameter collection instance", seedHandle,
                    instance);
                !opened) {
                return Made::Failure(opened.Error());
            }

            if (instance.value->collection.Handle() != asset.handle) {
                Log::Error(LogEnginePlume,
                           "Plume parameter collection instance {Instance} does not belong to "
                           "collection {Collection}",
                           seed, collection);
                return Made::Failure(ErrorCode::InvalidArgument);
            }
        } else if (const ObjectHandle defaultHandle = asset.value->defaultInstance.Handle();
                   !defaultHandle.IsNull()) {
            auto borrowed =
                registry.Resolve<PlumeParameterCollectionInstance>(access, defaultHandle);
            if (!borrowed) {
                return Made::Failure(borrowed.Error());
            }

            auto value = borrowed.Value().Get();
            if (!value) {
                return Made::Failure(value.Error());
            }

            if (value.Value()->collection.Handle() == asset.handle) {
                instance.value = value.Value();
                instance.borrow = Move(borrowed.Value());
            } else {
                Log::Warning(LogEnginePlume,
                             "Plume parameter collection {Collection}: its default instance "
                             "belongs to another collection; its overrides are not applied",
                             collection);
            }
        }

        if (instance.value != nullptr) {
            if (auto applied =
                    store->ApplyOverrides(instance.value->overrides.View(),
                                          instance.value->overrideObjects.View(), *names);
                !applied) {
                return Made::Failure(applied.Error());
            }
        }

        // DataPort 매개변수의 포트 실행 객체(실행 데이터의 Object 포트와 같은 만들기 — 12.12.4절).
        StringBuilder<> owner(allocator_);
        if (!owner.TryAppendFormat("{}", collection)) {
            return Made::Failure(ErrorCode::OutOfMemory);
        }

        PlumeRegistryMeshBoundsLookup meshBounds(registry);
        Array<ObjectHandle> warnedMeshes(allocator_);
        PlumeRuntimePortInput portInput;
        portInput.kind = "parameter collection";
        portInput.owner = owner.View();
        portInput.registry = &registry;
        portInput.access = &access;
        portInput.meshBounds = &meshBounds;
        portInput.warnedMeshes = &warnedMeshes;
        const Span<const PlumeCollectionLayoutEntry> entries = store->Layout().Entries();
        for (usize index = 0; index < entries.Size(); ++index) {
            const PlumeCollectionLayoutEntry& entry = entries[index];
            if (PlumeTypeRegistry::Layout(entry.type)->typeClass != PlumeTypeClass::DataPort) {
                continue;
            }

            auto runtime = PlumeMakeRuntimePort(portInput, entry.type, entry.name.View(), index,
                                                store->ObjectAt(entry.objectSlot));
            if (!runtime) {
                return Made::Failure(runtime.Error());
            }

            if (auto set = store->SetPortRuntime(entry.objectSlot, Move(runtime.Value())); !set) {
                return Made::Failure(set.Error());
            }
        }

        // 처음 값이라 반영 전 값이 따로 없다.
        (void)store->Publish();
    }

    auto object = world_->Objects().NewObject<PlumeCollectionValues>(
        world_->Access(), TypeIdOf<PlumeCollectionValues>());
    if (!object) {
        return object;
    }

    World* const world = world_;
    auto filled = world_->With<PlumeCollectionValues>(object.Value().Handle(),
                                                      [&](PlumeCollectionValues& values) noexcept {
                                                          values.store_ = Move(store);
                                                          values.collection_ = collection;
                                                          values.seed_ = seed;
                                                          values.world_ = world;
                                                          values.allocator_ = &allocator_;
                                                      });
    if (!filled) {
        return Made::Failure(filled.Error());
    }

    return object;
}

Result<WeakObjectRef<PlumeCollectionValues>>
PlumeCollectionSubsystem::WorldValues(AssetId collection) noexcept {
    using Found = Result<WeakObjectRef<PlumeCollectionValues>>;
    for (const Held& held : worldValues_) {
        if (held.asset == collection) {
            return Found::Success(WeakObjectRef<PlumeCollectionValues>(held.values.Handle()));
        }
    }

    auto made = MakeValues(collection, AssetId{});
    if (!made) {
        return Found::Failure(made.Error());
    }

    const ObjectHandle handle = made.Value().Handle();
    Held held;
    held.asset = collection;
    held.values = Move(made.Value());
    if (auto pushed = worldValues_.TryPushBack(Move(held)); !pushed) {
        return Found::Failure(pushed.Error());
    }

    return Found::Success(WeakObjectRef<PlumeCollectionValues>(handle));
}

Result<WeakObjectRef<PlumeCollectionValues>>
PlumeCollectionSubsystem::InstanceValues(AssetId instance) noexcept {
    using Found = Result<WeakObjectRef<PlumeCollectionValues>>;
    for (const Held& held : instanceValues_) {
        if (held.asset == instance) {
            return Found::Success(WeakObjectRef<PlumeCollectionValues>(held.values.Handle()));
        }
    }

    auto collection = InstanceCollection(instance);
    if (!collection) {
        return Found::Failure(collection.Error());
    }

    auto made = MakeValues(collection.Value(), instance);
    if (!made) {
        return Found::Failure(made.Error());
    }

    const ObjectHandle handle = made.Value().Handle();
    Held held;
    held.asset = instance;
    held.values = Move(made.Value());
    if (auto pushed = instanceValues_.TryPushBack(Move(held)); !pushed) {
        return Found::Failure(pushed.Error());
    }

    return Found::Success(WeakObjectRef<PlumeCollectionValues>(handle));
}

Result<RootRef<PlumeCollectionValues>>
PlumeCollectionSubsystem::CreateValues(AssetId collection, AssetId seed) noexcept {
    // 지워진 만든 값을 목록에서 뺀다(약하게 센다).
    for (usize index = created_.Size(); index > 0; --index) {
        if (!StoreOf(created_[index - 1].Handle())) {
            (void)created_.TryRemoveAt(index - 1);
        }
    }

    auto made = MakeValues(collection, seed);
    if (!made) {
        return made;
    }

    if (auto pushed =
            created_.TryPushBack(WeakObjectRef<PlumeCollectionValues>(made.Value().Handle()));
        !pushed) {
        return Result<RootRef<PlumeCollectionValues>>::Failure(pushed.Error());
    }

    return made;
}

SharedPtr<PlumeCollectionStore> PlumeCollectionSubsystem::StoreOf(ObjectHandle values) noexcept {
    SharedPtr<PlumeCollectionStore> store;
    if (world_ == nullptr || values.IsNull()) {
        return store;
    }

    (void)world_->With<PlumeCollectionValues>(
        values, [&](PlumeCollectionValues& found) noexcept { store = found.store_; });
    return store;
}

void PlumeCollectionSubsystem::PublishAll() noexcept {
    for (const Held& held : worldValues_) {
        if (SharedPtr<PlumeCollectionStore> store = StoreOf(held.values.Handle())) {
            (void)store->Publish();
        }
    }

    for (const Held& held : instanceValues_) {
        if (SharedPtr<PlumeCollectionStore> store = StoreOf(held.values.Handle())) {
            (void)store->Publish();
        }
    }

    for (usize index = created_.Size(); index > 0; --index) {
        SharedPtr<PlumeCollectionStore> store = StoreOf(created_[index - 1].Handle());
        if (!store) {
            (void)created_.TryRemoveAt(index - 1);
            continue;
        }

        (void)store->Publish();
    }
}

Result<void>
PlumeCollectionSubsystem::ResolveStores(const PlumeSystemRuntimeData& data,
                                        Span<const ObjectHandle> overrides,
                                        Array<SharedPtr<PlumeCollectionStore>>& out) noexcept {
    out.Clear();
    const Array<PlumeCompiledCollectionData>& table = data.compiled.collections;
    if (auto reserved = out.TryReserve(table.Size()); !reserved) {
        return reserved;
    }

    for (usize index = 0; index < table.Size(); ++index) {
        const AssetId collection = table[index].asset;
        SharedPtr<PlumeCollectionStore> store;
        for (ObjectHandle handle : overrides) {
            if (world_ == nullptr || store) {
                break;
            }

            (void)world_->With<PlumeCollectionValues>(handle,
                                                      [&](PlumeCollectionValues& values) noexcept {
                                                          if (values.collection_ == collection) {
                                                              store = values.store_;
                                                          }
                                                      });
        }

        if (!store) {
            const AssetId instance = index < data.collectionOverrides.Size()
                                         ? data.collectionOverrides[index]
                                         : AssetId{};
            auto values = instance.IsNull() ? WorldValues(collection) : InstanceValues(instance);
            if (!values) {
                out.Clear();
                return Result<void>::Failure(values.Error());
            }

            store = StoreOf(values.Value().Handle());
        }

        if (!store) {
            out.Clear();
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        (void)out.TryPushBack(Move(store));
    }

    return Result<void>::Success();
}

} // namespace rocks
