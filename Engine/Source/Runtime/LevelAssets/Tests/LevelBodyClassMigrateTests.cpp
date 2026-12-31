#include <AssetRuntime/AssetDiagnosticCode.h>
#include <ReflectionTestFixtures/ClassMigrateFixture.generated.h>
#include <Core/Memory/SystemAllocator.h>
#include <LevelAssets/LevelBody.h>
#include <Object/ConstructionContext.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeRegistry.h>
#include <ObjectSerialization/ObjectGraph.h>
#include <TestSupport/Test.h>

// World 본문의 클래스 마이그레이션 시험이다(Docs/Design/Prefab/27-Pf7g0ClassMigrate.ko.md G6,
// Docs/Design/LevelPackage/02-PackageFormat.ko.md 2.5절). MigrateNode를 v1 스키마로 등록한
// Registry에서 저장·표를 만든 본문을 v2 등록으로 연다. Editor는 등록 migrate로 올리고, Cooked와
// migrate 없는 등록은 표 판정에서 UnsupportedVersion이다.
using namespace rocks;
using reflection_fixture::MigrateNode;
namespace level_body_class_migrate_tests_file {

namespace {

// 저장 때 MigrateNode의 스키마 버전이다(현재 등록은 2).
constexpr uint32 SavedSchemaVersion = 1;
// 저장한 노드의 count 값이다.
constexpr uint32 SavedCount = 41;
// 저장·읽기 ObjectRegistry의 Guid 발급 seed다.
constexpr Guid SourceRegistrySeed{0x4c43, 1};
constexpr Guid TargetRegistrySeed{0x4c43, 2};

// 옛 스키마 Registry에서 MigrateNode 하나를 저장하고 표를 만든다.
struct LegacyBody {
    explicit LegacyBody(Allocator& allocator) noexcept
        : allocator(allocator), types(allocator), source(allocator, types, SourceRegistrySeed),
          bytes(allocator), description(allocator) {
    }

    ~LegacyBody() noexcept {
        CHECK(source.Shutdown(source.OwnerAccess()));
        CHECK(types.Shutdown());
    }

    bool Build() noexcept {
        schema = GeneratedType<MigrateNode>::Schema();
        schema.version = SavedSchemaVersion;
        if (!types.Register(schema, GeneratedType<MigrateNode>::Ops())) {
            return false;
        }

        const auto access = source.OwnerAccess();
        ConstructionContext transaction(source, access);
        auto node = transaction.Create<MigrateNode>(TypeIdOf<MigrateNode>());
        if (!node) {
            return false;
        }

        auto committed = transaction.Commit();
        if (!committed) {
            return false;
        }

        {
            auto value = source.ResolveForWrite<MigrateNode>(access, committed.Value().Handle());
            if (!value) {
                return false;
            }

            value.Value().Get().Value()->count = SavedCount;
        }

        ObjectGraphSaveOptions options;
        options.baseline = GraphBaseline::Editor;
        options.writeNodeTable = true;
        options.externals = GraphExternalPolicy::Include;
        options.limits = MakeLevelGraphLimits();
        auto saved =
            SaveObjectGraph(allocator, source, access, committed.Value().Handle(), options);
        if (!saved) {
            return false;
        }

        bytes = Move(saved.Value());
        return static_cast<bool>(DescribeLevelBody(allocator, source, types, access, bytes.View(),
                                                   ClassDefaultsConfiguration::Editor,
                                                   description));
    }

    Allocator& allocator;
    TypeRegistry types;
    ObjectRegistry source;
    TypeSchema schema{};
    Array<uint8> bytes;
    WorldBodyDescription description;
};

// 현재 등록으로 본문을 연다(migrate 칸을 비울 수 있다).
struct CurrentScene {
    CurrentScene(Allocator& allocator, bool withMigrate) noexcept
        : allocator(allocator), types(allocator), target(allocator, types, TargetRegistrySeed),
          withMigrate(withMigrate) {
    }

