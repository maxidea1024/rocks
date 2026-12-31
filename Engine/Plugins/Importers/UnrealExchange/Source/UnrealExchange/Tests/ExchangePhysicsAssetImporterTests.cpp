#include "ExchangePhysicsAssetTestSupport.h"

#include <AssetDatabase/AssetImporter.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <AssetRuntime/BulkStore.h>
#include <AssetRuntime/MemoryBulkSource.h>
#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/Package.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Object/ObjectRegistryOptions.h>
#include <PhysicsAssets/PhysicalMaterial.generated.h>
#include <PhysicsAssets/PhysicalMaterial.h>
#include <PhysicsAssets/PhysicsAsset/PhysicsAsset.generated.h>
#include <PhysicsAssets/PhysicsAsset/PhysicsAsset.h>
#include <PhysicsAssets/PhysicsAssetsTypes.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>
#include <UnrealExchange/UnrealExchangeFormat.h>
#include <UnrealExchange/UnrealExchangeImportOptions.h>
#include <UnrealExchange/UnrealPhysicsAssetImporter.h>
#include <stdio.h>

// 교환 물리 에셋 임포터를 메모리 문맥에서 바로 부르는 시험이다(Docs/Design/UnrealExchange
// 22.4절): 읽기·bulk·쓰기·검증 어디서 할당이 실패해도 OutOfMemory이고 진단이 없음, 타입이 다른
// 물리 재질의 거부.
using namespace rocks;
using namespace rocks::exchange_test;
namespace exchange_physics_asset_importer_tests_file {

namespace {

constexpr AssetId OutputId{Guid{0x5558313249ull, 1}};
constexpr AssetId MaterialId{Guid{0x5558313249ull, 2}};

// 메모리에만 있는 패키지 bulk다(에디터 패키지의 저장하지 않은 bulk와 같은 자리).
class MemoryStore final : public PackageBulkStore {
public:
    explicit MemoryStore(Allocator& allocator) noexcept : source(allocator) {
    }

    Result<Span<const uint8>> Read(const BulkDataRef& ref, AssetDiagnostic*) noexcept override {
        return source.ReadBulk(ref);
    }

    MemoryBulkSource source;
};

// 출력 하나와 물리 재질 하나를 주는 임포트 문맥이다.
class MemoryContext final : public AssetImportContext {
public:
    MemoryContext(ObjectRegistry& registry, Span<const AssetImportSource> sources,
                  const UnrealExchangeImportOptions& options, ObjectHandle output,
                  MemoryStore& store, ObjectHandle material) noexcept
        : registry_(registry), access_(registry.OwnerAccess()), sources_(sources),
          options_(options), output_(output), store_(store), material_(material) {
    }

    Span<const AssetImportSource> Sources() const noexcept override {
        return sources_;
    }

    const void* Options() const noexcept override {
        return &options_;
    }

    bool IsReimport() const noexcept override {
        return true;
    }

    ObjectRegistry& Registry() noexcept override {
        return registry_;
    }

    const ObjectAccessContext& Access() const noexcept override {
        return access_;
    }

    Result<ObjectHandle> Output(StringView key, TypeId type) noexcept override {
        const bool known = key.IsEmpty() && type == TypeIdOf<PhysicsAsset>();
        return known ? Result<ObjectHandle>::Success(output_)
                     : Result<ObjectHandle>::Failure(ErrorCode::InvalidArgument);
    }

    Result<BulkDataRef> AddBulk(ObjectHandle output, Array<uint8>&& raw) noexcept override {
        return output == output_ ? store_.source.Add(Move(raw))
                                 : Result<BulkDataRef>::Failure(ErrorCode::InvalidArgument);
    }

    Result<void> Warn(AssetDiagnosticCode, uint64) noexcept override {
        ++warnings;
        return Result<void>::Success();
    }

