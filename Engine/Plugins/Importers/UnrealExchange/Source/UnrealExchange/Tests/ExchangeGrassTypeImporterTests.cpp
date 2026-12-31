#include "ExchangeGrassTypeTestSupport.h"

#include <AssetDatabase/AssetImporter.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/Package.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Material/Material.generated.h>
#include <Material/Material.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <Mesh/StaticMesh/StaticMesh.h>
#include <Object/ObjectRegistryOptions.h>
#include <Terrain/Grass/TerrainGrassType.generated.h>
#include <Terrain/Grass/TerrainGrassType.h>
#include <Terrain/TerrainModule.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>
#include <UnrealExchange/UnrealExchangeFormat.h>
#include <UnrealExchange/UnrealExchangeImportOptions.h>
#include <UnrealExchange/UnrealGrassTypeImporter.h>
#include <stdio.h>

// 교환 지형 grass 종류 임포터를 메모리 문맥에서 바로 부르는 시험이다(Docs/Design/UnrealExchange
// 24.4절): 어디서 할당이 실패해도 OutOfMemory이고 진단이 없음, 타입이 다른 메시와 재질의 거부,
// Soft 참조의 값, 어긋난 variety의 번호.
using namespace rocks;
using namespace rocks::exchange_test;
namespace exchange_grass_type_importer_tests_file {

namespace {

constexpr AssetId OutputId{Guid{0x5558313362ull, 1}};
constexpr AssetId MeshId{Guid{0x5558313362ull, 2}};
constexpr AssetId MaterialId{Guid{0x5558313362ull, 3}};

// 출력 하나와 메시·재질 하나씩을 주는 임포트 문맥이다.
class MemoryContext final : public AssetImportContext {
public:
    MemoryContext(ObjectRegistry& registry, Span<const AssetImportSource> sources,
                  const UnrealExchangeImportOptions& options, ObjectHandle output,
                  ObjectHandle mesh, ObjectHandle material) noexcept
        : registry_(registry), access_(registry.OwnerAccess()), sources_(sources),
          options_(options), output_(output), mesh_(mesh), material_(material) {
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
        const bool known = key.IsEmpty() && type == TypeIdOf<TerrainGrassType>();
        return known ? Result<ObjectHandle>::Success(output_)
                     : Result<ObjectHandle>::Failure(ErrorCode::InvalidArgument);
    }

    Result<BulkDataRef> AddBulk(ObjectHandle, Array<uint8>&&) noexcept override {
        return Result<BulkDataRef>::Failure(ErrorCode::Unsupported);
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
        if (asset == MeshId) {
            return Result<ObjectHandle>::Success(mesh_);
        }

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
    ObjectHandle mesh_;
    ObjectHandle material_;
};

// 출력·메시·재질 패키지를 가진 Registry다. 객체와 임포터의 할당은 모두 objects를 지난다(할당 실패
// 시험이 끼어드는 자리).
struct ImporterScene {
    ImporterScene(Allocator& allocator, Allocator& objects,
                  Span<const JsonEdit> edits = {}) noexcept
        : types(allocator), registration(types, allocator), names(allocator), options(allocator),
          document(allocator) {
        ready = RegisterTerrainTypes(registration).IsOk() && names.Initialize().IsOk();
        RegistryOptions policy;
        policy.names = &names;
        policy.policy.packageNativeType = NativeTypeKey<Package>();
        auto made = UniquePtr<ObjectRegistry>::TryMake(allocator, objects, types,
                                                       ContextId{0x5558313362ull, 1}, policy);
        if (!ready || !made) {
            ready = false;
            return;
        }

        registry = Move(made.Value());
        ready = MakeAsset<TerrainGrassType>(OutputId, package, output) &&
                MakeAsset<StaticMesh>(MeshId, meshPackage, mesh) &&
                MakeAsset<Material>(MaterialId, materialPackage, material) &&
                options.objectPath.TryAssign("/Game/P/GT.GT") &&
                AddReference(allocator, GrassTypeDumpMesh, MeshId) &&
                AddReference(allocator, GrassTypeDumpMaterial, MaterialId) &&
                MakeGrassTypeDocument(allocator, edits, document);
        source.role = UnrealExchangeAssetRole;
        source.bytes = Span<const uint8>(reinterpret_cast<const uint8*>(document.View().Data()),
                                         document.View().ByteCount());
    }