    ~CurrentScene() noexcept {
        CHECK(target.Shutdown(target.OwnerAccess()));
        CHECK(types.Shutdown());
    }

    bool Start() noexcept {
        RuntimeTypeOps ops = GeneratedType<MigrateNode>::Ops();
        if (!withMigrate) {
            ops.migrate = nullptr;
        }

        return static_cast<bool>(types.Register(GeneratedType<MigrateNode>::Schema(), Move(ops)));
    }

    // 세 단계를 끝까지 한다. 성공하면 루트의 count다(실패면 오류).
    Result<uint32> Load(const LegacyBody& body, ClassDefaultsConfiguration configuration,
                        AssetDiagnosticCode& diagnostic) noexcept {
        WorldBodyLoadOptions options;
        options.configuration = configuration;
        options.diagnostic = &diagnostic;
        diagnostic = AssetDiagnosticCode::None;
        auto stage = BeginLevelBody(
            allocator, target, types, target.OwnerAccess(), body.bytes.View(),
            WorldBodyTables{body.description.types.View(), body.description.subobjects.View()},
            options);
        if (!stage) {
            return Result<uint32>::Failure(stage.Error());
        }

        if (auto valid = ValidateWorldBody(*stage.Value()); !valid) {
            return Result<uint32>::Failure(valid.Error());
        }

        ConstructionContext transaction(target, target.OwnerAccess());
        auto root = CommitLevelBody(*stage.Value(), transaction, {});
        if (!root) {
            return Result<uint32>::Failure(root.Error());
        }

        auto view = target.Resolve<MigrateNode>(target.OwnerAccess(), root.Value().Handle());
        if (!view) {
            return Result<uint32>::Failure(view.Error());
        }

        return Result<uint32>::Success(view.Value().Get().Value()->count);
    }

    Allocator& allocator;
    TypeRegistry types;
    ObjectRegistry target;
    bool withMigrate = true;
};

} // namespace

// Editor는 낮은 버전 행을 등록 migrate로 연다. Cooked와 migrate 없는 등록은 표 판정이 거부하고
// migrate를 부르지 않는다.
TEST(LevelBody_ClassMigrationOpensOlderBody) {
    SystemAllocator allocator;
    {
        LegacyBody body(allocator);
        REQUIRE(body.Build());
        REQUIRE(body.description.types.Size() == 1);
        CHECK(body.description.types[0].type == TypeIdOf<MigrateNode>());
        CHECK(body.description.types[0].schemaVersion == SavedSchemaVersion);

        AssetDiagnosticCode diagnostic = AssetDiagnosticCode::None;
        {
            CurrentScene scene(allocator, true);
            REQUIRE(scene.Start());
            MigrateNode::migrations = 0;
            auto count = scene.Load(body, ClassDefaultsConfiguration::Editor, diagnostic);
            REQUIRE(count);
            CHECK(count.Value() == SavedCount);
            CHECK(MigrateNode::migrations == 1);
            CHECK(MigrateNode::lastType == TypeIdOf<MigrateNode>());

            auto cooked = scene.Load(body, ClassDefaultsConfiguration::Cooked, diagnostic);
            CHECK(!cooked && cooked.Error() == ErrorCode::Unsupported &&
                  diagnostic == AssetDiagnosticCode::UnsupportedVersion);
            CHECK(MigrateNode::migrations == 1);
        }

        {
            CurrentScene scene(allocator, false);
            REQUIRE(scene.Start());
            auto count = scene.Load(body, ClassDefaultsConfiguration::Editor, diagnostic);
            CHECK(!count && count.Error() == ErrorCode::Unsupported &&
                  diagnostic == AssetDiagnosticCode::UnsupportedVersion);
            CHECK(MigrateNode::migrations == 1);
        }
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

} // namespace level_body_class_migrate_tests_file
