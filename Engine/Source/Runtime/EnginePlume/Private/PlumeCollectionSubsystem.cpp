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
#include <Object/ObjectAccessContext.h>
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

// 두 저장소의 객체 표가 같은지다(모양이 같은 두 레이아웃 — 포트 실행 객체를 그대로 쓸 수 있는지).
bool SameObjects(const PlumeCollectionStore& a, const PlumeCollectionStore& b) noexcept {
    const usize count = a.Layout().DefaultObjects().Size();
    if (count != b.Layout().DefaultObjects().Size()) {
        return false;
    }

    for (usize slot = 0; slot < count; ++slot) {
        if (a.ObjectAt(static_cast<int32>(slot)) != b.ObjectAt(static_cast<int32>(slot))) {
            return false;
        }
    }

    return true;
}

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
      created_(allocator), layouts_(allocator), assets_(allocator), retired_(allocator) {
}

PlumeCollectionSubsystem::~PlumeCollectionSubsystem() {
    // Initialize가 실패했거나 Deinitialize 없이 파괴되어도 통지 창을 닫는다.
    if (inbox_) {
        inbox_->owner = nullptr;
    }
}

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
    auto inbox = SharedPtr<Inbox>::TryMake(allocator_);
    if (!inbox) {
        return Result<void>::Failure(inbox.Error());
    }

    inbox_ = Move(inbox.Value());
    inbox_->owner = this;
    world_ = &world;
    return Result<void>::Success();
}