    Result<void> Fail(AssetDiagnosticCode code, ErrorCode error, uint64 detail) noexcept override {
        ++failures;
        failCode = code;
        failDetail = detail;
        return Result<void>::Failure(error);
    }

    Result<void> AddTag(StringView, StringView) noexcept override {
        return Result<void>::Success();
    }

    Span<const ImportTag> PreviousTags() const noexcept override {
        return {};
    }

    Result<ObjectHandle> OpenAsset(AssetId asset) noexcept override {
        return asset == MaterialId ? Result<ObjectHandle>::Success(material_)
                                   : Result<ObjectHandle>::Failure(ErrorCode::NotFound);
    }

    Result<ObjectHandle> EditAsset(AssetId) noexcept override {
        return Result<ObjectHandle>::Failure(ErrorCode::NotFound);
    }

    usize GroupSize() const noexcept override {
        return 1;
    }

    usize GroupIndex() const noexcept override {
        return 0;
    }

    AssetId MemberAsset(usize) const noexcept override {
        return AssetId{};
    }

    uint32 warnings = 0;
    uint32 failures = 0;
    AssetDiagnosticCode failCode = AssetDiagnosticCode::None;
    uint64 failDetail = 0;

private:
    ObjectRegistry& registry_;
    ObjectAccessContext access_;
    Span<const AssetImportSource> sources_;
    const UnrealExchangeImportOptions& options_;
    ObjectHandle output_;
    MemoryStore& store_;
    ObjectHandle material_;
};

// 출력 패키지(메모리 bulk)와 물리 재질 패키지를 가진 Registry다. 객체와 임포터의 할당은 모두
// objects를 지난다(할당 실패 시험이 끼어드는 자리).
struct ImporterScene {
    ImporterScene(Allocator& allocator, Allocator& objects) noexcept
        : types(allocator), registration(types, allocator), names(allocator), options(allocator),
          document(allocator) {
        ready = RegisterMeshTypes(registration).IsOk() &&
                RegisterPhysicsAssetsTypes(registration).IsOk() && names.Initialize().IsOk();
        RegistryOptions policy;
        policy.names = &names;
        policy.policy.packageNativeType = NativeTypeKey<Package>();
        auto made = UniquePtr<ObjectRegistry>::TryMake(allocator, objects, types,
                                                       ContextId{0x5558313249ull, 1}, policy);
        if (!ready || !made) {
            ready = false;
            return;
        }

        registry = Move(made.Value());
        String key(allocator);
        ready = MakeAsset<PhysicsAsset>(OutputId, package, output) &&
                MakeAsset<PhysicalMaterial>(MaterialId, materialPackage, material) &&
                AttachStore(objects) && options.objectPath.TryAssign("/Game/P/PA.PA") &&
                key.TryAssign(PhysicsAssetDumpMaterial) &&
                options.references.Insert(Move(key), MaterialId) &&
                MakePhysicsAssetDocument(allocator, {}, document);
        source.role = UnrealExchangeAssetRole;
        source.bytes = Span<const uint8>(reinterpret_cast<const uint8*>(document.View().Data()),
                                         document.View().ByteCount());
    }

    ~ImporterScene() noexcept {
        package.Reset();
        materialPackage.Reset();
        registry.Reset();
        CHECK(registration.Unregister());
    }

    template <class T>
    bool MakeAsset(AssetId id, RootRef<Package>& root, ObjectHandle& handle) noexcept {
        auto made = NewPackage(*registry, registry->OwnerAccess(), id, PackageKind::Editor);
        if (!made) {
            return false;
        }

        root = Move(made.Value());
        auto created =
            registry->NewObject<T>(registry->OwnerAccess(), TypeIdOf<T>(), root.Handle(), "");
        if (!created) {
            return false;
        }

        handle = created.Value().Handle();
        return true;
    }