    ~ImporterScene() noexcept {
        package.Reset();
        meshPackage.Reset();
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

    bool AddReference(Allocator& allocator, StringView objectPath, AssetId id) noexcept {
        String key(allocator);
        return key.TryAssign(objectPath) && options.references.Insert(Move(key), id);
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
    RootRef<Package> meshPackage;
    RootRef<Package> materialPackage;
    ObjectHandle output;
    ObjectHandle mesh;
    ObjectHandle material;
    bool ready = false;
};

} // namespace

// 할당이 몇 번째에 실패해도 OutOfMemory가 그대로 오고, 덤프가 틀렸다는 진단은 없다. 실패가 없는
// 마지막 시도는 성공하고, 참조는 AssetId와 빈 객체 경로다.
TEST(UnrealExchangeGrassType_ImporterAllocationFailure) {
    SystemAllocator allocator;
    {
        test::NFailAllocator failing(allocator);
        ImporterScene scene(allocator, failing);
        REQUIRE(scene.ready);
        UnrealGrassTypeImporter importer;
        constexpr uint64 MaxAttempts = 16384;
        uint64 failed = 0;
        bool completed = false;
        for (uint64 attempt = 1; attempt <= MaxAttempts && !completed; ++attempt) {
            MemoryContext context(*scene.registry, scene.Sources(), scene.options, scene.output,
                                  scene.mesh, scene.material);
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

        CHECK(completed && failed > 20);
        auto borrowed =
            scene.registry->Resolve<TerrainGrassType>(scene.registry->OwnerAccess(), scene.output);
        REQUIRE(borrowed);
        auto value = borrowed.Value().Get();
        REQUIRE(value);
        const TerrainGrassType& type = *value.Value();
        REQUIRE(type.varieties.Size() == 2);
        const TerrainGrassVariety& first = type.varieties[0];
        CHECK(first.grassMesh.asset == MeshId && first.grassMesh.objectPath.View().IsEmpty());
        REQUIRE(first.overrideMaterials.Size() == 2);
        CHECK(first.overrideMaterials[0].IsNull() &&
              first.overrideMaterials[1].asset == MaterialId);
        CHECK(type.varieties[1].grassMesh.IsNull() && !type.enableDensityScaling);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 메시 자리의 재질, 재질 자리의 메시는 저장하지 않고 거부한다(Soft여도 대상을 열어 본다).
TEST(UnrealExchangeGrassType_TargetTypeMismatch) {
    SystemAllocator allocator;
    {
        ImporterScene scene(allocator, allocator);
        REQUIRE(scene.ready);
        UnrealGrassTypeImporter importer;
        MemoryContext wrongMesh(*scene.registry, scene.Sources(), scene.options, scene.output,
                                scene.material, scene.material);
        auto imported = importer.Import(wrongMesh);
        CHECK(!imported && imported.Error() == ErrorCode::CorruptData);
        CHECK(wrongMesh.failures == 1 && wrongMesh.failCode == AssetDiagnosticCode::InvalidSource);

        MemoryContext wrongMaterial(*scene.registry, scene.Sources(), scene.options, scene.output,
                                    scene.mesh, scene.mesh);
        auto second = importer.Import(wrongMaterial);
        CHECK(!second && second.Error() == ErrorCode::CorruptData);
        CHECK(wrongMaterial.failures == 1 &&
              wrongMaterial.failCode == AssetDiagnosticCode::InvalidSource);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 범위 밖 값의 진단은 그 variety의 번호를 든다.
TEST(UnrealExchangeGrassType_InvalidVarietyNumber) {
    SystemAllocator allocator;
    {
        const JsonEdit edits[] = {{"settings.GrassVarieties.1.PlacementJitter", "1.5"}};
        ImporterScene scene(allocator, allocator, edits);
        REQUIRE(scene.ready);
        UnrealGrassTypeImporter importer;
        MemoryContext context(*scene.registry, scene.Sources(), scene.options, scene.output,
                              scene.mesh, scene.material);
        auto imported = importer.Import(context);
        CHECK(!imported && imported.Error() == ErrorCode::CorruptData);
        CHECK(context.failures == 1 && context.failCode == AssetDiagnosticCode::InvalidSource &&
              context.failDetail == 1);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

} // namespace exchange_grass_type_importer_tests_file