void PlumeCollectionSubsystem::Deinitialize(World&) noexcept {
    // 늦게 온 새 판 callback은 lease를 놓기만 한다.
    if (inbox_) {
        inbox_->owner = nullptr;
        inbox_ = SharedPtr<Inbox>();
    }

    worldValues_.Clear();
    instanceValues_.Clear();
    created_.Clear();
    layouts_.Clear();
    retired_.Clear();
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
    // 자산은 에셋 매니저 Registry에 있다. World tick·효과 더하기 안에서는 World 문맥이 열려 있어
    // 다른 Registry의 Borrow를 Get이 WrongContext로 거부하므로 자산 문맥을 연다(ObjectRefs.h
    // Borrow::Get — StaticMeshPortResolve와 같다). 이 범위에서는 World 객체를 건드리지 않는다.
    const ObjectAccessScope scope(access);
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

Result<SharedPtr<PlumeCollectionStore>>
PlumeCollectionSubsystem::BuildStore(AssetId collection, AssetId seed,
                                     const SharedPtr<PlumeCollectionStore>& reuse) noexcept {
    // 실패하면 이번에 새로 쥔 자산 lease를 놓는다(잘못된 자산을 World 끝까지 상주시키지 않는다).
    const usize heldBefore = assets_.Size();
    auto built = BuildStoreBody(collection, seed, reuse);
    if (!built) {
        while (assets_.Size() > heldBefore) {
            (void)assets_.TryRemoveAt(assets_.Size() - 1);
        }
    }

    return built;
}

Result<SharedPtr<PlumeCollectionStore>>
PlumeCollectionSubsystem::BuildStoreBody(AssetId collection, AssetId seed,
                                         const SharedPtr<PlumeCollectionStore>& reuse) noexcept {
    using Made = Result<SharedPtr<PlumeCollectionStore>>;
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
    // 자산 문맥을 연다(InstanceCollection과 같은 까닭). 만든 저장소는 Registry 객체가 아니다.
    const ObjectAccessScope scope(access);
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

        // 자산 새 판의 제자리 갱신(12.12.8절): 모양과 객체가 같으면 옛 저장소를 새 기본값으로
        // 되돌려 고친다. 묶인 인스턴스가 그 저장소와 포트 실행 객체를 그대로 읽는다.
        if (reuse && reuse->Layout().SameShape(store->Layout()) && SameObjects(*reuse, *store)) {
            if (auto reset = reuse->ResetToLayout(store->LayoutRef()); !reset) {
                return Made::Failure(reset.Error());
            }

            if (instance.value != nullptr) {
                if (auto applied =
                        reuse->ApplyOverrides(instance.value->overrides.View(),
                                              instance.value->overrideObjects.View(), *names);
                    !applied) {
                    return Made::Failure(applied.Error());
                }
            }

            return Made::Success(reuse);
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

    return Made::Success(Move(store));
}

Result<RootRef<PlumeCollectionValues>> PlumeCollectionSubsystem::MakeValues(AssetId collection,
                                                                            AssetId seed) noexcept {
    using Made = Result<RootRef<PlumeCollectionValues>>;
    auto built = BuildStore(collection, seed, SharedPtr<PlumeCollectionStore>());
    if (!built) {
        return Made::Failure(built.Error());
    }

    SharedPtr<PlumeCollectionStore> store = Move(built.Value());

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

void PlumeCollectionSubsystem::RequestChangedAssets(AssetManager& manager) noexcept {
    // 한 번도 바꾸지 않은 관리자(게임)면 프레임마다 훑지 않는다.
    const uint64 completed = manager.CompletedRefreshes();
    if (completed == 0 || (completed == seenRefreshes_ && !recheck_) || !inbox_) {
        return;
    }

    seenRefreshes_ = completed;
    recheck_ = false;
    for (HeldAsset& held : assets_) {
        // 받은 새 판은 바꾼 다음에 본다(ApplyAssetChanges가 recheck_를 세운다). 기다리는 요청이
        // 있어도 그 뒤 또 바뀌었으면 새 요청으로 덮는다(옛 callback은 serial이 달라 버린다).
        if (held.nextLease.IsValid() ||
            !held.watch.NeedsRequest(manager, held.asset, held.failed)) {
            continue;
        }

        held.watch.Note(manager, held.asset);
        held.failed = false;
        AssetRequest request;
        request.id = held.asset;
        auto ticket = manager.RequestAsset(request);
        if (!ticket) {
            Log::Warning(LogEnginePlume,
                         "Plume parameter collection asset {Asset} changed but its new version "
                         "could not be requested ({Error}); the values keep the old version",
                         held.asset, ErrorCodeName(ticket.Error()));
            held.failed = true;
            continue;
        }

        const uint64 serial = nextSerial_++;
        const AssetId asset = held.asset;
        auto callback = AssetReadyCallback::TryCreate(
            allocator_, [inbox = inbox_, asset, serial](Result<AssetLease> lease,
                                                        const AssetDiagnostic&) noexcept {
                // subsystem이 사라진 뒤(World 종료)면 받은 lease를 놓기만 한다.
                if (inbox->owner != nullptr) {
                    inbox->owner->OnAssetReady(asset, serial, Move(lease));
                }
            });
        if (!callback) {
            held.failed = true;
            continue;
        }

        if (auto registered =
                manager.OnReady(ticket.Value(), TaskLane::Game, Move(callback.Value()));
            !registered) {
            Log::Warning(LogEnginePlume,
                         "Plume parameter collection asset {Asset} changed but its new version "
                         "could not be watched ({Error}); the values keep the old version",
                         asset, ErrorCodeName(registered.Error()));
            held.failed = true;
            continue;
        }

        held.nextSerial = serial;
        held.nextTicket = Move(ticket.Value());
    }
}

void PlumeCollectionSubsystem::OnAssetReady(AssetId asset, uint64 serial,
                                            Result<AssetLease> lease) noexcept {
    for (HeldAsset& held : assets_) {
        if (held.asset != asset || held.nextSerial != serial) {
            continue;
        }

        held.nextSerial = 0;
        held.nextTicket = LoadTicket();
        // 로드하는 동안 또 바뀌었을 수 있어 다음 프레임에 다시 본다.
        recheck_ = true;
        if (!lease) {
            Log::Warning(LogEnginePlume,
                         "Plume parameter collection asset {Asset}: its new version could not be "
                         "loaded ({Error}); the values keep the old version",
                         asset, ErrorCodeName(lease.Error()));
            held.failed = true;
            return;
        }

        held.nextLease = Move(lease.Value());
        assetsReady_ = true;
        return;
    }
}

void PlumeCollectionSubsystem::ApplyAssetChanges() noexcept {
    if (!assetsReady_) {
        return;
    }

    // 컬렉션과 그것을 가리키는 인스턴스는 함께 지난 판이 되지만 다른 Pump에 올 수 있다. 하나라도
    // 기다리는 중이면 모두 올 때까지 미룬다(옛 인스턴스가 새 컬렉션을 가리키지 않아 생기는 거짓
    // 오류).
    for (const HeldAsset& held : assets_) {
        if (held.nextSerial != 0) {
            return;
        }
    }

    assetsReady_ = false;
    recheck_ = true;
    Retired retired(allocator_);
    Array<AssetId> changed(allocator_);
    for (HeldAsset& held : assets_) {
        if (!held.nextLease.IsValid()) {
            continue;
        }

        if (!changed.TryPushBack(held.asset)) {
            // 바꾸지 않고 옛 판을 둔다(다음 프레임에 다시 해 본다).
            assetsReady_ = true;
            continue;
        }

        if (!retired.leases.TryPushBack(Move(held.lease))) {
            Log::Warning(LogEnginePlume,
                         "Plume parameter collection asset {Asset}: out of memory while keeping "
                         "its old version; effects still bound to it may read released objects",
                         held.asset);
        }

        held.lease = Move(held.nextLease);
        held.nextLease = AssetLease();
    }

    // 지난 판 객체의 레이아웃은 버린다(새 판은 객체가 달라 새로 만든다).
    for (usize index = layouts_.Size(); index > 0; --index) {
        for (const AssetId asset : changed) {
            if (layouts_[index - 1].asset == asset) {
                (void)layouts_.TryRemoveAt(index - 1);
                break;
            }
        }
    }

    // 그 자산에서 만든 값이다. 기본 인스턴스·인스턴스 자산은 컬렉션을 Hard로 가리키고 컬렉션이
    // 기본 인스턴스를 가리키므로, 어느 하나가 바뀌면 관리자가 서로를 함께 지난 판으로 만든다.
    Array<ObjectHandle> affected(allocator_);
    auto collect = [&](ObjectHandle handle) noexcept {
        bool hit = false;
        (void)world_->With<PlumeCollectionValues>(
            handle, [&](PlumeCollectionValues& values) noexcept {
                for (const AssetId asset : changed) {
                    if (values.Collection() == asset || values.Seed() == asset) {
                        hit = true;
                    }
                }
            });
        if (hit) {
            (void)affected.TryPushBack(handle);
        }
    };
    for (const Held& held : worldValues_) {
        collect(held.values.Handle());
    }

    for (const Held& held : instanceValues_) {
        collect(held.values.Handle());
    }

    for (const WeakObjectRef<PlumeCollectionValues>& values : created_) {
        collect(values.Handle());
    }

    for (const ObjectHandle handle : affected) {
        if (SharedPtr<PlumeCollectionStore> old = RefreshValues(handle)) {
            (void)retired.stores.TryPushBack(Move(old));
        }
    }

    // 모양이 바뀌어 옛 저장소를 읽는 인스턴스가 있으면, 옛 판 lease를 그 저장소들이 모두 놓일
    // 때까지 쥔다(12.12.8절 — 옛 저장소의 포트 실행 객체가 옛 판 객체를 가리킬 수 있다).
    if (!retired.stores.IsEmpty() && !retired.leases.IsEmpty()) {
        (void)retired_.TryPushBack(Move(retired));
    }
}

void PlumeCollectionSubsystem::ReleaseRetired() noexcept {
    for (usize index = retired_.Size(); index > 0; --index) {
        bool inUse = false;
        for (const SharedPtr<PlumeCollectionStore>& store : retired_[index - 1].stores) {
            // 게임 스레드 전용 저장소라 이 순간 값으로 정한다(우리만 쥐면 1).
            inUse = inUse || store.UseCount() > 1;
        }

        if (!inUse) {
            (void)retired_.TryRemoveAt(index - 1);
        }
    }
}

SharedPtr<PlumeCollectionStore>
PlumeCollectionSubsystem::RefreshValues(ObjectHandle handle) noexcept {
    AssetId collection;
    AssetId seed;
    SharedPtr<PlumeCollectionStore> store;
    auto read =
        world_->With<PlumeCollectionValues>(handle, [&](PlumeCollectionValues& values) noexcept {
            collection = values.Collection();
            seed = values.Seed();
            store = values.Store();
        });
    if (!read) {
        return SharedPtr<PlumeCollectionStore>();
    }

    auto built = BuildStore(collection, seed, store);
    if (!built) {
        Log::Error(LogEnginePlume,
                   "Plume parameter collection {Collection}: its values could not be rebuilt from "
                   "the new asset version ({Error}); they keep the old values",
                   collection, ErrorCodeName(built.Error()));
        return SharedPtr<PlumeCollectionStore>();
    }

    if (built.Value() == store) {
        return SharedPtr<PlumeCollectionStore>();
    }

    // 모양이 바뀌었다. 묶인 인스턴스는 옛 저장소를 그대로 읽는다(반영 목록에서 빠져 값이 멈춘다).
    (void)world_->With<PlumeCollectionValues>(handle, [&](PlumeCollectionValues& values) noexcept {
        values.store_ = Move(built.Value());
    });
    return store;
}

void PlumeCollectionSubsystem::PublishAll() noexcept {
    // 받은 새 판을 먼저 바꾸고(그 뒤 또 바뀐 것을 같은 프레임에 요청한다) 놓일 옛 판을 놓는다.
    ApplyAssetChanges();
    ReleaseRetired();
    if (AssetManager* manager = Manager()) {
        RequestChangedAssets(*manager);
    }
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