    bool AttachStore(Allocator& objects) noexcept {
        auto made = UniquePtr<MemoryStore>::TryMake(objects, objects);
        if (!made) {
            return false;
        }

        store = made.Value().Get();
        UniquePtr<PackageBulkStore> attached(Move(made.Value()));
        auto borrowed =
            registry->ResolveForWrite<Package>(registry->OwnerAccess(), package.Handle());
        if (!borrowed) {
            return false;
        }

        auto value = borrowed.Value().Get();
        return value && AttachBulkStore(*value.Value(), attached);
    }

    Span<const AssetImportSource> Sources() const noexcept {
        return Span<const AssetImportSource>(&source, 1);
    }

    TypeRegistry types;
    ModuleRegistration registration;
    NamePool names;
    UnrealExchangeImportOptions options;
    StringBuilder<> document;
    AssetImportSource source;
    UniquePtr<ObjectRegistry> registry;
    RootRef<Package> package;
    RootRef<Package> materialPackage;
    MemoryStore* store = nullptr;
    ObjectHandle output;
    ObjectHandle material;
    bool ready = false;
};

} // namespace

// 할당이 몇 번째에 실패해도 OutOfMemory가 그대로 오고, 덤프가 틀렸다는 진단은 없다. 실패가 없는
// 마지막 시도는 성공한다.
TEST(UnrealExchangePhysicsAsset_ImporterAllocationFailure) {
    SystemAllocator allocator;
    {
        test::NFailAllocator failing(allocator);
        ImporterScene scene(allocator, failing);
        REQUIRE(scene.ready);
        UnrealPhysicsAssetImporter importer;
        constexpr uint64 MaxAttempts = 16384;
        uint64 failed = 0;
        bool completed = false;
        for (uint64 attempt = 1; attempt <= MaxAttempts && !completed; ++attempt) {
            MemoryContext context(*scene.registry, scene.Sources(), scene.options, scene.output,
                                  *scene.store, scene.material);
            failing.FailOnAttempt(attempt);
            auto imported = importer.Import(context);
            completed = failing.Attempts() < attempt;
            failing.DisableFailure();
            const bool expected =
                context.failures == 0 &&
                (imported || (!completed && imported.Error() == ErrorCode::OutOfMemory));
            if (!expected) {
                printf("    attempt %llu: error %u, %u diagnostics (%s)\n",
                       static_cast<unsigned long long>(attempt),
                       static_cast<unsigned>(imported ? ErrorCode::None : imported.Error()),
                       context.failures, AssetDiagnosticName(context.failCode));
            }

            CHECK(expected);
            failed += imported ? 0 : 1;
        }

        CHECK(completed && failed > 50);
        auto borrowed =
            scene.registry->Resolve<PhysicsAsset>(scene.registry->OwnerAccess(), scene.output);
        REQUIRE(borrowed);
        auto value = borrowed.Value().Get();
        REQUIRE(value);
        const PhysicsAsset& asset = *value.Value();
        REQUIRE(asset.bodies.Size() == 2 && asset.constraints.Size() == 1);
        CHECK(asset.bodies[0].geometry.convexes.Size() == 1 &&
              asset.bodies[0].physicalMaterial.Handle() == scene.material);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 물리 재질 자리에 다른 타입의 에셋이 오면 TypeMismatch이고 detail은 body 번호다.
TEST(UnrealExchangePhysicsAsset_MaterialTypeMismatch) {
    SystemAllocator allocator;
    {
        ImporterScene scene(allocator, allocator);
        REQUIRE(scene.ready);
        UnrealPhysicsAssetImporter importer;
        MemoryContext context(*scene.registry, scene.Sources(), scene.options, scene.output,
                              *scene.store, scene.output);
        auto imported = importer.Import(context);
        CHECK(!imported && imported.Error() == ErrorCode::TypeMismatch);
        CHECK(context.failures == 1 && context.failCode == AssetDiagnosticCode::TypeMismatch &&
              context.failDetail == 0);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

} // namespace exchange_physics_asset_importer_tests_file
